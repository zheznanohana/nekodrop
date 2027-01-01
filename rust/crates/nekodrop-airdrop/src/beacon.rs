// SPDX-License-Identifier: GPL-2.0-only
//! The Bluetooth advertisement that makes Apple devices nearby turn AWDL on
//! and announce AirDrop. Sent in-process through WinRT (the old engine started
//! Windows PowerShell and compiled C# for it on every start), or on Linux
//! through BlueZ over D-Bus.
//!
//! One publisher serves the whole process. Users take a handle with a role:
//! "looking" (the send window is open) or "standby" (receiving). `repulse`
//! makes a clean 2.5 s silent gap and a fresh rising edge, which wakes iOS
//! sharingd; `hold` pauses advertising during bulk transfers, since on combo
//! cards Bluetooth takes airtime from Wi-Fi.
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::mpsc::{channel, Receiver, RecvTimeoutError, Sender};
use std::sync::Mutex;
use std::time::{Duration, Instant};

/// Windows rotates a continuous publisher's random BLE address after 15 minutes
/// without changing the payload; rotate proactively just beforehand with a fresh
/// slot-3 nonce so the retiring address cannot empty Apple's `bleHashes` set.
const PRE_NRPA_ROTATE: Duration = Duration::from_secs(14 * 60);
const START_WAIT: Duration = Duration::from_secs(5);
const START_TRIES: u32 = 3;
pub const GAP: Duration = Duration::from_millis(2500);
const TICK: Duration = Duration::from_millis(500);

enum Cmd {
    Pulse(u64),
    Hold(bool),
    Mode(bool),
    Stop,
}

struct Shared {
    tx: Option<Sender<Cmd>>,
    refs: u32,
    looking_refs: u32,
    on: bool,
    said: String,
    thread: Option<std::thread::JoinHandle<()>>,
}

static BEACON_EPOCH: AtomicU64 = AtomicU64::new(0);
/// A restart is queued behind other programs' advertisements.
static BEACON_QUEUED: AtomicBool = AtomicBool::new(false);

/// Windows keeps an advertisement in `Waiting` while the adapter has no room for
/// another one. A policy or radio failure ends in `Aborted` instead. BlueZ refuses
/// with `NotPermitted` ("Maximum advertisements reached").
pub fn waits_for_room(said: &str) -> bool {
    said.contains("AdvertisementPublisherStatus(1)") || said.contains("org.bluez.Error.NotPermitted")
}
// The publisher can start while acquire holds SHARED. Never nest these locks.
static BEACON_STARTED_AT: Mutex<Option<(u64, Instant)>> = Mutex::new(None);

fn clear_epoch_start(slot: &mut Option<(u64, Instant)>, epoch: u64) {
    if slot.is_some_and(|(e, _)| e == epoch) {
        *slot = None;
    }
}

fn set_started_at(epoch: u64, at: Instant) {
    *BEACON_STARTED_AT.lock().unwrap_or_else(|e| e.into_inner()) = Some((epoch, at));
}

fn clear_started_at(epoch: u64) {
    clear_epoch_start(&mut BEACON_STARTED_AT.lock().unwrap_or_else(|e| e.into_inner()), epoch);
}

static SHARED: Mutex<Shared> = Mutex::new(Shared { tx: None, refs: 0, looking_refs: 0, on: false, said: String::new(), thread: None });

/// A handle on the process-wide beacon.
pub struct Beacon {
    looking: bool,
    pub on: bool,
    pub said: String,
    released: bool,
}

impl Beacon {
    #[cfg(test)]
    pub(crate) fn offline() -> Self {
        Self { looking: false, on: false, said: String::new(), released: true }
    }

    pub fn acquire(looking: bool) -> Beacon {
        let mut need_edge = false;
        let (on, said) = {
            let mut s = SHARED.lock().unwrap_or_else(|e| e.into_inner());
            if s.on && s.tx.is_some() {
                s.refs += 1;
                if looking {
                    s.looking_refs += 1;
                    if let Some(tx) = &s.tx {
                        let _ = tx.send(Cmd::Mode(true));
                    }
                    // One rising edge per standby -> foreground transition.
                    need_edge = s.looking_refs == 1;
                }
            } else {
                let (ready_tx, ready_rx) = channel::<String>();
                let (tx, rx) = channel::<Cmd>();
                let standby = std::env::var("NEKODROP_BEACON_STANDBY_S").ok().and_then(|v| v.parse::<u64>().ok()).unwrap_or(0);
                let hashes = crate::identity::apple().map(|a| a.ble_hashes());
                let thread = std::thread::Builder::new()
                    .name("beacon".into())
                    .spawn(move || run(rx, ready_tx, looking, standby, hashes))
                    .ok();
                let said = ready_rx.recv_timeout(START_WAIT * (START_TRIES + 1)).unwrap_or_else(|_| "no answer".into());
                s.on = said == "advertising";
                s.said = if s.on { String::new() } else { said };
                if s.on {
                    s.tx = Some(tx);
                    s.refs = 1;
                    s.looking_refs = looking as u32;
                    s.thread = thread;
                    log::info!("Bluetooth beacon on");
                } else {
                    log::warn!("no Bluetooth beacon ({}): a receiver shows up only while its own share sheet is open", s.said);
                }
            }
            (s.on, s.said.clone())
        };
        let b = Beacon { looking, on, said, released: !on };
        if need_edge && b.repulse() {
            log::info!("Bluetooth beacon re-pulsed (looking_start)");
        }
        b
    }

    /// The beacon was on and cannot get its place back after a restart.
    pub fn queued(&self) -> bool {
        self.on && BEACON_QUEUED.load(Ordering::Acquire)
    }

    pub fn epoch(&self) -> u64 {
        BEACON_EPOCH.load(Ordering::Acquire)
    }

    pub fn needs_pre_nrpa_rotation(&self, now: Instant) -> bool {
        let started = BEACON_STARTED_AT
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .map(|(_, t)| t);
        self.on && should_rotate_before_nrpa(started, now)
    }

    pub fn repulse(&self) -> bool {
        send(Cmd::Pulse(self.epoch()))
    }

    pub fn hold(&self, on: bool) -> bool {
        send(Cmd::Hold(on))
    }
}

fn send(c: Cmd) -> bool {
    let s = SHARED.lock().unwrap_or_else(|e| e.into_inner());
    match &s.tx {
        Some(tx) if s.on => tx.send(c).is_ok(),
        _ => false,
    }
}

impl Drop for Beacon {
    fn drop(&mut self) {
        if self.released {
            return;
        }
        let mut join = None;
        {
            let mut s = SHARED.lock().unwrap_or_else(|e| e.into_inner());
            if self.looking && s.looking_refs > 0 {
                s.looking_refs -= 1;
            }
            s.refs = s.refs.saturating_sub(1);
            if s.refs == 0 {
                if let Some(tx) = s.tx.take() {
                    let _ = tx.send(Cmd::Stop);
                }
                s.on = false;
                join = s.thread.take();
            } else if s.looking_refs == 0 {
                if let Some(tx) = &s.tx {
                    let _ = tx.send(Cmd::Mode(false));
                }
            }
        }
        if let Some(j) = join {
            let _ = j.join();
        }
    }
}

#[cfg(any(windows, target_os = "linux", test))]
const MAX_RECENT_NONCES: usize = 4;

#[cfg(any(windows, target_os = "linux", test))]
fn record_recent_nonce(recent: &mut Vec<[u8; 2]>, nonce: [u8; 2]) {
    recent.push(nonce);
    if recent.len() > MAX_RECENT_NONCES {
        recent.remove(0);
    }
}

#[cfg(any(windows, target_os = "linux", test))]
fn pick_epoch_nonce(
    reserved: &[[u8; 2]],
    recent: &[[u8; 2]],
    mut next: impl FnMut() -> [u8; 2],
) -> [u8; 2] {
    loop {
        let nonce = next();
        if nonce != [0, 0] && !reserved.contains(&nonce) && !recent.contains(&nonce) {
            return nonce;
        }
    }
}

/// Type 5 (AirDrop): eight zeros, version 1, four two-byte slots and a zero.
#[cfg(any(windows, target_os = "linux", test))]
fn payload_with_nonce(hashes: &Option<String>, recent: &[[u8; 2]]) -> (Vec<u8>, Option<[u8; 2]>) {
    let mut h = [0u8; 8];
    let next_nonce = match hashes.as_deref().and_then(|x| hex::decode(x).ok()).filter(|v| v.len() == 8) {
        Some(v) => {
            h.copy_from_slice(&v);
            // adH3 duplicates adH1. Give each address its own entry in sharingd's set.
            let reserved = [[h[0], h[1]], [h[2], h[3]], [h[6], h[7]]];
            let next = || rand::Rng::gen(&mut rand::thread_rng());
            let nonce = pick_epoch_nonce(&reserved, recent, next);
            h[4..6].copy_from_slice(&nonce);
            Some(nonce)
        }
        None => {
            rand::Rng::fill(&mut rand::thread_rng(), &mut h);
            None
        }
    };
    let mut p = vec![0x05, 0x12];
    p.extend_from_slice(&[0; 8]);
    p.push(0x01);
    p.extend_from_slice(&h);
    p.push(0x00);
    (p, next_nonce)
}

trait Publisher {
    fn started(&self) -> bool;
    fn stop(&self);
}

#[cfg(windows)]
mod win {
    use super::*;
    use std::sync::Arc;
    use windows::Devices::Bluetooth::Advertisement::{
        BluetoothLEAdvertisementPublisher, BluetoothLEAdvertisementPublisherStatus, BluetoothLEAdvertisementPublisherStatusChangedEventArgs,
        BluetoothLEManufacturerData,
    };
    use windows::Foundation::TypedEventHandler;
    use windows::Storage::Streams::DataWriter;

    const APPLE_COMPANY_ID: u16 = 0x004C;

    struct Win {
        p: BluetoothLEAdvertisementPublisher,
    }

    impl Publisher for Win {
        fn started(&self) -> bool {
            self.p.Status().map(|s| s == BluetoothLEAdvertisementPublisherStatus::Started).unwrap_or(false)
        }
        fn stop(&self) {
            let _ = self.p.Stop();
        }
    }

    pub fn start(
        hashes: &Option<String>,
        recent_nonces: &mut Vec<[u8; 2]>,
    ) -> Result<Box<dyn Publisher>, String> {
        let err = Arc::new(Mutex::new(String::new()));
        let mut last = String::from("Failed");
        for attempt in 1..=START_TRIES {
            let (bytes, next_nonce) = payload_with_nonce(hashes, recent_nonces);
            let r = (|| -> windows::core::Result<Win> {
                let data = BluetoothLEManufacturerData::new()?;
                data.SetCompanyId(APPLE_COMPANY_ID)?;
                let w = DataWriter::new()?;
                w.WriteBytes(&bytes)?;
                data.SetData(&w.DetachBuffer()?)?;
                let p = BluetoothLEAdvertisementPublisher::new()?;
                p.Advertisement()?.ManufacturerData()?.Append(&data)?;
                let e2 = err.clone();
                p.StatusChanged(&TypedEventHandler::<BluetoothLEAdvertisementPublisher, BluetoothLEAdvertisementPublisherStatusChangedEventArgs>::new(
                    move |_, args| {
                        if let Some(a) = args.as_ref() {
                            if a.Status()? == BluetoothLEAdvertisementPublisherStatus::Aborted {
                                *e2.lock().unwrap_or_else(|e| e.into_inner()) = format!("{:?}", a.Error()?);
                            }
                        }
                        Ok(())
                    },
                ))?;
                p.Start()?;
                Ok(Win { p })
            })();
            match r {
                Ok(w) => {
                    let deadline = Instant::now() + START_WAIT;
                    loop {
                        let st = w.p.Status().unwrap_or(BluetoothLEAdvertisementPublisherStatus::Aborted);
                        if st == BluetoothLEAdvertisementPublisherStatus::Started {
                            if let Some(nonce) = next_nonce {
                                record_recent_nonce(recent_nonces, nonce);
                            }
                            return Ok(Box::new(w));
                        }
                        if st == BluetoothLEAdvertisementPublisherStatus::Aborted || Instant::now() >= deadline {
                            last = format!("{st:?}");
                            break;
                        }
                        std::thread::sleep(Duration::from_millis(100));
                    }
                    w.stop();
                }
                Err(e) => last = e.message().to_string(),
            }
            if attempt < START_TRIES {
                std::thread::sleep(Duration::from_secs(1));
            }
        }
        let why = err.lock().unwrap_or_else(|e| e.into_inner()).clone();
        let why = if why.is_empty() { String::new() } else { format!(" (error {why})") };
        Err(format!("Bluetooth did not start advertising, status {last}{why} after {START_TRIES} tries"))
    }
}

/// Keeps COM up for the life of the process. Each search has its own beacon
/// thread; once the last one ended, Windows unloaded the Bluetooth components
/// while the `windows` crate still held pointers into them, and the next search
/// crashed the engine.
#[cfg(windows)]
fn keep_com() {
    static KEEP: std::sync::Once = std::sync::Once::new();
    KEEP.call_once(|| {
        if let Err(e) = unsafe { windows::Win32::System::Com::CoIncrementMTAUsage() } {
            log::warn!("COM could not be kept running: {e}");
        }
    });
}

#[cfg(windows)]
fn start(
    hashes: &Option<String>,
    recent_nonces: &mut Vec<[u8; 2]>,
) -> Result<Box<dyn Publisher>, String> {
    keep_com();
    let _ = unsafe { windows::Win32::System::Com::CoInitializeEx(None, windows::Win32::System::Com::COINIT_MULTITHREADED) };
    win::start(hashes, recent_nonces)
}

/// BlueZ, over the system D-Bus. Every publisher has its own bus connection:
/// bluetoothd drops an advertisement when the connection that registered it goes
/// away, so not even a crashed or killed engine leaves one behind.
#[cfg(target_os = "linux")]
mod bluez {
    use super::*;
    use std::cell::RefCell;
    use std::collections::HashMap;
    use std::pin::Pin;
    use std::sync::Arc;
    use std::task::{Context, Poll, Waker};
    use zbus::blocking::connection::{Builder, Connection};
    use zbus::export::futures_core::Stream;
    use zbus::fdo::ManagedObjects;
    use zbus::message::{Message, Type};
    use zbus::names::OwnedInterfaceName;
    use zbus::zvariant::{ObjectPath, OwnedValue, Value};
    use zbus::{MatchRule, MessageStream};

    const APPLE_COMPANY_ID: u16 = 0x004C;
    const SERVICE: &str = "org.bluez";
    const ADAPTER: &str = "org.bluez.Adapter1";
    const MANAGER: &str = "org.bluez.LEAdvertisingManager1";
    const ADVERT_PATH: &str = "/org/nekodrop/beacon";
    /// The kernel's default is 1.28 s, slow for waking a phone that scans briefly.
    const INTERVAL_MS: u32 = 100;

    struct Advert {
        data: Vec<u8>,
        released: Arc<AtomicBool>,
    }

    #[zbus::interface(name = "org.bluez.LEAdvertisement1")]
    impl Advert {
        /// bluetoothd dropped the advertisement (it is stopping, or the adapter left).
        fn release(&self) {
            self.released.store(true, Ordering::Release);
        }

        /// Not connectable, so the kernel gives each start a fresh private address.
        #[zbus(property, name = "Type")]
        fn kind(&self) -> String {
            "broadcast".into()
        }

        #[zbus(property)]
        fn manufacturer_data(&self) -> HashMap<u16, Value<'static>> {
            HashMap::from([(APPLE_COMPANY_ID, Value::from(self.data.clone()))])
        }

        #[zbus(property)]
        fn min_interval(&self) -> u32 {
            INTERVAL_MS
        }

        #[zbus(property)]
        fn max_interval(&self) -> u32 {
            INTERVAL_MS
        }
    }

    struct Bluez {
        bus: Connection,
        /// The unique name of the bluetoothd that took the advertisement.
        owner: String,
        adapter: String,
        released: Arc<AtomicBool>,
        signals: RefCell<[MessageStream; 2]>,
    }

    impl Publisher for Bluez {
        fn started(&self) -> bool {
            if self.lost() {
                self.released.store(true, Ordering::Release);
            }
            !self.released.load(Ordering::Acquire)
        }

        fn stop(&self) {
            if let Ok(path) = ObjectPath::try_from(ADVERT_PATH) {
                let _ = self.bus.call_method(Some(self.owner.as_str()), self.adapter.as_str(), Some(MANAGER),
                    "UnregisterAdvertisement", &(path,));
            }
            let _ = self.bus.clone().close();
        }
    }

    impl Bluez {
        /// Whether a signal since the last look ended the advertisement. Takes
        /// what has arrived and never waits, so an idle beacon makes no calls.
        fn lost(&self) -> bool {
            let mut cx = Context::from_waker(Waker::noop());
            for signals in self.signals.borrow_mut().iter_mut() {
                loop {
                    match Pin::new(&mut *signals).poll_next(&mut cx) {
                        Poll::Ready(Some(Ok(signal))) if !self.ends(&signal) => {}
                        // The bus connection is gone, or this signal ends it.
                        Poll::Ready(_) => return true,
                        Poll::Pending => break,
                    }
                }
            }
            false
        }

        /// A bluetoothd that crashed or restarted, or an adapter switched off.
        /// The advertisement does not return with the power, not even when it
        /// comes straight back, and bluetoothd does not call Release for it.
        fn ends(&self, signal: &Message) -> bool {
            let body = signal.body();
            if let Ok((_, old_owner, _)) = body.deserialize::<(&str, &str, &str)>() {
                return old_owner == self.owner;
            }
            signal.header().path().is_some_and(|p| p.as_str() == self.adapter)
                && body.deserialize::<(&str, HashMap<&str, OwnedValue>, Vec<&str>)>().is_ok_and(|(_, changed, _)| {
                    changed.get("Powered").is_some_and(|v| matches!(bool::try_from(v), Ok(false)))
                })
        }
    }

    /// Subscribed before the adapter is read, so no change falls in between.
    fn signals(bus: &Connection) -> zbus::Result<[MessageStream; 2]> {
        let owner = MatchRule::builder()
            .msg_type(Type::Signal)
            .sender("org.freedesktop.DBus")?
            .interface("org.freedesktop.DBus")?
            .member("NameOwnerChanged")?
            .arg(0, SERVICE)?
            .build();
        let adapter = MatchRule::builder()
            .msg_type(Type::Signal)
            .sender(SERVICE)?
            .interface("org.freedesktop.DBus.Properties")?
            .member("PropertiesChanged")?
            .arg(0, ADAPTER)?
            .build();
        zbus::block_on(async {
            Ok([MessageStream::for_match_rule(owner, bus.inner(), None).await?,
                MessageStream::for_match_rule(adapter, bus.inner(), None).await?])
        })
    }

    fn interface<'a>(
        all: &'a HashMap<OwnedInterfaceName, HashMap<String, OwnedValue>>,
        name: &str,
    ) -> Option<&'a HashMap<String, OwnedValue>> {
        all.iter().find(|(k, _)| k.as_str() == name).map(|(_, v)| v)
    }

    /// The first adapter that is on and can advertise.
    fn pick_adapter(objects: &ManagedObjects) -> Result<String, &'static str> {
        let mut able: Vec<(bool, &str)> = objects.iter().filter_map(|(path, all)| {
            interface(all, MANAGER)?;
            let on = interface(all, ADAPTER)?.get("Powered").is_some_and(|v| bool::try_from(v).unwrap_or(false));
            Some((!on, path.as_str()))
        }).collect();
        able.sort_unstable();
        match able.first() {
            Some((false, path)) => Ok((*path).to_string()),
            Some(_) => Err("Bluetooth is turned off"),
            None => Err("no Bluetooth adapter that can advertise"),
        }
    }

    fn register(bus: &Connection) -> zbus::Result<(String, String)> {
        let reply = bus.call_method(Some(SERVICE), "/", Some("org.freedesktop.DBus.ObjectManager"), "GetManagedObjects", &())?;
        let header = reply.header();
        let owner = header.sender().ok_or(zbus::Error::InvalidReply)?.to_string();
        let body = reply.body();
        let objects: ManagedObjects = body.deserialize()?;
        let adapter = pick_adapter(&objects).map_err(|e| zbus::Error::Failure(e.into()))?;
        // bluetoothd reads the advertisement's properties back from us, puts it
        // on the air and only then answers this call.
        let options: HashMap<&str, Value<'_>> = HashMap::new();
        bus.call_method(Some(owner.as_str()), adapter.as_str(), Some(MANAGER), "RegisterAdvertisement",
            &(ObjectPath::try_from(ADVERT_PATH)?, options))?;
        Ok((owner, adapter))
    }

    fn publish(data: Vec<u8>) -> zbus::Result<Bluez> {
        let released = Arc::new(AtomicBool::new(false));
        let bus = Builder::system()?
            .method_timeout(START_WAIT)
            .serve_at(ADVERT_PATH, Advert { data, released: released.clone() })?
            .build()?;
        match signals(&bus).and_then(|s| Ok((s, register(&bus)?))) {
            Ok((signals, (owner, adapter))) => Ok(Bluez { bus, owner, adapter, released, signals: RefCell::new(signals) }),
            Err(e) => {
                // Also takes back a registration that only timed out.
                let _ = bus.close();
                Err(e)
            }
        }
    }

    pub fn start(
        hashes: &Option<String>,
        recent_nonces: &mut Vec<[u8; 2]>,
    ) -> Result<Box<dyn Publisher>, String> {
        let begun = Instant::now();
        let mut attempt = 1;
        loop {
            let (bytes, next_nonce) = payload_with_nonce(hashes, recent_nonces);
            match publish(bytes) {
                Ok(p) => {
                    if let Some(nonce) = next_nonce {
                        record_recent_nonce(recent_nonces, nonce);
                    }
                    return Ok(Box::new(p));
                }
                Err(e) => {
                    let said = format!("Bluetooth did not start advertising: {e} (tries: {attempt})");
                    // Bluetooth off or no room: a second later it is the same, and
                    // the caller tries again anyway. It also waits a limited time,
                    // so do not repeat calls that time out.
                    let settled = matches!(e, zbus::Error::Failure(_)) || waits_for_room(&said);
                    if settled || attempt == START_TRIES || begun.elapsed() >= START_WAIT {
                        return Err(said);
                    }
                }
            }
            attempt += 1;
            std::thread::sleep(Duration::from_secs(1));
        }
    }
}
#[cfg(target_os = "linux")]
use bluez::start;

#[cfg(not(any(windows, target_os = "linux")))]
fn start(
    _hashes: &Option<String>,
    _recent_nonces: &mut Vec<[u8; 2]>,
) -> Result<Box<dyn Publisher>, String> {
    Err("Bluetooth advertising needs Windows or Linux".into())
}

fn pulse_needed(requested_epoch: u64, current_epoch: u64) -> bool {
    requested_epoch == current_epoch
}

fn should_rotate_before_nrpa(started_at: Option<Instant>, now: Instant) -> bool {
    started_at.is_some_and(|t| now.duration_since(t) >= PRE_NRPA_ROTATE)
}

fn run(rx: Receiver<Cmd>, ready: Sender<String>, looking: bool, standby_s: u64, hashes: Option<String>) {
    let mut recent_nonces = Vec::new();
    let (mut current_epoch, mut publisher) = match start(&hashes, &mut recent_nonces) {
        Ok(p) => {
            let epoch = BEACON_EPOCH.fetch_add(1, Ordering::AcqRel) + 1;
            set_started_at(epoch, Instant::now());
            let _ = ready.send("advertising".into());
            (epoch, Some(p))
        }
        Err(e) => {
            let _ = ready.send(e);
            return;
        }
    };
    let mut is_looking = looking;
    let mut held = false;
    let standby = (standby_s > 0).then(|| Duration::from_secs(standby_s.min(86400)));
    let mut next_standby = standby.map(|d| Instant::now() + d);
    let mut failures = 0u32;
    let mut retry = Instant::now();
    loop {
        let mut pulse = false;
        // Commands always interrupt the sleep. No health polling is needed
        // while the publisher is intentionally stopped.
        let tick = if held { Duration::from_secs(60) }
            else if is_looking { TICK } else { Duration::from_secs(2) };
        let wait = next_standby.filter(|_| !held && !is_looking)
            .map_or(tick, |t| t.saturating_duration_since(Instant::now()).min(tick));
        match rx.recv_timeout(wait) {
            Ok(Cmd::Stop) | Err(RecvTimeoutError::Disconnected) => break,
            Ok(Cmd::Pulse(req_epoch)) => {
                if pulse_needed(req_epoch, BEACON_EPOCH.load(Ordering::Acquire)) {
                    pulse = true;
                }
            }
            Ok(Cmd::Hold(h)) => held = h,
            Ok(Cmd::Mode(l)) => is_looking = l,
            Err(RecvTimeoutError::Timeout) => {}
        }
        if held {
            if let Some(p) = publisher.take() {
                p.stop();
                clear_started_at(current_epoch);
            }
            continue;
        }
        if !pulse && !is_looking && next_standby.is_some_and(|t| Instant::now() >= t) {
            pulse = true;
        }
        if !pulse && Instant::now() >= retry && !publisher.as_ref().is_some_and(|p| p.started()) {
            pulse = true;
        }
        if pulse {
            if let Some(p) = publisher.take() {
                p.stop();
            }
            clear_started_at(current_epoch);
            // A genuine silent gap, so the next start is a rising edge.
            let until = Instant::now() + GAP;
            let mut stop = false;
            while Instant::now() < until {
                match rx.recv_timeout(until.saturating_duration_since(Instant::now())) {
                    Ok(Cmd::Stop) | Err(RecvTimeoutError::Disconnected) => {
                        stop = true;
                        break;
                    }
                    Ok(Cmd::Hold(h)) => held = h,
                    Ok(Cmd::Mode(l)) => is_looking = l,
                    Ok(Cmd::Pulse(_)) | Err(RecvTimeoutError::Timeout) => {}
                }
            }
            if stop {
                break;
            }
            if !held {
                match start(&hashes, &mut recent_nonces) {
                    Ok(p) => {
                        current_epoch = BEACON_EPOCH.fetch_add(1, Ordering::AcqRel) + 1;
                        set_started_at(current_epoch, Instant::now());
                        publisher = Some(p);
                        BEACON_QUEUED.store(false, Ordering::Release);
                        failures = 0;
                        retry = Instant::now();
                    }
                    Err(e) => {
                        BEACON_QUEUED.store(waits_for_room(&e), Ordering::Release);
                        failures = (failures + 1).min(6);
                        retry = Instant::now() + Duration::from_secs(1 << failures);
                        log::warn!("Bluetooth restart deferred: {e}");
                    }
                }
            }
            next_standby = standby.map(|d| Instant::now() + d);
        }
    }
    clear_started_at(current_epoch);
    BEACON_QUEUED.store(false, Ordering::Release);
    if let Some(p) = publisher {
        p.stop();
    }
}

#[cfg(test)]
mod unit_tests {
    use super::*;

    fn assert_type_five(p: &[u8]) {
        assert_eq!(p.len(), 20);
        assert_eq!(&p[..11], &[0x05, 0x12, 0, 0, 0, 0, 0, 0, 0, 0, 0x01]);
        assert_eq!(p[19], 0);
    }

    #[test]
    fn each_start_replaces_only_the_duplicate_hash() {
        let hashes = Some("1122334411225566".to_owned());
        let mut recent = Vec::new();
        for _ in 0..5 {
            let (p, next) = payload_with_nonce(&hashes, &recent);
            assert_type_five(&p);
            assert_eq!(&p[11..15], &[0x11, 0x22, 0x33, 0x44]);
            assert_eq!(&p[17..19], &[0x55, 0x66]);
            let nonce = [p[15], p[16]];
            assert_eq!(next, Some(nonce));
            assert!(!recent.contains(&nonce));
            record_recent_nonce(&mut recent, nonce);
            assert!(![[0, 0], [0x11, 0x22], [0x33, 0x44], [0x55, 0x66]].contains(&nonce));
        }
    }

    #[test]
    fn anonymous_or_invalid_hashes_still_make_a_type_five_payload() {
        for hashes in [None, Some("1234".to_owned()), Some("invalid".to_owned())] {
            let (p, next) = payload_with_nonce(&hashes, &[[1, 2]]);
            assert_type_five(&p);
            assert_eq!(next, None);
        }
    }

    #[test]
    fn only_a_queued_advertisement_waits_for_room() {
        let said = |s: &str| format!("Bluetooth did not start advertising, status BluetoothLEAdvertisementPublisherStatus({s}) after 3 tries");
        assert!(waits_for_room(&said("1")));
        assert!(!waits_for_room(&said("5")));
        assert!(!waits_for_room("Failed"));
        assert!(waits_for_room("Bluetooth did not start advertising: org.bluez.Error.NotPermitted: Maximum advertisements reached (tries: 3)"));
        assert!(!waits_for_room("Bluetooth did not start advertising: Bluetooth is turned off (tries: 3)"));
    }

    #[test]
    fn a_successful_restart_satisfies_queued_pulses() {
        assert!(pulse_needed(7, 7));
        assert!(!pulse_needed(7, 8));
    }

    #[test]
    fn recent_nonces_keep_the_last_four_in_order() {
        let mut recent = Vec::new();
        let nonces = [[1, 0], [2, 0], [3, 0], [4, 0], [5, 0], [6, 0]];
        for (i, nonce) in nonces.into_iter().enumerate() {
            record_recent_nonce(&mut recent, nonce);
            assert_eq!(recent.as_slice(), &nonces[i.saturating_sub(3)..=i]);
        }
    }

    #[test]
    fn epoch_nonce_rejects_zero_reserved_and_recent_values() {
        let reserved = [[1, 2], [3, 4], [5, 6]];
        let recent = [[7, 8], [9, 10], [11, 12], [13, 14]];
        let mut candidates = [[0, 0]]
            .into_iter()
            .chain(reserved)
            .chain(recent)
            .chain([[15, 16], [17, 18]]);
        let nonce = pick_epoch_nonce(&reserved, &recent, || candidates.next().unwrap());
        assert_eq!(nonce, [15, 16]);
    }

    #[test]
    fn pre_nrpa_rotation_only_fires_after_deadline() {
        let start = Instant::now();
        let due = start + Duration::from_secs(14 * 60);
        let early = due - Duration::from_millis(1);
        assert!(!should_rotate_before_nrpa(Some(start), early));
        for now in [due, due + TICK] {
            assert!(should_rotate_before_nrpa(Some(start), now));
            assert!(!should_rotate_before_nrpa(None, now));
        }
        let mut slot = Some((2, start));
        clear_epoch_start(&mut slot, 1);
        assert_eq!(slot, Some((2, start)));
        clear_epoch_start(&mut slot, 2);
        assert_eq!(slot, None);
    }
}

#[cfg(all(test, windows))]
mod tests {
    use super::*;

    /// Needs a Bluetooth adapter: `cargo test -p nekodrop-airdrop -- --ignored beacon`.
    /// Windows unloads the Bluetooth components a while after the last COM thread
    /// ends; the second search then crashed the whole engine.
    #[test]
    #[ignore]
    fn the_beacon_starts_again_after_a_search_ended() {
        for _ in 0..2 {
            let before = BEACON_EPOCH.load(Ordering::Acquire);
            let b = Beacon::acquire(true);
            assert!(b.on, "{}", b.said);
            assert!(b.epoch() > before);
            drop(b);
            std::thread::sleep(Duration::from_secs(5));
        }
    }
}
