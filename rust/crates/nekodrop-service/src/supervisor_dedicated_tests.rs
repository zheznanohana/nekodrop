// SPDX-License-Identifier: GPL-2.0-only
use super::*;
use crate::airdrop::{Bus, InterfaceInfo};
use crate::supervisor::mock::MockHardwareBackend;
use std::path::PathBuf;

const BE200: &str = r"PCI\VEN_8086&DEV_272B&SUBSYS_17741A56&REV_1A\4&1";
const MT_A: &str = r"USB\VID_0E8D&PID_7612\CARD-A";
const MT_B: &str = r"USB\VID_0E8D&PID_7612\CARD-B";
const RTL: &str = r"USB\VID_0BDA&PID_C820\RTL-1";

fn be200() -> InterfaceInfo {
    InterfaceInfo {
        instance_id: BE200.into(),
        container_id: Some("container-be200".into()),
        bus: Bus::Pci,
        interface: "Killer BE1750x Wi-Fi (Netwaw18)".into(),
        model: "Intel Killer BE1750x (BE200 8086:272B)".into(),
        vendor_id: 0x8086,
        product_id: 0x272B,
        driver: "Netwaw18".into(),
        location: "PCI:slot=0".into(),
        serial: Some("BE200-SN".into()),
        network: "online".into(),
    }
}

fn rtl() -> InterfaceInfo {
    InterfaceInfo {
        instance_id: RTL.into(),
        container_id: Some("container-rtl".into()),
        bus: Bus::Usb,
        interface: "Realtek RTL8821CU USB interface".into(),
        model: "Realtek RTL8821CU (0BDA:C820)".into(),
        vendor_id: 0x0BDA,
        product_id: 0xC820,
        driver: "WinUSB".into(),
        location: "USB:port=1:4".into(),
        serial: None,
        network: "offline".into(),
    }
}

fn mt(instance: &str, location: &str, container: &str) -> InterfaceInfo {
    InterfaceInfo {
        instance_id: instance.into(),
        container_id: Some(container.into()),
        bus: Bus::Usb,
        interface: "USB interface (WinUSB)".into(),
        model: "MediaTek MT7612U (0E8D:7612)".into(),
        vendor_id: 0x0E8D,
        product_id: 0x7612,
        driver: "WinUSB".into(),
        location: location.into(),
        serial: None,
        network: "offline".into(),
    }
}

fn card_a() -> InterfaceInfo {
    mt(MT_A, "USB:bus=2;port_chain=[1, 3]", "container-mt-a")
}

fn card_b() -> InterfaceInfo {
    mt(MT_B, "USB:bus=2;port_chain=[1, 5]", "container-mt-b")
}

fn package_dir() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("..")
        .join("..")
        .join("..")
        .join("mt7612uradio")
}

fn plugin_host_with_package() -> (RadioPluginHost, tempfile::TempDir) {
    let package = package_dir();
    let raw = std::fs::read_to_string(package.join("radio.json")).unwrap();
    let base = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("..")
        .join("..")
        .join("target")
        .join("test-tmp");
    let _ = std::fs::create_dir_all(&base);
    let tmp = tempfile::Builder::new()
        .prefix("airdrop-plugin-")
        .tempdir_in(base)
        .unwrap();
    let plugin_dir = tmp.path().join("org.nekodrop.mt7612u-usb");
    std::fs::create_dir_all(&plugin_dir).unwrap();
    let exe = plugin_dir.join("nekodrop-mt7612u.exe");
    let fake_exe = b"fake-plugin-exe-for-offline-production-tests";
    std::fs::write(&exe, fake_exe).unwrap();
    let sha = nekodrop_contracts::service_protocol::sha256_hex(fake_exe);
    let mut manifest: Value = serde_json::from_str(&raw).unwrap();
    manifest["entry"]["exeSha256"] = json!(sha);
    std::fs::write(
        plugin_dir.join("radio.json"),
        serde_json::to_vec_pretty(&manifest).unwrap(),
    )
    .unwrap();
    let host = RadioPluginHost::load(tmp.path(), true, None);
    assert_eq!(host.plugins.len(), 1, "broken: {:?}", host.broken);
    assert!(host.broken.is_empty());
    (host, tmp)
}

fn setup(
    cfg: ServiceConfig,
    interfaces: Vec<InterfaceInfo>,
) -> (Supervisor, Arc<MockHardwareBackend>, Instant, tempfile::TempDir) {
    let (host, tmp) = plugin_host_with_package();
    let profile = host
        .all_profiles()
        .into_iter()
        .find(is_dedicated_airdrop_profile)
        .expect("dedicated profile");
    let h = Arc::new(MockHardwareBackend::with_profile(profile));
    h.set_airdrop_interfaces(interfaces);
    let s = Supervisor::with_backend(cfg, &host, h.clone());
    (s, h, Instant::now(), tmp)
}

fn select(s: &Supervisor, id: &str, t: Instant) -> Vec<Value> {
    s.dispatch(1, &json!({"do":"card-manual","instanceId":id}), t)
}

fn boot_ready(s: &Supervisor, h: &MockHardwareBackend, t: Instant) {
    h.line(r#"{"v":1,"event":"ready","channel":149}"#);
    s.tick(t);
    assert_eq!(s.snapshot()["radio"], "on");
}

fn active_card(which: &str) -> (Supervisor, Arc<MockHardwareBackend>, Instant, tempfile::TempDir) {
    let (s, h, t, tmp) = setup(ServiceConfig::default(), vec![be200(), card_a(), card_b()]);
    let reply = select(&s, which, t);
    assert_eq!(reply[0]["error"], "");
    s.tick(t + Duration::from_millis(10));
    boot_ready(&s, &h, t + Duration::from_millis(20));
    (s, h, t, tmp)
}

fn arg_value<'a>(launch: &'a RadioLaunch, flag: &str) -> Option<&'a str> {
    launch
        .args
        .iter()
        .position(|a| a == flag)
        .and_then(|i| launch.args.get(i + 1))
        .map(String::as_str)
}

fn count(ops: &[String], name: &str) -> usize {
    ops.iter().filter(|o| o.as_str() == name).count()
}

#[test]
fn production_cards_lists_interfaces_with_interface_model_location_network() {
    let (s, _h, t, _tmp) = setup(
        ServiceConfig::default(),
        vec![be200(), rtl(), card_a(), card_b()],
    );
    let reply = s.dispatch(1, &json!({"do":"cards"}), t);
    let rows = reply[0]["interfaces"].as_array().expect("interfaces array");
    assert_eq!(rows.len(), 4);
    for row in rows {
        for key in [
            "instanceId", "interface", "model", "location", "network", "driver",
            "eligible", "selected", "held",
        ] {
            assert!(row.get(key).is_some(), "missing {key}: {row}");
        }
    }
    let be = rows.iter().find(|r| r["instanceId"] == BE200).unwrap();
    assert_eq!(be["eligible"], false);
    assert_eq!(be["network"], "online");
    let a = rows.iter().find(|r| r["instanceId"] == MT_A).unwrap();
    let b = rows.iter().find(|r| r["instanceId"] == MT_B).unwrap();
    assert_eq!(a["eligible"], true);
    assert_eq!(b["eligible"], true);
    assert_ne!(a["key"], b["key"]);
    assert_eq!(a["model"], "MediaTek MT7612U (0E8D:7612)");
    assert_eq!(a["location"], "USB:bus=2;port_chain=[1, 3]");
    let rtl = rows.iter().find(|r| r["instanceId"] == RTL).unwrap();
    assert_eq!(rtl["eligible"], false);
    assert_eq!(reply[0]["airdrop"]["required"], true);
    assert_eq!(reply[0]["airdrop"]["held"], Value::Null);
}

#[test]
fn production_select_second_same_model_launches_149_20_and_exact_instance() {
    let (s, h, t, _tmp) = setup(
        ServiceConfig::default(),
        vec![be200(), card_a(), card_b()],
    );
    let reply = s.dispatch(
        1,
        &json!({"do":"card-manual","instanceId":MT_B,"containerId":"container-mt-b","location":"USB:bus=2;port_chain=[1, 5]"}),
        t,
    );
    assert_eq!(reply[0]["error"], "");
    assert_eq!(reply[0]["selected"], MT_B);
    s.tick(t + Duration::from_millis(10));
    let launch = h.last_launch().expect("plugin launched");
    assert_eq!(launch.exe_name, "nekodrop-mt7612u.exe");
    assert_eq!(launch.args[0], "149");
    assert_eq!(arg_value(&launch, "--width"), Some("20"));
    assert_eq!(arg_value(&launch, "--card-instance"), Some(MT_B));
    assert_eq!(arg_value(&launch, "--card-container"), Some("container-mt-b"));
    assert_eq!(
        arg_value(&launch, "--card-location"),
        Some("USB:bus=2;port_chain=[1, 5]")
    );
    assert!(!launch.args.iter().any(|a| a == "--he80"));
    assert!(!launch.args.iter().any(|a| a == "--sta-config"));
    assert_eq!(launch.awdl_he80_override, Some(false));
    let ops = h.ops();
    assert!(ops.contains(&"radio".into()));
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan", "connect-default"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
    let snap = s.snapshot();
    assert_eq!(snap["airdrop"]["selected"]["instanceId"], MT_B);
    assert_eq!(snap["channel"], 149);
    boot_ready(&s, &h, t + Duration::from_millis(20));
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_B);
    assert_eq!(s.snapshot()["airdrop"]["active"], true);
    let cards = s.dispatch(1, &json!({"do":"cards"}), t + Duration::from_millis(30));
    let rows = cards[0]["interfaces"].as_array().unwrap();
    let b = rows.iter().find(|r| r["instanceId"] == MT_B).unwrap();
    assert_eq!(b["selected"], true);
    assert_eq!(b["held"], true);
    let a = rows.iter().find(|r| r["instanceId"] == MT_A).unwrap();
    assert_eq!(a["selected"], false);
}

#[test]
fn production_enumeration_order_change_keeps_bound_card() {
    let (s, h, t, _tmp) = active_card(MT_A);
    let ops_before = h.ops().len();
    h.set_airdrop_interfaces(vec![card_b(), be200(), card_a()]);
    let reply = s.dispatch(1, &json!({"do":"airdrop-refresh"}), t + Duration::from_millis(30));
    assert_eq!(reply[0]["error"], "");
    s.tick(t + Duration::from_millis(31));
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A);
    let ops = h.ops();
    assert_eq!(count(&ops[ops_before..], "kill"), 0, "no release on mere reorder: {ops:?}");
    assert_eq!(count(&ops, "radio"), 1, "no relaunch on reorder: {ops:?}");
}

#[test]
fn production_busy_rejects_switch_and_idle_switch_releases_old_before_new() {
    let (s, h, t, _tmp) = active_card(MT_A);
    let ops0 = h.ops();
    s.dispatch(1, &json!({"do":"airdrop-transfer","busy":true}), t + Duration::from_millis(30));
    let rejected = select(&s, MT_B, t + Duration::from_millis(31));
    assert!(rejected[0]["error"].as_str().unwrap().contains("transfer"));
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A);
    assert_eq!(h.ops(), ops0, "busy rejection must not stop or launch");

    s.dispatch(1, &json!({"do":"airdrop-transfer","busy":false}), t + Duration::from_millis(32));
    let accepted = select(&s, MT_B, t + Duration::from_millis(33));
    assert_eq!(accepted[0]["error"], "");
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A, "old card not released before tick");
    s.tick(t + Duration::from_millis(34));
    let after_release = h.ops();
    assert_eq!(count(&after_release, "kill"), 1, "old actual card released: {after_release:?}");
    assert_eq!(count(&after_release, "radio"), 1, "new card not launched in same tick");
    assert_eq!(s.snapshot()["airdrop"]["held"], Value::Null);

    s.tick(t + Duration::from_millis(35));
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 1);
    assert_eq!(count(&ops, "radio"), 2);
    let first_kill = ops.iter().position(|o| o == "kill").unwrap();
    let last_radio = ops.iter().rposition(|o| o == "radio").unwrap();
    assert!(first_kill < last_radio, "release old before take new: {ops:?}");
    let launch = h.last_launch().unwrap();
    assert_eq!(arg_value(&launch, "--card-instance"), Some(MT_B));
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_B);
}

#[test]
fn production_missing_card_pauses_without_fallback_and_reselect_takes_new() {
    let (s, h, t, _tmp) = active_card(MT_A);
    h.set_airdrop_interfaces(vec![be200(), card_b()]);
    let reply = s.dispatch(1, &json!({"do":"airdrop-refresh"}), t + Duration::from_millis(30));
    assert!(reply[0]["error"].as_str().unwrap().contains("missing"));
    s.tick(t + Duration::from_millis(31));
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 1, "actual held card released: {ops:?}");
    assert_eq!(count(&ops, "radio"), 1, "no BE200/B fallback launch: {ops:?}");
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "error");
    assert_eq!(snap["airdrop"]["held"], Value::Null);
    assert_eq!(snap["airdrop"]["paused"], "cardMissing");
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan", "connect-default"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
    // Wake/tick must not auto-relaunch or fall back.
    s.dispatch(1, &json!({"do":"wake"}), t + Duration::from_millis(32));
    s.tick(t + Duration::from_millis(33));
    assert_eq!(count(&h.ops(), "radio"), 1);
    // Explicit reselect is required and only then B launches.
    let reply = select(&s, MT_B, t + Duration::from_millis(34));
    assert_eq!(reply[0]["error"], "");
    s.tick(t + Duration::from_millis(35));
    assert_eq!(count(&h.ops(), "radio"), 2);
    assert_eq!(arg_value(&h.last_launch().unwrap(), "--card-instance"), Some(MT_B));
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_B);
}

#[test]
fn production_identity_conflict_pauses_and_never_falls_back() {
    let (s, h, t, _tmp) = active_card(MT_A);
    let moved = mt(MT_A, "USB:bus=3;port_chain=[9, 9]", "container-mt-a");
    h.set_airdrop_interfaces(vec![be200(), moved, card_b()]);
    let reply = s.dispatch(1, &json!({"do":"airdrop-refresh"}), t + Duration::from_millis(30));
    assert!(reply[0]["error"].as_str().unwrap().contains("identity conflict"));
    s.tick(t + Duration::from_millis(31));
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 1);
    assert_eq!(count(&ops, "radio"), 1);
    let snap = s.snapshot();
    assert_eq!(snap["airdrop"]["held"], Value::Null);
    assert_eq!(snap["airdrop"]["paused"], "identityConflict");
    assert_eq!(snap["radio"], "error");
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
}

#[test]
fn production_idle_switch_releases_old_even_if_new_launch_fails() {
    let (s, h, t, _tmp) = active_card(MT_A);
    h.set_fail_radio(true);
    let reply = select(&s, MT_B, t + Duration::from_millis(30));
    assert_eq!(reply[0]["error"], "");
    assert_eq!(count(&h.ops(), "kill"), 0, "release is queued via Work::Return");
    s.tick(t + Duration::from_millis(31));
    let after_release = h.ops();
    assert_eq!(count(&after_release, "kill"), 1, "old released before launching new");
    assert_eq!(count(&after_release, "radio"), 1, "new card launch deferred to next tick");
    s.tick(t + Duration::from_millis(32));
    let ops = h.ops();
    assert_eq!(count(&ops, "radio"), 2, "new launch attempted");
    assert_eq!(count(&ops, "kill"), 1, "old release not repeated");
    let snap = s.snapshot();
    assert_eq!(snap["airdrop"]["held"], Value::Null);
    assert_eq!(snap["airdrop"]["paused"], "backendTakeFailed");
    assert_eq!(snap["radio"], "error");
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
    // Retry only by explicit reselect.
    h.set_fail_radio(false);
    assert_eq!(select(&s, MT_B, t + Duration::from_millis(33))[0]["error"], "");
    s.tick(t + Duration::from_millis(34));
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_B);
}

#[test]
fn production_crash_or_unplug_releases_actual_and_pauses_without_retry() {
    let (s, h, t, _tmp) = active_card(MT_A);
    h.set_radio_alive(false);
    s.tick(t + Duration::from_millis(30));
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 1, "actual card released on radio exit: {ops:?}");
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "error");
    assert_eq!(snap["airdrop"]["held"], Value::Null);
    assert_eq!(snap["airdrop"]["paused"], "radioFault");
    for ms in [100, 500, 1200, 4000] {
        s.tick(t + Duration::from_millis(ms));
    }
    let ops_after = h.ops();
    assert_eq!(count(&ops_after, "radio"), 1, "no auto relaunch: {ops_after:?}");
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan", "restart", "connect-default"] {
        assert!(!ops_after.contains(&forbidden.into()), "unexpected {forbidden}: {ops_after:?}");
    }
}

#[test]
fn production_suspend_releases_actual_and_requires_explicit_reselect() {
    let (s, h, t, _tmp) = active_card(MT_A);
    s.woke(t + Duration::from_secs(10));
    s.tick(t + Duration::from_secs(10));
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 1, "actual card released on sleep: {ops:?}");
    let snap = s.snapshot();
    assert_eq!(snap["airdrop"]["held"], Value::Null);
    assert_eq!(snap["airdrop"]["suspended"], true);
    assert_eq!(snap["airdrop"]["paused"], "suspended");
    assert_eq!(snap["radio"], "error");
    s.dispatch(1, &json!({"do":"wake"}), t + Duration::from_secs(11));
    s.tick(t + Duration::from_secs(11));
    s.tick(t + Duration::from_secs(12));
    assert_eq!(count(&h.ops(), "radio"), 1, "no automatic resume");
    let reply = select(&s, MT_A, t + Duration::from_secs(13));
    assert_eq!(reply[0]["error"], "");
    s.tick(t + Duration::from_secs(13));
    assert_eq!(count(&h.ops(), "radio"), 2);
    let snap = s.snapshot();
    assert_eq!(snap["airdrop"]["suspended"], false);
    assert_eq!(snap["airdrop"]["held"]["instanceId"], MT_A);
    let ops = h.ops();
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan", "restart"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
}

#[test]
fn production_stop_off_and_shutdown_release_only_actual_held_card() {
    let (s, h, t, _tmp) = active_card(MT_A);
    s.dispatch(1, &json!({"do":"stop"}), t + Duration::from_millis(30));
    s.tick(t + Duration::from_millis(31));
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 1);
    assert_eq!(s.snapshot()["airdrop"]["held"], Value::Null);
    assert_eq!(s.snapshot()["radio"], "off");
    s.dispatch(1, &json!({"do":"stop"}), t + Duration::from_millis(32));
    s.tick(t + Duration::from_millis(33));
    assert_eq!(count(&h.ops(), "kill"), 1);
    assert_eq!(select(&s, MT_B, t + Duration::from_millis(34))[0]["error"], "");
    s.tick(t + Duration::from_millis(35));
    boot_ready(&s, &h, t + Duration::from_millis(36));
    let kills_before = count(&h.ops(), "kill");
    s.dispatch(1, &json!({"do":"mode","mode":"off"}), t + Duration::from_millis(37));
    s.tick(t + Duration::from_millis(38));
    assert_eq!(count(&h.ops(), "kill"), kills_before + 1);
    assert_eq!(s.snapshot()["airdrop"]["held"], Value::Null);
    assert_eq!(s.snapshot()["radio"], "off");
    s.dispatch(1, &json!({"do":"mode","mode":"ondemand"}), t + Duration::from_millis(39));
    assert_eq!(select(&s, MT_A, t + Duration::from_millis(39))[0]["error"], "");
    s.tick(t + Duration::from_millis(40));
    boot_ready(&s, &h, t + Duration::from_millis(41));
    let kills_before = count(&h.ops(), "kill");
    s.shutdown();
    assert!(count(&h.ops(), "kill") >= kills_before + 1);
    assert_eq!(s.snapshot()["airdrop"]["held"], Value::Null);
    let ops = h.ops();
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan", "restart", "connect-default"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
}

#[test]
fn production_pressure_commands_do_not_drop_release() {
    let (s, h, t, _tmp) = active_card(MT_A);
    for i in 0..80 {
        let cmd = match i % 4 {
            0 => json!({"do":"cards"}),
            1 => json!({"do":"touch"}),
            2 => json!({"do":"panel-visible","on":true}),
            _ => json!({"do":"airdrop-refresh"}),
        };
        let _ = s.handle_command((i % 7) as u64, &cmd);
    }
    s.dispatch(1, &json!({"do":"stop"}), t + Duration::from_millis(50));
    s.tick(t + Duration::from_millis(51));
    assert_eq!(count(&h.ops(), "kill"), 1, "release must not be dropped");
    assert_eq!(s.snapshot()["airdrop"]["held"], Value::Null);
}

#[test]
fn production_manifest_and_firmware_license_rules() {
    let (host, _tmp) = plugin_host_with_package();
    let profile = host.all_profiles().into_iter().next().unwrap();
    assert_eq!(profile.plugin_id.as_deref(), Some(crate::airdrop::DEDICATED_PLUGIN_ID));
    assert!(is_dedicated_airdrop_profile(&profile));
    assert_eq!(profile.vendor_id, "0E8D");
    assert_eq!(profile.device_id, "7612");
    assert_eq!(profile.proxy_inf_name, "");
    assert!(!profile.capabilities.supports_concurrent_wifi);
    let meta = profile.plugin_launch.as_ref().unwrap();
    assert!(meta.dedicated);
    assert_eq!(meta.firmware_dir, "firmware");
    assert_eq!(meta.firmware_required, vec!["mt7662_rom_patch.bin", "mt7662.bin"]);
    let raw = std::fs::read_to_string(package_dir().join("radio.json")).unwrap();
    let manifest = nekodrop_contracts::radio_manifest::RadioPluginManifest::parse(&raw).unwrap();
    assert_eq!(manifest.capabilities.channels, vec![149]);
    assert_eq!(manifest.firmware.as_ref().unwrap().required.len(), 2);
    let raw_json: Value = serde_json::from_str(&raw).unwrap();
    assert!(raw_json["entry"].get("exeSha256").is_none());
    assert!(!package_dir().join("nekodrop-mt7612u.exe").exists());
    assert!(!package_dir().join("radio.json.sig").exists());

    let base = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("..")
        .join("..")
        .join("target")
        .join("test-tmp");
    let _ = std::fs::create_dir_all(&base);
    let tmp = tempfile::Builder::new().prefix("firmware-").tempdir_in(base).unwrap();
    let plugin_dir = tmp.path().join("org.nekodrop.mt7612u-usb");
    std::fs::create_dir_all(&plugin_dir).unwrap();
    let exe = plugin_dir.join("nekodrop-mt7612u.exe");
    std::fs::write(&exe, b"x").unwrap();
    let mut p = profile.clone();
    p.plugin_launch.as_mut().unwrap().exe_path = Some(exe.to_string_lossy().into_owned());
    assert!(crate::airdrop::verify_plugin_firmware(&p).unwrap_err().contains("missing"));
    let fw = plugin_dir.join("firmware");
    std::fs::create_dir_all(&fw).unwrap();
    std::fs::write(fw.join("mt7662_rom_patch.bin"), b"placeholder-not-firmware").unwrap();
    std::fs::write(fw.join("mt7662.bin"), b"placeholder-not-firmware").unwrap();
    assert!(crate::airdrop::verify_plugin_firmware(&p).is_ok());

    assert!(package_dir().join("licenses/HowlDrop-MIT.txt").is_file());
    assert!(package_dir().join("licenses/mt7662-firmware.txt").is_file());
    fn no_bin(dir: &std::path::Path) {
        for entry in std::fs::read_dir(dir).unwrap() {
            let path = entry.unwrap().path();
            if path.is_dir() {
                no_bin(&path);
            } else {
                let ext = path.extension().and_then(|e| e.to_str()).unwrap_or("");
                assert_ne!(ext.to_ascii_lowercase(), "bin", "bundled firmware: {path:?}");
            }
        }
    }
    no_bin(&package_dir());
}

#[test]
fn production_boot_with_saved_identity_uses_dedicated_path_not_be200() {
    let cfg = ServiceConfig {
        mode: NetMode::OnDemand,
        airdrop_card_instance: MT_A.into(),
        airdrop_card_container: "container-mt-a".into(),
        airdrop_card_location: "USB:bus=2;port_chain=[1, 3]".into(),
        ..Default::default()
    };
    let (s, h, t, _tmp) = setup(cfg, vec![be200(), card_a(), card_b()]);
    s.boot();
    s.tick(t);
    let ops = h.ops();
    for forbidden in ["radio", "proxy", "vendor", "backup", "restore-ipv4", "restore-wlan"] {
        assert!(!ops.contains(&forbidden.into()), "on-demand boot must not {forbidden}: {ops:?}");
    }
    s.dispatch(1, &json!({"do":"wake"}), t + Duration::from_millis(10));
    s.tick(t + Duration::from_millis(10));
    boot_ready(&s, &h, t + Duration::from_millis(20));
    let launch = h.last_launch().expect("saved identity launched");
    assert_eq!(arg_value(&launch, "--card-instance"), Some(MT_A));
    assert_eq!(launch.args[0], "149");
    assert_eq!(arg_value(&launch, "--width"), Some("20"));
    let ops = h.ops();
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
}

#[test]
fn production_plugin_without_selection_never_uses_builtin_or_be200() {
    let (s, h, t, _tmp) = setup(ServiceConfig::default(), vec![be200(), card_a(), card_b()]);
    s.boot();
    s.tick(t);
    let ops = h.ops();
    assert!(!ops.contains(&"find".into()), "must not auto-find a built-in card: {ops:?}");
    assert!(!ops.contains(&"radio".into()), "must not auto-start anything: {ops:?}");
    assert!(!ops.contains(&"proxy".into()));
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "off");
    assert_eq!(snap["airdrop"]["paused"], "awaitingSelection");
    assert_eq!(snap["airdrop"]["selected"], Value::Null);
    assert_eq!(snap["hardwareId"], "USB\\VID_0E8D&PID_7612");
    s.dispatch(1, &json!({"do":"wake","fromBle":true}), t + Duration::from_millis(5));
    s.dispatch(1, &json!({"do":"touch"}), t + Duration::from_millis(6));
    s.tick(t + Duration::from_millis(10));
    let ops = h.ops();
    assert!(!ops.contains(&"find".into()));
    assert!(!ops.contains(&"radio".into()));
    let legacy = s.dispatch(
        1,
        &json!({"do":"card-manual","hw":"PCI\\VEN_8086&DEV_272B","model":"be200"}),
        t + Duration::from_millis(11),
    );
    assert!(legacy[0]["error"].as_str().unwrap().contains("explicit instanceId"));
    assert!(!h.ops().contains(&"find".into()));
    assert_eq!(s.snapshot()["airdrop"]["selected"], Value::Null);
    let reply = select(&s, MT_B, t + Duration::from_millis(12));
    assert_eq!(reply[0]["error"], "");
    s.tick(t + Duration::from_millis(13));
    assert_eq!(arg_value(&h.last_launch().unwrap(), "--card-instance"), Some(MT_B));
}

#[test]
fn production_long_identity_is_passed_exactly_to_plugin() {
    let instance = r"USB\VID_0E8D&PID_7612\FIXTURE-0001";
    let location = "USB:bus=PCIROOT(00)#PCI(0100)#USBROOT(0);port_chain=[9]";
    let mut card = mt(instance, location, "");
    card.container_id = None;
    card.serial = Some("FIXTURE-SERIAL".into());
    let (s, h, t, _tmp) = setup(ServiceConfig::default(), vec![be200(), card]);
    let reply = s.dispatch(
        1,
        &json!({"do":"card-manual","instanceId":instance,"location":location,"serial":"FIXTURE-SERIAL"}),
        t,
    );
    assert_eq!(reply[0]["error"], "");
    s.tick(t + Duration::from_millis(5));
    let launch = h.last_launch().expect("plugin launched");
    assert_eq!(launch.args[0], "149");
    assert_eq!(arg_value(&launch, "--width"), Some("20"));
    assert_eq!(arg_value(&launch, "--card-instance"), Some(instance));
    assert_eq!(arg_value(&launch, "--card-location"), Some(location));
    assert_eq!(arg_value(&launch, "--card-serial"), Some("FIXTURE-SERIAL"));
    assert_eq!(arg_value(&launch, "--card-container"), None);
}

#[test]
fn production_single_card_select_ready_and_stop_releases_only_card() {
    let (s, h, t, _tmp) = setup(ServiceConfig::default(), vec![card_a()]);
    let reply = select(&s, MT_A, t);
    assert_eq!(reply[0]["error"], "");
    assert_eq!(reply[0]["selected"], MT_A);
    s.tick(t + Duration::from_millis(10));
    boot_ready(&s, &h, t + Duration::from_millis(20));
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A);
    s.dispatch(1, &json!({"do":"stop"}), t + Duration::from_millis(30));
    s.tick(t + Duration::from_millis(31));
    let ops = h.ops();
    assert_eq!(count(&ops, "radio"), 1);
    assert_eq!(count(&ops, "kill"), 1);
    assert_eq!(s.snapshot()["airdrop"]["held"], Value::Null);
    assert_eq!(s.snapshot()["radio"], "off");
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan", "restart"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
}

#[test]
fn production_different_model_dual_card_rejects_non_airdrop_and_never_takes_be200() {
    let (s, h, t, _tmp) = setup(ServiceConfig::default(), vec![be200(), card_a()]);
    let cards = s.dispatch(1, &json!({"do":"cards"}), t);
    let rows = cards[0]["interfaces"].as_array().unwrap();
    assert_eq!(rows.len(), 2);
    let be = rows.iter().find(|r| r["instanceId"] == BE200).unwrap();
    assert_eq!(be["eligible"], false);
    let rejected = select(&s, BE200, t + Duration::from_millis(1));
    assert!(rejected[0]["error"].as_str().unwrap().contains("not a USB"));
    s.tick(t + Duration::from_millis(2));
    let ops = h.ops();
    assert_eq!(count(&ops, "radio"), 0);
    assert!(!ops.contains(&"proxy".into()) && !ops.contains(&"vendor".into()));

    let accepted = select(&s, MT_A, t + Duration::from_millis(3));
    assert_eq!(accepted[0]["error"], "");
    s.tick(t + Duration::from_millis(4));
    boot_ready(&s, &h, t + Duration::from_millis(5));
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A);
    let ops = h.ops();
    assert_eq!(count(&ops, "radio"), 1);
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
}

#[test]
fn production_hot_unplug_and_replug_same_instance_requires_explicit_reselect() {
    let (s, h, t, _tmp) = active_card(MT_A);
    h.set_airdrop_interfaces(vec![be200(), card_b()]);
    let reply = s.dispatch(1, &json!({"do":"airdrop-refresh"}), t + Duration::from_millis(30));
    assert!(reply[0]["error"].as_str().unwrap().contains("missing"));
    s.tick(t + Duration::from_millis(31));
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 1);
    assert_eq!(count(&ops, "radio"), 1);
    assert_eq!(s.snapshot()["airdrop"]["paused"], "cardMissing");
    assert_eq!(s.snapshot()["airdrop"]["held"], Value::Null);
    s.dispatch(1, &json!({"do":"wake"}), t + Duration::from_millis(32));
    s.tick(t + Duration::from_millis(33));
    assert_eq!(count(&h.ops(), "radio"), 1);

    // Replug the same instance/location, with enumeration order changed.
    h.set_airdrop_interfaces(vec![card_b(), card_a(), be200()]);
    let refreshed = s.dispatch(1, &json!({"do":"airdrop-refresh"}), t + Duration::from_millis(34));
    assert_eq!(refreshed[0]["error"], "");
    s.tick(t + Duration::from_millis(35));
    assert_eq!(count(&h.ops(), "radio"), 1, "replug must stay paused");
    assert_eq!(s.snapshot()["airdrop"]["paused"], "cardMissing");

    let accepted = select(&s, MT_A, t + Duration::from_millis(36));
    assert_eq!(accepted[0]["error"], "");
    s.tick(t + Duration::from_millis(37));
    boot_ready(&s, &h, t + Duration::from_millis(38));
    let ops = h.ops();
    assert_eq!(count(&ops, "radio"), 2);
    assert_eq!(count(&ops, "kill"), 1);
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A);
    assert_eq!(s.snapshot()["airdrop"]["paused"], Value::Null);
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
}

#[test]
fn production_release_failure_retains_held_card_and_retries_two_false_then_true() {
    let (s, h, t, _tmp) = active_card(MT_A);
    h.set_stop_failures(2);
    let tf = t + Duration::from_millis(30);
    s.dispatch(1, &json!({"do":"stop"}), tf);
    let first_tick = tf + Duration::from_millis(1);
    s.tick(first_tick);
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "error");
    assert_eq!(snap["airdrop"]["paused"], "releaseFailed");
    assert_eq!(snap["airdrop"]["held"]["instanceId"], MT_A);
    assert_eq!(snap["airdrop"]["selected"]["instanceId"], MT_A);
    assert_eq!(snap["airdrop"]["active"], false);
    let detail = snap["airdrop"]["pauseDetail"].as_str().unwrap();
    assert!(detail.contains(MT_A) && detail.contains("still running"), "{detail}");
    assert_eq!(s.lock().rt.card.as_ref().unwrap().instance_id, MT_A);
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 1);
    assert_eq!(count(&ops, "radio"), 1);

    // The first automatic retry is not due yet.
    s.tick(first_tick + Duration::from_millis(900));
    assert_eq!(count(&h.ops(), "kill"), 1);
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A);

    // First retry: second false, still held and still no launch/fallback.
    let second_tick = first_tick + Duration::from_millis(1001);
    s.tick(second_tick);
    let snap = s.snapshot();
    assert_eq!(snap["airdrop"]["paused"], "releaseFailed");
    assert_eq!(snap["airdrop"]["held"]["instanceId"], MT_A);
    assert_eq!(s.lock().rt.card.as_ref().unwrap().instance_id, MT_A);
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 2);
    assert_eq!(count(&ops, "radio"), 1);

    // Second retry is delayed; then true confirms exit and only then clears held.
    s.tick(second_tick + Duration::from_millis(1999));
    assert_eq!(count(&h.ops(), "kill"), 2);
    s.tick(second_tick + Duration::from_millis(2000));
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "off");
    assert_eq!(snap["airdrop"]["paused"], Value::Null);
    assert_eq!(snap["airdrop"]["held"], Value::Null);
    assert_eq!(snap["airdrop"]["selected"]["instanceId"], MT_A);
    assert!(s.lock().rt.card.is_none());
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 3);
    assert_eq!(count(&ops, "radio"), 1, "retry must not launch another radio");
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan", "restart"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
}

#[test]
fn production_release_failure_blocks_switch_refresh_retry_while_busy_then_explicit_retry() {
    let (s, h, t, _tmp) = active_card(MT_A);
    h.set_stop_failures(1);
    let tf = t + Duration::from_millis(30);
    s.dispatch(1, &json!({"do":"stop"}), tf);
    s.tick(tf + Duration::from_millis(1));
    assert_eq!(s.snapshot()["airdrop"]["paused"], "releaseFailed");

    let switch = select(&s, MT_B, tf + Duration::from_millis(10));
    assert!(switch[0]["error"].as_str().unwrap().contains("release"));
    let refresh = s.dispatch(1, &json!({"do":"airdrop-refresh"}), tf + Duration::from_millis(11));
    assert!(refresh[0]["error"].as_str().unwrap().contains("still running"));
    s.dispatch(1, &json!({"do":"wake"}), tf + Duration::from_millis(12));
    s.tick(tf + Duration::from_millis(100));
    let snap = s.snapshot();
    assert_eq!(snap["airdrop"]["paused"], "releaseFailed");
    assert_eq!(snap["airdrop"]["held"]["instanceId"], MT_A);
    assert_eq!(count(&h.ops(), "radio"), 1);
    assert_eq!(count(&h.ops(), "kill"), 1);

    // A transfer blocks even the explicit release retry and automatic retry.
    s.dispatch(1, &json!({"do":"airdrop-transfer","busy":true}), tf + Duration::from_millis(110));
    let busy_retry = s.dispatch(1, &json!({"do":"airdrop-retry-release"}), tf + Duration::from_millis(111));
    assert!(!busy_retry[0]["error"].as_str().unwrap().is_empty());
    let busy_select = select(&s, MT_A, tf + Duration::from_millis(112));
    assert!(busy_select[0]["error"].as_str().unwrap().contains("transfer"));
    s.tick(tf + Duration::from_millis(1500));
    assert_eq!(count(&h.ops(), "kill"), 1);
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A);

    s.dispatch(1, &json!({"do":"airdrop-transfer","busy":false}), tf + Duration::from_millis(1600));
    let retry = s.dispatch(1, &json!({"do":"airdrop-retry-release"}), tf + Duration::from_millis(1601));
    assert_eq!(retry[0]["error"], "");
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A, "not cleared before stop");
    s.tick(tf + Duration::from_millis(1602));
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "off");
    assert_eq!(snap["airdrop"]["paused"], Value::Null);
    assert_eq!(snap["airdrop"]["held"], Value::Null);
    assert!(s.lock().rt.card.is_none());
    assert_eq!(count(&h.ops(), "kill"), 2);
    assert_eq!(count(&h.ops(), "radio"), 1);
}

#[test]
fn production_release_failure_fault_keeps_card_and_held_row_retry_restores_fault_pause() {
    let (s, h, t, _tmp) = active_card(MT_A);
    h.set_stop_failures(1);
    let tf = t + Duration::from_millis(30);
    h.line(r#"{"v":1,"event":"fault","kind":"usb","detail":"fixture fault"}"#);
    s.tick(tf);
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "error");
    assert_eq!(snap["airdrop"]["paused"], "releaseFailed");
    assert_eq!(snap["airdrop"]["held"]["instanceId"], MT_A);
    assert_eq!(s.lock().rt.card.as_ref().unwrap().instance_id, MT_A);
    assert_eq!(count(&h.ops(), "kill"), 1);
    assert_eq!(count(&h.ops(), "radio"), 1);

    // Clicking the held row is the explicit retry; selecting another is rejected.
    let other = select(&s, MT_B, tf + Duration::from_millis(5));
    assert!(other[0]["error"].as_str().unwrap().contains("release"));
    let retry = select(&s, MT_A, tf + Duration::from_millis(6));
    assert_eq!(retry[0]["error"], "");
    assert_eq!(retry[0]["releaseRetry"], true);
    s.tick(tf + Duration::from_millis(7));
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "error");
    assert_eq!(snap["airdrop"]["paused"], "radioFault");
    assert_eq!(snap["airdrop"]["held"], Value::Null);
    assert_eq!(snap["detail"], "fixture fault");
    assert_eq!(count(&h.ops(), "kill"), 2);
    assert_eq!(count(&h.ops(), "radio"), 1);
    // Fault pause still requires explicit reselect; no auto relaunch.
    s.dispatch(1, &json!({"do":"wake"}), tf + Duration::from_secs(3));
    s.tick(tf + Duration::from_secs(3));
    assert_eq!(count(&h.ops(), "radio"), 1);
}

#[test]
fn production_sleep_release_failure_keeps_held_card_until_retry_restores_suspended_pause() {
    let (s, h, t, _tmp) = active_card(MT_A);
    h.set_stop_failures(1);
    let sleep = t + Duration::from_secs(10);
    s.woke(sleep);
    s.tick(sleep + Duration::from_millis(1));
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "error");
    assert_eq!(snap["airdrop"]["paused"], "releaseFailed");
    assert_eq!(snap["airdrop"]["suspended"], true);
    assert_eq!(snap["airdrop"]["held"]["instanceId"], MT_A);
    assert_eq!(s.lock().rt.card.as_ref().unwrap().instance_id, MT_A);
    assert_eq!(count(&h.ops(), "kill"), 1);

    // Before the automatic retry is due, wake must not clear or relaunch.
    s.dispatch(1, &json!({"do":"wake"}), sleep + Duration::from_millis(100));
    s.tick(sleep + Duration::from_millis(100));
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A);
    assert_eq!(count(&h.ops(), "radio"), 1);

    // Retry confirms exit; the original sleep pause remains and still blocks wake.
    s.tick(sleep + Duration::from_millis(1100));
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "error");
    assert_eq!(snap["airdrop"]["paused"], "suspended");
    assert_eq!(snap["airdrop"]["suspended"], true);
    assert_eq!(snap["airdrop"]["held"], Value::Null);
    assert!(s.lock().rt.card.is_none());
    assert_eq!(count(&h.ops(), "kill"), 2);
    assert_eq!(count(&h.ops(), "radio"), 1);
    s.dispatch(1, &json!({"do":"wake"}), sleep + Duration::from_millis(1200));
    s.tick(sleep + Duration::from_millis(1200));
    assert_eq!(count(&h.ops(), "radio"), 1);
    let again = select(&s, MT_A, sleep + Duration::from_millis(1300));
    assert_eq!(again[0]["error"], "");
    s.tick(sleep + Duration::from_millis(1301));
    assert_eq!(count(&h.ops(), "radio"), 2);
    assert_eq!(s.snapshot()["airdrop"]["held"]["instanceId"], MT_A);
}

#[test]
fn production_idle_switch_release_failure_holds_old_card_before_new_launch() {
    let (s, h, t, _tmp) = active_card(MT_A);
    h.set_stop_failures(1);
    let tf = t + Duration::from_millis(30);
    let accepted = select(&s, MT_B, tf);
    assert_eq!(accepted[0]["error"], "");
    s.tick(tf + Duration::from_millis(1));
    let snap = s.snapshot();
    assert_eq!(snap["airdrop"]["paused"], "releaseFailed");
    assert_eq!(snap["airdrop"]["held"]["instanceId"], MT_A);
    assert_eq!(snap["airdrop"]["selected"]["instanceId"], MT_B);
    assert_eq!(s.lock().rt.card.as_ref().unwrap().instance_id, MT_A);
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 1);
    assert_eq!(count(&ops, "radio"), 1, "new card must not launch before old exits");

    // Retry confirms A exited, then the already-requested B launch runs next tick.
    s.tick(tf + Duration::from_millis(1001));
    assert!(s.lock().rt.card.is_none());
    assert_eq!(s.snapshot()["airdrop"]["held"], Value::Null);
    let ops = h.ops();
    assert_eq!(count(&ops, "kill"), 2);
    assert_eq!(count(&ops, "radio"), 1);
    s.tick(tf + Duration::from_millis(1002));
    let ops = h.ops();
    assert_eq!(count(&ops, "radio"), 2);
    let launch = h.last_launch().unwrap();
    assert_eq!(arg_value(&launch, "--card-instance"), Some(MT_B));
    let snap = s.snapshot();
    assert_eq!(snap["airdrop"]["held"]["instanceId"], MT_B);
    assert_eq!(snap["airdrop"]["paused"], Value::Null);
    let first_kill = ops.iter().rposition(|o| o == "kill").unwrap();
    let last_radio = ops.iter().rposition(|o| o == "radio").unwrap();
    assert!(first_kill < last_radio);
    for forbidden in ["proxy", "vendor", "backup", "restore-ipv4", "restore-wlan", "restart"] {
        assert!(!ops.contains(&forbidden.into()), "unexpected {forbidden}: {ops:?}");
    }
}

#[test]
fn production_shutdown_release_failure_retries_same_card_and_does_not_resume() {
    let (s, h, _t, _tmp) = active_card(MT_A);
    h.set_stop_failures(1);
    // The first stop fails; shutdown keeps ticking past the failed Return and
    // confirms the same card's exit on the retry before returning.
    s.shutdown();
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "off");
    assert_eq!(snap["airdrop"]["paused"], Value::Null);
    assert_eq!(snap["airdrop"]["held"], Value::Null);
    assert!(s.lock().rt.card.is_none());
    assert_eq!(count(&h.ops(), "kill"), 2);
    assert_eq!(count(&h.ops(), "radio"), 1, "shutdown must not relaunch");
}
