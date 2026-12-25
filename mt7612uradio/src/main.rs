// SPDX-License-Identifier: GPL-2.0-only
//! NPP-Radio v1 plugin daemon for a dedicated MT7612U (USB 0E8D:7612, WinUSB).
//!
//! Fixed limits for this backend: channel 149, 20 MHz, AWDL only, no Wi-Fi
//! station and no concurrent mode. Firmware is never bundled or downloaded:
//! the user must supply mt7662_rom_patch.bin and mt7662.bin in
//! `<exe-dir>/firmware/`. The only card opened is the exact Windows USB
//! instance passed with `--card-instance`, and it must also match the exact
//! location, serial (including absence), WinUSB driver and container rule;
//! any mismatch or unverifiable container requirement fails closed.

#[cfg(not(windows))]
compile_error!("This radio plugin requires Windows WinUSB.");

mod wire;

use mt7612u::{channel::{Channel, Width}, regs, tx::Rate, Mt7612u, SendError, Space};
use nusb::MaybeFuture;
use serde_json::{json, Value};
use std::{
    error::Error,
    io::{self, Write},
    path::PathBuf,
    time::{Duration, Instant},
};
use tokio::{io::split, net::windows::named_pipe::ServerOptions, sync::mpsc, time::timeout};

const USB_ID: (u16, u16) = (0x0e8d, 0x7612);
const CHANNEL: u8 = 149;
const WIDTH_MHZ: u16 = 20;
/// Upstream winawdl/radio_link.h v3 pipe contract. The plugin and awdld must
/// use this same pipe; there is no alternate/legacy pipe override.
const RADIO_PIPE: &str = r"\\.\pipe\winawdl-radio";
const FIRMWARE: [&str; 2] = ["mt7662_rom_patch.bin", "mt7662.bin"];
type Result<T> = std::result::Result<T, Box<dyn Error>>;

fn emit(event: Value) {
    let mut out = io::stdout().lock();
    let _ = writeln!(out, "{event}");
    let _ = out.flush();
}

fn fault(kind: &str, detail: &str) {
    emit(json!({"v": 1, "event": "fault", "kind": kind, "detail": detail}));
}

#[derive(Debug, Clone)]
struct Opts {
    channel: u8,
    width: u16,
    instance: String,
    container: Option<String>,
    location: Option<String>,
    serial: Option<String>,
    json_events: bool,
}

fn parse_opts(args: &[std::ffi::OsString]) -> std::result::Result<Opts, String> {
    let mut channel = None;
    let mut width = None;
    let mut instance = None;
    let mut container = None;
    let mut location = None;
    let mut serial = None;
    let mut json_events = false;
    let mut i = 0;
    while i < args.len() {
        let arg = args[i].to_string_lossy();
        let take = |i: &mut usize, name: &str| -> std::result::Result<String, String> {
            *i += 1;
            args.get(*i)
                .map(|v| v.to_string_lossy().into_owned())
                .ok_or_else(|| format!("missing value for {name}"))
        };
        match arg.as_ref() {
            "--width" => {
                width = Some(
                    take(&mut i, "--width")?
                        .parse::<u16>()
                        .map_err(|_| "invalid --width".to_string())?,
                )
            }
            "--card-instance" => instance = Some(take(&mut i, "--card-instance")?),
            "--card-container" => container = Some(take(&mut i, "--card-container")?),
            "--card-location" => location = Some(take(&mut i, "--card-location")?),
            "--card-serial" => serial = Some(take(&mut i, "--card-serial")?),
            "--country" => {
                let _ = take(&mut i, "--country")?;
            }
            "--json-events" => json_events = true,
            "--width-unsupported" => return Err("unsupported option".into()),
            other if other.starts_with("--") => return Err(format!("unknown option {other}")),
            other => {
                if channel.is_some() {
                    return Err(format!("unexpected positional argument {other}"));
                }
                channel = Some(other.parse::<u8>().map_err(|_| "invalid channel".to_string())?);
            }
        }
        i += 1;
    }
    let channel = channel.ok_or("missing channel argument")?;
    let width = width.ok_or("missing --width argument")?;
    let instance = instance
        .filter(|v| !v.trim().is_empty())
        .ok_or("--card-instance is required; refusing first-match VID/PID")?;
    if channel != CHANNEL || width != WIDTH_MHZ {
        return Err(format!(
            "this dedicated MT7612U backend only supports channel {CHANNEL} at {WIDTH_MHZ} MHz (got channel {channel}, width {width})"
        ));
    }
    Ok(Opts {
        channel,
        width,
        instance,
        container,
        location,
        serial,
        json_events,
    })
}

/// Same inclusion rule and location representation as the service's nusb
/// enumeration (`airdrop.rs`). Both sides must stay identical.
fn nusb_include(vid: u16, pid: u16, class: u8, product: &str) -> bool {
    let p = product.to_ascii_lowercase();
    (vid, pid) == USB_ID
        || class == 0xE0
        || p.contains("wi-fi")
        || p.contains("wifi")
        || p.contains("wireless")
        || p.contains("802.11")
}

fn usb_location(bus_id: &str, port_chain: &[u8]) -> String {
    format!("USB:bus={bus_id};port_chain={port_chain:?}")
}

fn interface_list() -> Result<Vec<Value>> {
    let devices = nusb::list_devices().wait()?;
    let mut out = Vec::new();
    for info in devices {
        let vid = info.vendor_id();
        let pid = info.product_id();
        let product = info.product_string().unwrap_or("");
        if !nusb_include(vid, pid, info.class(), product) {
            continue;
        }
        let driver = info.driver().unwrap_or("unknown").to_string();
        let instance = info.instance_id().to_string_lossy().into_owned();
        let location = usb_location(info.bus_id(), info.port_chain());
        let model = if product.is_empty() {
            format!("USB {:04X}:{:04X}", vid, pid)
        } else {
            product.to_string()
        };
        out.push(json!({
            "instanceId": instance,
            "containerId": Value::Null,
            "bus": "usb",
            "interface": format!("USB interface ({driver})"),
            "model": model,
            "vendorId": vid,
            "productId": pid,
            "driver": driver,
            "location": location,
            "serial": info.serial_number(),
            "network": "offline",
        }));
    }
    Ok(out)
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct ActualIdentity {
    instance: String,
    driver: String,
    location: String,
    serial: Option<String>,
    /// nusb's DeviceInfo has no container-id property; kept explicit so a
    /// supplied container requirement fails closed until a verifier exists.
    container: Option<String>,
}

fn validate_identity(opts: &Opts, actual: &ActualIdentity) -> std::result::Result<(), String> {
    if !actual
        .instance
        .eq_ignore_ascii_case(opts.instance.trim())
    {
        return Err(format!(
            "selected MT7612U instance {} does not match actual USB instance",
            opts.instance
        ));
    }
    if !actual.driver.eq_ignore_ascii_case("winusb") {
        return Err(format!(
            "MT7612U is bound to '{}', not WinUSB; refusing",
            actual.driver
        ));
    }
    let expected_location = opts
        .location
        .as_deref()
        .map(str::trim)
        .filter(|v| !v.is_empty())
        .ok_or("MT7612U location identity is required; refusing")?;
    if actual.location != expected_location {
        return Err(format!(
            "MT7612U location identity mismatch: expected {expected_location}, found {}",
            actual.location
        ));
    }
    let expected_serial = opts
        .serial
        .as_deref()
        .map(str::trim)
        .filter(|v| !v.is_empty());
    if actual.serial.as_deref() != expected_serial {
        return Err(format!(
            "MT7612U serial identity mismatch for {}",
            opts.instance
        ));
    }
    let expected_container = opts
        .container
        .as_deref()
        .map(str::trim)
        .filter(|v| !v.is_empty());
    if actual.container.as_deref() != expected_container {
        return Err(format!(
            "MT7612U container identity mismatch or unverifiable for {}; refusing",
            opts.instance
        ));
    }
    Ok(())
}

fn open_exact(opts: &Opts) -> Result<Mt7612u> {
    let matches: Vec<_> = mt7612u::sticks()?
        .into_iter()
        .filter(|info| {
            (info.vendor_id(), info.product_id()) == USB_ID
                && info
                    .instance_id()
                    .to_string_lossy()
                    .eq_ignore_ascii_case(opts.instance.trim())
        })
        .collect();
    if matches.is_empty() {
        return Err(format!(
            "selected MT7612U instance {} is not present; refusing fallback",
            opts.instance
        )
        .into());
    }
    if matches.len() > 1 {
        return Err(format!(
            "selected MT7612U instance {} is ambiguous",
            opts.instance
        )
        .into());
    }
    let info = matches.into_iter().next().unwrap();
    let actual = ActualIdentity {
        instance: info.instance_id().to_string_lossy().into_owned(),
        driver: info.driver().unwrap_or("").to_string(),
        location: usb_location(info.bus_id(), info.port_chain()),
        serial: info.serial_number().map(str::to_string),
        container: None,
    };
    validate_identity(opts, &actual)?;
    Ok(Mt7612u::open_info(info)?)
}

/// The radio pipe must be bound before the daemon announces `ready`; if pipe
/// creation fails, ready must stay suppressed and the process must exit.
#[derive(Debug, Default)]
struct StartupOrder {
    pipe_bound: bool,
    ready_emitted: bool,
}

impl StartupOrder {
    fn bind_pipe(
        &mut self,
        pipe: io::Result<tokio::net::windows::named_pipe::NamedPipeServer>,
    ) -> io::Result<tokio::net::windows::named_pipe::NamedPipeServer> {
        let pipe = pipe?;
        self.pipe_bound = true;
        Ok(pipe)
    }

    fn emit_ready(&mut self, emit: impl FnOnce()) -> std::result::Result<(), String> {
        if !self.pipe_bound {
            return Err("radio pipe is not bound; ready suppressed".into());
        }
        emit();
        self.ready_emitted = true;
        Ok(())
    }
}

fn set_address(stick: &Mt7612u, address: [u8; 6]) -> Result<()> {
    if address == [0; 6] || address[0] & 1 != 0 {
        return Err("expected a unicast MAC address".into());
    }
    let low = u32::from_le_bytes(address[..4].try_into()?);
    let high = u32::from(u16::from_le_bytes(address[4..].try_into()?));
    stick.write(Space::Mac, regs::MAC_ADDR_DW0, low)?;
    stick.write(Space::Mac, regs::MAC_ADDR_DW1, high | regs::MAC_ADDR_DW1_U2ME_MASK)?;
    Ok(())
}

fn privileged_radio_pipe(pipe_name: &str) -> io::Result<tokio::net::windows::named_pipe::NamedPipeServer> {
    use windows_sys::Win32::Foundation::LocalFree;
    use windows_sys::Win32::Security::Authorization::ConvertStringSecurityDescriptorToSecurityDescriptorW;
    use windows_sys::Win32::Security::{PSECURITY_DESCRIPTOR, SECURITY_ATTRIBUTES};
    let sddl: Vec<u16> = "D:P(D;;GA;;;NU)(A;;GA;;;SY)(A;;GA;;;BA)"
        .encode_utf16()
        .chain(Some(0))
        .collect();
    let mut sd: PSECURITY_DESCRIPTOR = std::ptr::null_mut();
    if unsafe {
        ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.as_ptr(),
            1,
            &mut sd,
            std::ptr::null_mut(),
        )
    } == 0
    {
        return Err(io::Error::last_os_error());
    }
    let mut sa = SECURITY_ATTRIBUTES {
        nLength: std::mem::size_of::<SECURITY_ATTRIBUTES>() as u32,
        lpSecurityDescriptor: sd,
        bInheritHandle: 0,
    };
    let result = unsafe {
        ServerOptions::new()
            .first_pipe_instance(true)
            .reject_remote_clients(true)
            .create_with_security_attributes_raw(pipe_name, std::ptr::addr_of_mut!(sa).cast())
    };
    unsafe { LocalFree(sd) };
    result
}

fn firmware_dir() -> Result<PathBuf> {
    let exe = std::env::current_exe()?;
    let dir = exe
        .parent()
        .ok_or("plugin executable has no directory")?
        .join("firmware");
    Ok(dir)
}

fn load_firmware() -> Result<(Vec<u8>, Vec<u8>)> {
    let dir = firmware_dir()?;
    let rom = std::fs::read(dir.join(FIRMWARE[0])).map_err(|e| {
        format!(
            "AirDrop firmware is user-supplied and not bundled; cannot read {}: {e}",
            dir.join(FIRMWARE[0]).display()
        )
    })?;
    let image = std::fs::read(dir.join(FIRMWARE[1])).map_err(|e| {
        format!(
            "AirDrop firmware is user-supplied and not bundled; cannot read {}: {e}",
            dir.join(FIRMWARE[1]).display()
        )
    })?;
    Ok((rom, image))
}

#[tokio::main(flavor = "current_thread")]
async fn main() -> Result<()> {
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    if args.iter().any(|a| a == "--list-interfaces") {
        match interface_list() {
            Ok(list) => {
                println!("{}", Value::Array(list));
                return Ok(());
            }
            Err(e) => {
                fault("interface-list", &e.to_string());
                return Err(e);
            }
        }
    }
    let opts = match parse_opts(&args) {
        Ok(o) => o,
        Err(e) => {
            fault("config", &e);
            return Err(e.into());
        }
    };
    // Bind the radio pipe before touching the card; announce ready only after
    // the pipe is bound and hardware initialization succeeded.
    let mut startup = StartupOrder::default();
    let pipe = match startup.bind_pipe(privileged_radio_pipe(RADIO_PIPE)) {
        Ok(p) => p,
        Err(e) => {
            fault("pipe", &format!("cannot bind radio pipe {RADIO_PIPE}: {e}"));
            return Err(e.into());
        }
    };
    let (rom, image) = match load_firmware() {
        Ok(f) => f,
        Err(e) => {
            fault("firmware", &e.to_string());
            return Err(e);
        }
    };
    let mut stick = match open_exact(&opts) {
        Ok(s) => s,
        Err(e) => {
            fault("selection", &e.to_string());
            return Err(e);
        }
    };
    let initialized = (|| -> Result<()> {
        if stick.asic_version()? >> 16 != 0x7612 {
            return Err("unexpected USB ASIC (not MT7612)".into());
        }
        let eeprom = stick.eeprom()?;
        stick.start_mcu(&rom, &image)?;
        stick.init_mac(&eeprom)?;
        stick.set_channel(&eeprom, Channel::new(opts.channel, Width::Ht20))?;
        stick.start_rx()?;
        Ok(())
    })();
    if let Err(e) = initialized {
        fault("hardware", &e.to_string());
        return Err(e);
    }
    let _ = (&opts.container, &opts.location, opts.width, opts.json_events);
    if let Err(e) = startup.emit_ready(|| {
        emit(json!({"v": 1, "event": "ready", "channel": opts.channel}));
    }) {
        fault("startup", &e);
        return Err(e.into());
    }

    match timeout(Duration::from_secs(15), pipe.connect()).await {
        Ok(Ok(())) => {}
        Ok(Err(e)) => {
            fault(
                "pipe",
                &format!("radio pipe {RADIO_PIPE} connect failed: {e}"),
            );
            return Err(e.into());
        }
        Err(_) => {
            let detail = format!(
                "no AWDL client connected to {RADIO_PIPE} within 15s; check that awdld uses the same upstream radio_link pipe"
            );
            fault("pipe", &detail);
            return Err(detail.into());
        }
    }
    let (mut reader, mut writer) = split(pipe);
    wire::hello(&mut writer, opts.channel).await?;
    let (tx, mut rx) = mpsc::channel(64);
    let _reader = tokio::spawn(async move {
        loop {
            let message = wire::command(&mut reader).await;
            let failed = message.is_err();
            if tx.send(message).await.is_err() || failed {
                break;
            }
        }
    });
    let mut filter = [0; 6];
    let mut address = None;
    let mut last_calibration = Instant::now();
    loop {
        for _ in 0..16 {
            match rx.try_recv() {
                Ok(Ok(wire::Command::Transmit(frame)))
                    if address
                        .as_ref()
                        .is_some_and(|mac: &[u8; 6]| frame.get(10..16) == Some(mac)) =>
                {
                    let group = frame[4] & 1 != 0;
                    match stick.send(frame, Rate::Legacy(24), group) {
                        Ok(()) | Err(SendError::Full(_)) => {}
                        Err(SendError::Rate(_)) => {
                            fault("rate", "12 Mbit/s legacy rate rejected");
                            return Err("12 Mbit/s legacy rate rejected".into());
                        }
                    }
                }
                Ok(Ok(wire::Command::Transmit(_))) => {}
                Ok(Ok(wire::Command::Channel(ch))) if ch == opts.channel => {}
                Ok(Ok(wire::Command::Channel(_))) => {
                    fault("channel", "dedicated plugin requires channel 149");
                    return Err("dedicated plugin requires channel 149".into());
                }
                Ok(Ok(wire::Command::Filter(new))) => filter = new,
                Ok(Ok(wire::Command::Address(new))) => {
                    set_address(&stick, new)?;
                    address = Some(new);
                }
                Ok(Err(e)) if e.kind() == io::ErrorKind::UnexpectedEof => return Ok(()),
                Ok(Err(e)) => return Err(e.into()),
                Err(mpsc::error::TryRecvError::Disconnected) => return Ok(()),
                Err(mpsc::error::TryRecvError::Empty) => break,
            }
        }
        match stick.next_frame(Duration::from_millis(2)) {
            Ok(Some(received))
                if !received.crc_error()
                    && (filter == [0; 6]
                        || received.frame.get(16..22) == Some(&filter)) =>
            {
                timeout(
                    Duration::from_secs(1),
                    wire::message(&mut writer, wire::RX, &wire::receive(&received.frame)),
                )
                .await??;
            }
            Ok(_) => {}
            Err(e) => {
                fault("usb", &format!("USB radio error: {e}"));
                return Err(e.into());
            }
        }
        if last_calibration.elapsed() >= Duration::from_secs(1) {
            if let Err(e) = stick.calibrate() {
                fault("usb", &format!("calibration failed: {e}"));
                return Err(e.into());
            }
            last_calibration = Instant::now();
        }
        tokio::task::yield_now().await;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn opts(args: &[&str]) -> std::result::Result<Opts, String> {
        let v: Vec<std::ffi::OsString> = args.iter().map(Into::into).collect();
        parse_opts(&v)
    }

    #[test]
    fn rejects_channel_or_width_other_than_149_20_and_missing_instance() {
        assert!(opts(&["149", "--width", "20", "--card-instance", r"USB\VID_0E8D&PID_7612\CARD-A"]).is_ok());
        assert!(opts(&["44", "--width", "20", "--card-instance", r"USB\VID_0E8D&PID_7612\CARD-A"]).is_err());
        assert!(opts(&["149", "--width", "40", "--card-instance", r"USB\VID_0E8D&PID_7612\CARD-A"]).is_err());
        assert!(opts(&["149", "--width", "20"]).is_err());
    }

    #[test]
    fn accepts_service_launch_arguments() {
        let o = opts(&[
            "149", "--width", "20", "--card-instance", r"USB\VID_0E8D&PID_7612\CARD-B",
            "--card-container", "container-mt-b", "--card-location", "USB:bus=2;port_chain=[1, 5]",
            "--card-serial", "SN-B", "--json-events",
        ])
        .unwrap();
        assert_eq!(o.channel, 149);
        assert_eq!(o.width, 20);
        assert_eq!(o.instance, r"USB\VID_0E8D&PID_7612\CARD-B");
        assert_eq!(o.container.as_deref(), Some("container-mt-b"));
        assert_eq!(o.location.as_deref(), Some("USB:bus=2;port_chain=[1, 5]"));
        assert_eq!(o.serial.as_deref(), Some("SN-B"));
        assert!(o.json_events);
        assert_eq!(RADIO_PIPE, r"\\.\pipe\winawdl-radio");
    }

    #[test]
    fn identity_validation_rejects_every_mismatch_and_requires_location() {
        let base = opts(&[
            "149", "--width", "20", "--card-instance", r"USB\VID_0E8D&PID_7612\CARD-B",
            "--card-location", "USB:bus=2;port_chain=[1, 5]",
        ])
        .unwrap();
        let actual = ActualIdentity {
            instance: r"USB\VID_0E8D&PID_7612\CARD-B".into(),
            driver: "WinUSB".into(),
            location: "USB:bus=2;port_chain=[1, 5]".into(),
            serial: None,
            container: None,
        };
        assert!(validate_identity(&base, &actual).is_ok());
        for bad in [
            ActualIdentity { driver: "usbccgp".into(), ..actual.clone() },
            ActualIdentity { location: "USB:bus=2;port_chain=[1, 6]".into(), ..actual.clone() },
            ActualIdentity { serial: Some("SN-OTHER".into()), ..actual.clone() },
            ActualIdentity { instance: r"USB\VID_0E8D&PID_7612\CARD-A".into(), ..actual.clone() },
        ] {
            assert!(validate_identity(&base, &bad).is_err(), "{bad:?}");
        }
        // No location argument must fail closed.
        let no_location = opts(&[
            "149", "--width", "20", "--card-instance", r"USB\VID_0E8D&PID_7612\CARD-B",
        ])
        .unwrap();
        assert!(validate_identity(&no_location, &actual).is_err());
        // A container requirement is not verifiable via nusb: fail closed.
        let with_container = opts(&[
            "149", "--width", "20", "--card-instance", r"USB\VID_0E8D&PID_7612\CARD-B",
            "--card-location", "USB:bus=2;port_chain=[1, 5]", "--card-container", "container-x",
        ])
        .unwrap();
        assert!(validate_identity(&with_container, &actual).is_err());
    }

    #[test]
    fn ready_is_suppressed_until_radio_pipe_is_bound() {
        let mut order = StartupOrder::default();
        let mut emitted = 0;
        assert!(order.emit_ready(|| emitted += 1).is_err());
        assert_eq!(emitted, 0);
        assert!(!order.ready_emitted);
        // Bind a dummy failed pipe: ready must still stay suppressed.
        let err: io::Result<tokio::net::windows::named_pipe::NamedPipeServer> =
            Err(io::Error::new(io::ErrorKind::PermissionDenied, "pipe in use"));
        assert!(order.bind_pipe(err).is_err());
        assert!(order.emit_ready(|| emitted += 1).is_err());
        assert_eq!(emitted, 0);
        // Simulate a successful bind without touching a real pipe.
        order.pipe_bound = true;
        order.emit_ready(|| emitted += 1).unwrap();
        assert_eq!(emitted, 1);
        assert!(order.ready_emitted);
    }

    #[test]
    fn usb_identity_representation_matches_service_contract() {
        assert_eq!(usb_location("2", &[1, 3]), "USB:bus=2;port_chain=[1, 3]");
        assert!(nusb_include(0x0E8D, 0x7612, 0x00, ""));
        assert!(nusb_include(0x0BDA, 0xC820, 0xE0, ""));
        assert!(!nusb_include(0x8086, 0x272B, 0x00, "Killer BE200"));
        assert!(nusb_include(0x0BDA, 0x1234, 0x00, "USB Wi-Fi adapter"));
    }
}
