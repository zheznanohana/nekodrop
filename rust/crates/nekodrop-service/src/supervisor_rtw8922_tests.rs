// SPDX-License-Identifier: GPL-2.0-only
//! Offline tests for the opt-in RTL8922AE station and its recovery paths.
use super::*;

fn experiment(channel: i32) -> (Supervisor, Arc<MockHardwareBackend>, Instant) {
    let profile = builtin_profiles()
        .into_iter()
        .find(|p| p.requires_fixed_station())
        .unwrap();
    let h = Arc::new(MockHardwareBackend::with_profile(profile));
    h.state().interface_id = Some(Uuid::from_u128(7));
    h.state().current = Some(WlanNetwork {
        ssid: "Home".into(),
        channel,
        bssid: "02:00:00:00:00:01".into(),
        security: "WPA2-Personal".into(),
        passphrase: Some("test-only".into()),
        ..Default::default()
    });
    let cfg = ServiceConfig {
        pin_channel: channel,
        mode: NetMode::Concurrent,
        ..Default::default()
    };
    let s = Supervisor::with_backend(cfg, &RadioPluginHost::default(), h.clone());
    (s, h, Instant::now())
}

fn request_concurrent(s: &Supervisor, t: Instant) {
    s.boot();
    s.dispatch(1, &json!({"do":"mode","mode":"concurrent"}), t);
}

#[test]
fn installation_or_restart_does_not_opt_in_even_with_a_saved_pin() {
    for pin in [0, 44, 149] {
        let (s, h, t) = experiment(44);
        s.lock().config.pin_channel = pin;
        s.boot();
        s.tick(t);
        assert_eq!(s.snapshot()["effectiveMode"], "ondemand");
        assert!(!h.state().proxy);
        assert!(!h.state().ops.iter().any(|op| op == "backup" || op == "radio"));
    }
}

#[test]
fn wake_returns_to_windows_once_and_does_not_reuse_the_old_link() {
    let (s, h, t) = menu(44);
    select(&s, &h, t, 44);
    h.state().current.as_mut().unwrap().channel = 149;
    for dt in [15, 16, 120] {
        s.woke(t + sec(dt));
        s.tick(t + sec(dt));
    }
    s.dispatch(1, &json!({"do":"wake","fromBle":true}), t + sec(121));
    s.tick(t + sec(121));
    assert_eq!(s.snapshot()["effectiveMode"], "off");
    assert_eq!(s.lock().effective_pin(), 0);
    assert!(s.lock().config.station_tap_id.is_none());
    h.ordered(&["radio", "release", "vendor", "connect-default"]);
    let m = h.state();
    assert!(!m.proxy && !m.radio && !m.awdl);
    for op in ["proxy", "radio", "release", "vendor"] {
        assert_eq!(m.ops.iter().filter(|v| *v == op).count(), 1, "{op}");
    }
}

fn assert_stopped(s: &Supervisor, h: &MockHardwareBackend, t: Instant, attempts: usize) {
    for dt in [1, 3, 8, 35, 120, 300] {
        s.tick(t + sec(dt));
    }
    assert_eq!(s.state(), RadioState::Error);
    let inner = s.lock();
    assert!(inner.rt.hold && !inner.rt.wanted && inner.rt.card.is_none());
    assert!(inner.rt.retry_at.is_none() && inner.rt.pending.is_none());
    assert!(inner.config.station_tap_id.is_none());
    let m = h.state();
    assert!(!m.proxy && !m.radio);
    for op in [
        "proxy",
        "radio",
        "release",
        "vendor",
        "restore-ipv4",
        "connect-default",
    ] {
        assert_eq!(
            m.ops.iter().filter(|v| *v == op).count(),
            attempts,
            "{op}: {:?}",
            m.ops
        );
    }
}

// Start with the installed app's Off + automatic channel configuration.
// Use the real service commands, event parser and watchdog, not state injection.
fn menu(channel: i32) -> (Supervisor, Arc<MockHardwareBackend>, Instant) {
    let (s, h, t) = experiment(channel);
    {
        let mut inner = s.lock();
        inner.config.mode = NetMode::Off;
        inner.config.pin_channel = 0;
        inner.config.start_channel = 6;
        inner.config.peer_channel = if channel == 44 { 149 } else { 44 };
        inner.config.quick_release_ondemand = true;
        inner.config.high_throughput = true;
        inner.config.station_wifi6 = true;
        inner.config.data_plane_accel = true;
    }
    h.state().current = Some(WlanNetwork {
        ssid: "Home".into(),
        bssid: "02:00:00:00:00:01".into(),
        channel,
        security: "WPA2-Personal".into(),
        passphrase: Some("test-only".into()),
        ..Default::default()
    });
    s.boot();
    s.tick(t);
    assert!(!h.state().proxy);
    h.state().ops.clear();
    (s, h, t + sec(1))
}

fn select(s: &Supervisor, h: &MockHardwareBackend, t: Instant, ch: i32) {
    s.dispatch(1, &json!({"do":"mode","mode":"concurrent"}), t);
    s.tick(t);
    h.ordered(&["current", "tap", "backup", "link-only", "proxy", "radio"]);
    let launch = h.state().last_launch.clone().unwrap();
    assert_eq!(launch.args[0], ch.to_string());
    assert!(launch.args.windows(2).any(|a| a == ["--sta-config", "sta.conf"]));
    assert_eq!(launch.awdl_he80_override, Some(false));
    h.line(&format!("ready on channel {ch}"));
    h.line("event: wifi connected");
    s.tick(t + sec(1));
    h.line("client connected");
    s.tick(t + sec(2));
    let snap = s.snapshot();
    assert_eq!(snap["radio"], "on");
    assert_eq!(snap["effectiveMode"], "concurrent");
    assert_eq!(snap["wifi"], "connected");
    assert_eq!(snap["pinChannel"], if ch == 149 { 149 } else { 0 }, "must not persist the temporary pin");
    assert_eq!(snap["channel"], ch);
    assert_eq!(snap["known"], json!([]));
    assert_eq!(snap["highThroughput"], false);
    assert!(!snap["supportedOptions"].as_array().unwrap().iter().any(|k| k == "highThroughput"));
    assert!(snap["stationTapId"].is_string());
    let inner = s.lock();
    assert_eq!(inner.effective_pin(), ch);
    let cfg = inner.launch_config();
    assert!(!cfg.high_throughput && !cfg.station_wifi6 && !cfg.data_plane_accel);
    assert!(h.state().awdl);
}

fn waking() -> (Supervisor, Arc<MockHardwareBackend>, Instant) {
    let (s, h, t) = menu(44);
    select(&s, &h, t, 44);
    s.tick(t + sec(22));
    assert!(s.lock().rt.confirmed);
    assert_eq!(s.snapshot()["fixedStation"], true);
    h.state().ops.clear();
    // Simulate the worker's long-tick notification (pre-sleep timestamp).
    s.woke(t + sec(30));
    let now = t + sec(187);
    s.tick(now);
    assert_eq!(s.snapshot()["stationRestorePending"], true);
    assert_eq!(s.snapshot()["effectiveMode"], "off");
    assert!(!h.state().proxy);
    assert!(s.lock().rt.net.is_none());
    h.ordered(&["kill","release","vendor","restore-wlan","connect-default","sync-wake"]);
    (s,h,now)
}

#[test]
fn resume_waits_for_native_ipv4_and_rechecks_the_link_after_interface_recreation() {
    let (s, h, t) = waking();
    let link = h.state().current.take();
    h.state().interface_id = Some(Uuid::from_u128(87));
    s.woke(t + sec(1)); // duplicate wake while Windows is reconnecting
    s.tick(t + sec(1));
    h.state().current = link;
    h.state().no_gateway = true;
    s.dispatch(1, &json!({"do":"wake","fromBle":true}), t + sec(5));
    s.tick(t + sec(5));
    assert!(!h.state().ops.iter().any(|v| v == "current" || v == "backup" || v == "proxy"));
    h.state().no_gateway = false;
    s.tick(t + sec(11));
    h.ordered(&["native-ipv4","current","backup","link-only","proxy","radio"]);
    assert_eq!(s.snapshot()["stationRestorePending"], false);
    assert_eq!(s.snapshot()["pinChannel"], 0);
    assert_eq!(s.lock().effective_pin(), 44);
    assert!(!s.lock().rt.confirmed);
    h.line("ready on channel 44");
    h.line("event: wifi connected");
    s.tick(t + sec(12));
    h.line("client connected");
    s.tick(t + sec(13));
    s.tick(t + sec(32));
    s.tick(t + sec(33));
    s.tick(t + sec(90));
    assert_eq!(s.state(), RadioState::On);
    assert!(s.lock().rt.fixed.verify_resume_by.is_none());
    assert_eq!(s.snapshot()["effectiveMode"], "concurrent");
    assert_eq!(h.state().ops.iter().filter(|v| *v == "proxy").count(), 1);
}

#[test]
fn resume_never_follows_a_new_ap_or_tap_and_expires_without_ble_retry() {
    for reason in ["ssid","roam","channel","security","tap","busy","driver","denied","no-ip"] {
        let (s, h, t) = waking();
        {
            let mut m = h.state();
            match reason {
                "ssid" => m.current.as_mut().unwrap().ssid = "Other".into(),
                "roam" => m.current.as_mut().unwrap().bssid = "02:00:00:00:00:02".into(),
                "channel" => m.current.as_mut().unwrap().channel = 149,
                "security" => m.current.as_mut().unwrap().security = "WPA3".into(),
                "tap" => m.tap_id = Some(Uuid::from_u128(77)),
                "busy" => m.tap_busy = true,
                "driver" => m.driver_problem = 10,
                "denied" => m.access_denied = true,
                _ => m.no_gateway = true,
            }
        }
        for dt in [1,15,59,60] { s.tick(t + sec(dt)); }
        assert_eq!(s.snapshot()["stationRestorePending"], false, "{reason}");
        h.state().no_gateway = false;
        s.dispatch(1, &json!({"do":"wake","fromBle":true}), t + sec(61));
        s.tick(t + sec(62));
        assert_eq!(s.snapshot()["effectiveMode"], "off");
        assert!(!h.state().ops.iter().any(|v| v == "current" || v == "proxy"), "{reason}");
    }
}

#[test]
fn user_intent_cancels_a_pending_resume_even_when_the_radio_already_shows_off() {
    for cmd in [
        json!({"do":"stop"}), json!({"do":"client-quit"}),
        json!({"do":"mode","mode":"off"}), json!({"do":"mode","mode":"ondemand"}),
        json!({"do":"pin-channel","channel":149}), json!({"do":"wifi-disconnect"}),
    ] {
        let (s,h,t) = waking();
        s.dispatch(1, &cmd, t + sec(1));
        s.tick(t + sec(2));
        assert_eq!(s.snapshot()["stationRestorePending"], false, "{cmd}");
        assert!(!h.state().ops.iter().any(|v| v == "backup" || v == "proxy"), "{cmd}");
    }
}

#[test]
fn resumed_launch_checks_the_live_ap_again_after_backup() {
    let (s, h, t) = waking();
    h.state().after_backup = Some(|m| m.current.as_mut().unwrap().channel = 149);
    s.tick(t + sec(1));
    s.tick(t + sec(70));
    h.ordered(&["current","backup","link-only"]);
    assert_eq!(s.state(), RadioState::Error);
    assert!(!h.state().ops.iter().any(|v| v == "proxy"));
}

#[test]
fn resumed_session_needs_both_a_fresh_gateway_reply_and_an_awdl_attachment() {
    for silent in [true,false] {
        let (s, h, t) = waking();
        s.tick(t + sec(1));
        h.state().silent = silent;
        h.line("ready on channel 44");
        h.line("event: wifi connected");
        s.tick(t + sec(2));
        if silent { h.line("client connected"); }
        for dt in [3,22,40,60,61,120] { s.tick(t + sec(dt)); }
        assert_eq!(s.snapshot()["effectiveMode"], "off");
        assert!(!h.state().proxy);
        h.ordered(&["proxy","radio","release","vendor","restore-wlan"]);
        assert_eq!(h.state().ops.iter().filter(|v| *v == "proxy").count(), 1);
    }
}

#[test]
fn unconfirmed_or_experimental_channel_does_not_opt_in_to_reentry() {
    for ch in [44,149] {
        let (s, h, t) = menu(ch);
        if ch == 149 { s.lock().config.pin_channel = ch; }
        select(&s, &h, t, ch);
        if ch == 149 { s.tick(t + sec(22)); }
        s.woke(t + sec(25));
        s.tick(t + sec(25));
        s.tick(t + sec(27));
        assert_eq!(s.snapshot()["stationRestorePending"], false);
        assert_eq!(s.snapshot()["effectiveMode"], "off");
        assert!(!h.state().proxy);
    }
}

#[test]
fn menu_concurrent_stays_on_across_send_receive_and_idle() {
    for ch in [44, 149] {
        let (s, h, t) = menu(ch);
        if ch == 149 { s.lock().config.pin_channel = ch; }
        select(&s, &h, t, ch);
        // The v3.2 desktop client uses wake/touch on Send, touch on an
        // incoming offer, then transfer-done for either direction.
        for (dt, msg) in [
            (3, json!({"do":"panel-visible","on":true})),
            (4, json!({"do":"wake"})),
            (5, json!({"do":"touch"})),
            (6, json!({"do":"panel-visible","on":false})),
            (165, json!({"do":"touch"})),
            (240, json!({"do":"transfer-done"})),
            (300, json!({"do":"touch"})),
            (601, json!({"do":"transfer-done"})),
            (1801, json!({"do":"status"})),
        ] {
            h.line(if ch == 44 { "event: peer-channel 149" } else { "event: peer-channel 44" });
            s.dispatch(1, &msg, t + sec(dt));
            s.tick(t + sec(dt));
            assert_eq!(s.state(), RadioState::On);
            assert_eq!(s.snapshot()["channel"], ch);
            assert_eq!(s.snapshot()["wifi"], "connected");
            assert!(h.state().proxy && s.lock().rt.station);
        }
        s.dispatch(1, &json!({"do":"mode","mode":"off"}), t + sec(1802));
        s.tick(t + sec(1802));
        assert_eq!(s.lock().effective_pin(), if ch == 149 { 149 } else { 0 });
        assert_eq!(s.state(), RadioState::Off);
        h.ordered(&["radio","awdld","ping","dns","release","vendor","connect-default"]);
        let m = h.state();
        for op in ["radio", "proxy", "awdld", "release", "vendor"] {
            assert_eq!(m.ops.iter().filter(|v| *v == op).count(), 1, "{op}");
        }
        assert!(!m.radio && !m.proxy && !m.awdl);
    }
}

#[test]
fn reselect_reads_windows_again_and_client_quit_returns_the_card() {
    let (s, h, t) = menu(44);
    select(&s, &h, t, 44);
    s.dispatch(1, &json!({"do":"mode","mode":"off"}), t + sec(3));
    s.tick(t + sec(3));
    h.state().current.as_mut().unwrap().bssid = "02:00:00:00:00:02".into();
    h.state().ops.clear();
    select(&s, &h, t + sec(4), 44);
    h.ordered(&["station:02:00:00:00:00:02"]);
    let reply = s.dispatch(1, &json!({"do":"client-quit"}), t + sec(7));
    assert!(reply.iter().any(|v| v["event"] == "client-quit"));
    s.tick(t + sec(8));
    assert!(!h.state().proxy);
    assert_eq!(s.lock().effective_pin(), 0);
    assert_eq!(s.state(), RadioState::Off);
}

#[test]
fn menu_rejects_wrong_pin_unusable_link_and_mid_backup_drift() {
    for case in ["auto-149","2g","off-social","explicit-mismatch","no-bssid","no-link","busy","occupied","roam","not-personal"] {
        let (s, h, t) = menu(44);
        match case {
            "auto-149" => h.state().current.as_mut().unwrap().channel = 149,
            "2g" => h.state().current.as_mut().unwrap().channel = 6,
            "off-social" => h.state().current.as_mut().unwrap().channel = 36,
            "explicit-mismatch" => s.lock().config.pin_channel = 149,
            "no-bssid" => h.state().current.as_mut().unwrap().bssid.clear(),
            "no-link" => h.state().current = None,
            "busy" => h.state().tap_busy = true,
            "occupied" => h.state().after_backup = Some(|m| m.tap_busy = true),
            "roam" => h.state().after_backup = Some(|m| m.current.as_mut().unwrap().channel = 149),
            "not-personal" => h.state().current.as_mut().unwrap().security = "WPA3".into(),
            _ => unreachable!(),
        }
        s.dispatch(1, &json!({"do":"mode","mode":"concurrent"}), t);
        s.tick(t);
        assert_stopped(&s, &h, t, 0);
        assert!(!s.lock().rt.follow_windows_channel, "{case}");
    }
}

#[test]
fn rtl_unsupported_does_not_silently_fall_back_to_ondemand() {
    let (s, h, t) = menu(44);
    select(&s, &h, t, 44);
    h.line("event: wifi-unsupported no-ccmp");
    s.tick(t + sec(3));
    s.dispatch(1, &json!({"do":"wake"}), t + sec(5));
    assert_stopped(&s, &h, t + sec(6), 1);
    assert_ne!(s.snapshot()["effectiveMode"], "ondemand");
}

#[test]
fn incompatible_ap_is_reported_without_reclaiming_the_adapter_or_reading_a_profile() {
    for from_demand in [false, true] {
        for (ch, security, label) in [
            (36, "WPA3", "WPA3"), (44, "WPA3", "WPA3"),
            (36, "WPA2-Personal", "WPA2-Personal"), (149, "WPA2-Personal", "WPA2-Personal"),
            (44, "unrecognized private data", "?"),
        ] {
            let (s, h, t) = menu(ch);
            h.state().current.as_mut().unwrap().security = security.into();
            if from_demand {
                s.dispatch(1, &json!({"do":"mode","mode":"ondemand"}), t);
                s.dispatch(1, &json!({"do":"wake"}), t);
                s.tick(t);
                h.line("ready on channel 149");
                s.tick(t + sec(1));
                assert!(h.state().proxy);
            }
            h.state().ops.clear();
            s.dispatch(1, &json!({"do":"mode","mode":"concurrent"}), t + sec(2));
            for dt in [2, 3, 6, 65] { s.tick(t + sec(dt)); }
            let frame = s.snapshot();
            assert_eq!(frame["radio"], "error");
            assert_eq!(frame["stationMismatch"], json!({"security":label,"channel":ch}));
            let detail = frame["detail"].as_str().unwrap();
            assert!(detail.contains("WPA2-Personal") && detail.contains(&format!("channel {ch}")));
            assert!(!detail.contains("changed") && !detail.contains("Home")
                && !detail.contains("private") && !detail.contains("02:00:"));
            assert!(!s.lock().rt.wanted);
            assert!(!h.state().proxy);
            assert!(!h.state().ops.iter().any(|op| matches!(op.as_str(),
                "profiles" | "current" | "backup" | "proxy" | "radio" | "apply-ipv4")));
            assert_eq!(h.state().ops.iter().filter(|op| *op == "vendor").count(), usize::from(from_demand));
            // An explicit retry re-reads the live network and removes the old explanation.
            h.state().current.as_mut().unwrap().channel = 44;
            h.state().current.as_mut().unwrap().security = "WPA2-Personal".into();
            s.dispatch(1, &json!({"do":"mode","mode":"concurrent"}), t + sec(70));
            s.tick(t + sec(70));
            assert!(s.snapshot().get("stationMismatch").is_none());
            assert!(h.state().proxy);
        }
    }
}

#[test]
fn real_link_changes_after_the_ready_probe_are_not_incompatible_networks() {
    for (case, message) in [
        ("gateway", "IPv4"), ("lost", "unavailable"), ("roam", "AP or security changed"),
        ("auth", "AP or security changed"),
    ] {
        let (s, h, t) = waking();
        let now = t + sec(2);
        let (epoch, target, after_sleep) = s.poll_reentry(now).unwrap();
        let Some(Work::Launch(ch)) = s.lock().rt.pending.take() else { panic!("no launch") };
        h.state().ops.clear();
        match case {
            "gateway" => h.state().no_gateway = true,
            "lost" => h.state().current = None,
            "roam" => h.state().current.as_mut().unwrap().bssid = "02:00:00:00:00:02".into(),
            "auth" => h.state().current.as_mut().unwrap().security = "WPA3".into(),
            _ => unreachable!(),
        }
        s.launch(epoch, ch, now, Some((target, after_sleep))).unwrap();
        let f = s.snapshot();
        assert_eq!(f["radio"], "error");
        assert!(f["detail"].as_str().unwrap().contains(message), "{case}");
        assert!(f.get("stationMismatch").is_none());
        assert!(!h.state().ops.iter().any(|op| matches!(op.as_str(), "current" | "backup" | "proxy")));
    }
}

#[test]
fn rtl_ondemand_switch_restores_native_before_reading_the_ap() {
    let (s, h, t) = menu(44);
    s.dispatch(1, &json!({"do":"mode","mode":"ondemand"}), t);
    s.dispatch(1, &json!({"do":"wake"}), t);
    s.tick(t);
    h.line("ready on channel 149");
    s.tick(t + sec(1));
    assert!(h.state().proxy);
    h.state().ops.clear();
    s.dispatch(1, &json!({"do":"mode","mode":"concurrent"}), t + sec(2));
    s.tick(t + sec(2));
    s.tick(t + sec(3));
    h.ordered(&["vendor", "restore-wlan", "current", "backup", "link-only", "proxy", "radio"]);
    assert_eq!(s.lock().effective_pin(), 44);
}

#[test]
fn linked_rtl_ignores_off_channel_scans_and_does_not_switch_aps() {
    let (s, h, t) = menu(44);
    select(&s, &h, t, 44);
    for action in ["wifi-scan","wifi-auto","wifi-forget","wifi-connect"] {
        let r = s.dispatch(2, &json!({"do":action,"ssid":"Other"}), t + sec(4));
        if action == "wifi-connect" {
            assert!(r.iter().any(|v| v["event"] == action && v["error"].as_str().is_some_and(|e| !e.is_empty())));
        }
        s.tick(t + sec(5));
    }
    assert!(!s.lock().scanning);
    assert_eq!(s.snapshot()["ssid"], "Home");
    assert_eq!(s.snapshot()["wifi"], "connected");
    assert!(!h.state().ops.iter().any(|o| o.starts_with("scan")));
    s.dispatch(2, &json!({"do":"wifi-disconnect"}), t + sec(6));
    s.tick(t + sec(6));
    assert!(!h.state().proxy);
    assert_eq!(s.snapshot()["mode"], "off");
}

#[test]
fn stock_daemon_rejected_before_reading_keys_or_taking_the_card() {
    let (s, h, t) = menu(44);
    h.state().stock_rtw89 = true;
    s.dispatch(1, &json!({"do":"mode","mode":"concurrent"}), t);
    s.tick(t);
    assert_stopped(&s, &h, t, 0);
    let m = h.state();
    assert!(m.ops.iter().any(|op| op == "station-capability"));
    assert!(!m.ops.iter().any(|op| matches!(op.as_str(),
        "current" | "profiles" | "tap" | "backup" | "proxy" | "radio"
    )));
}

#[test]
fn preflight_leaves_the_windows_connection_alone() {
    for case in [
        "no-ap",
        "wrong-channel",
        "non-social-pin",
        "driver",
        "unsupported",
        "manual",
        "no-tap",
        "wrong-tap",
        "firmware",
        "backup",
        "user-off",
        "access-denied",
        "remembered",
    ] {
        let (s, h, t) = experiment(44);
        match case {
            "no-ap" => h.state().current = None,
            "wrong-channel" => h.state().current.as_mut().unwrap().channel = 149,
            "non-social-pin" => s.lock().config.pin_channel = 6,
            "driver" => h.state().driver_problem = 10,
            "unsupported" => h.state().current.as_mut().unwrap().passphrase = None,
            "manual" => s.lock().rt.manual = true,
            "user-off" => s.lock().rt.user_off = true,
            "access-denied" => h.state().access_denied = true,
            "remembered" => {
                s.lock().config.unsupported_networks.insert(
                    "Home".into(),
                    crate::config::UnsupportedNetwork {
                        reason: "unsupported".into(),
                        seen_utc: utc(now_ms()),
                    },
                );
            }
            "no-tap" => h.state().no_tap = true,
            "wrong-tap" => h.state().wrong_tap = true,
            "firmware" => h.state().fail_firmware = true,
            "backup" => h.state().fail_backup = true,
            _ => unreachable!(),
        }
        request_concurrent(&s, t);
        s.tick(t);
        assert_stopped(&s, &h, t, 0);
        let m = h.state();
        if matches!(case, "access-denied" | "no-ap" | "wrong-channel" | "non-social-pin") {
            assert!(!m.ops.iter().any(|op| op == "current" || op == "profiles"), "{case}");
        }
        assert_eq!(
            m.ops.iter().any(|x| x == "backup"),
            case == "backup",
            "{case}"
        );
        assert!(
            !m.ops.iter().any(|x| matches!(
                x.as_str(),
                "restore-wlan" | "sync-wake" | "restart" | "apply-ipv4" | "save-ipv4"
            )),
            "{case}: {:?}",
            m.ops
        );
    }
}

#[test]
fn native_changes_during_backup_cancel_before_proxy() {
    type Change = (&'static str, fn(&mut Sim));
    let changes: &[Change] = &[
        ("channel", |m| m.current.as_mut().unwrap().channel = 149),
        ("disconnect", |m| m.current = None),
        ("roam", |m| m.current.as_mut().unwrap().bssid = "02:00:00:00:00:02".into()),
        ("ssid", |m| m.current.as_mut().unwrap().ssid = "Other".into()),
        ("security", |m| m.current.as_mut().unwrap().security = "WPA3".into()),
        ("access-denied", |m| m.access_denied = true),
        ("code10", |m| m.driver_problem = 10),
        ("adapter-recreated", |m| m.interface_id = Some(Uuid::from_u128(77))),
        ("tap-removed", |m| m.no_tap = true),
        ("tap-id-mismatch", |m| m.wrong_tap = true),
        ("tap-replaced", |m| m.tap_id = Some(Uuid::from_u128(88))),
    ];
    for &(name, change) in changes {
        let (s, h, t) = experiment(44);
        h.state().after_backup = Some(change);
        request_concurrent(&s, t);
        s.tick(t);
        {
            let m = h.state();
            assert!(m.ops.iter().any(|op| op == "backup"), "{name}");
            assert!(!m.proxy, "{name}: {:?}", m.ops);
        }
        assert_stopped(&s, &h, t, 0);
        s.shutdown();
        let m = h.state();
        assert!(!m.ops.iter().any(|op| matches!(op.as_str(),
            "proxy" | "radio" | "restore-wlan" | "restore-ipv4" | "apply-ipv4" | "vendor"
        )), "{name}: {:?}", m.ops);
    }
}

#[test]
fn unchanged_personal_ap_is_rechecked_without_reloading_profiles() {
    for channel in [44, 149] {
        let (s, h, t) = experiment(channel);
        h.state().current = Some(WlanNetwork {
            ssid: "Home".into(),
            bssid: "02:00:00:00:00:01".into(),
            channel,
            security: "WPA2-Personal".into(),
            passphrase: Some("test-only".into()),
            ..Default::default()
        });
        request_concurrent(&s, t);
        s.tick(t);
        h.ordered(&["tap", "backup", "find", "tap", "link-only", "proxy", "radio"]);
        let m = h.state();
        assert!(m.proxy && m.radio);
        assert!(!m.ops.iter().any(|op| op == "profiles"));
    }
}

#[test]
fn shutdown_does_not_restore_native_or_already_returned_card() {
    for started in [false, true] {
        let (s, h, t) = experiment(44);
        h.state().no_tap = !started;
        h.state().fail_radio = started;
        request_concurrent(&s, t);
        s.tick(t);
        let attempts = usize::from(started);
        assert_stopped(&s, &h, t, attempts);
        s.shutdown();
        let m = h.state();
        for op in [
            "vendor",
            "restore-ipv4",
            "restore-wlan",
            "connect-default",
            "sync-wake",
        ] {
            assert_eq!(
                m.ops.iter().filter(|v| *v == op).count(),
                attempts,
                "{op}: {:?}",
                m.ops
            );
        }
    }
}

#[test]
fn busy_vendor_driver_retries_only_the_hand_back() {
    let (s, h, t) = experiment(149);
    h.state().busy = true;
    h.state().fail_radio = true;
    request_concurrent(&s, t);
    for dt in [0, 1, 2, 3, 8, 35, 300] {
        s.tick(t + sec(dt));
    }
    assert_eq!(s.state(), RadioState::Error);
    h.ordered(&[
        "proxy",
        "radio",
        "release",
        "vendor",
        "vendor",
        "restore-ipv4",
        "connect-default",
    ]);
    let m = h.state();
    assert!(!m.proxy && !m.radio);
    for op in [
        "proxy",
        "radio",
        "release",
        "restore-ipv4",
        "connect-default",
    ] {
        assert_eq!(
            m.ops.iter().filter(|v| *v == op).count(),
            1,
            "{op}: {:?}",
            m.ops
        );
    }
}

#[test]
fn failed_radio_returns_once_on_both_channels() {
    for channel in [44, 149] {
        let (s, h, t) = experiment(channel);
        h.state().fail_radio = true;
        request_concurrent(&s, t);
        s.tick(t);
        assert_stopped(&s, &h, t, 1);
        {
            let m = h.state();
            let args = &m.last_launch.as_ref().unwrap().args;
            assert_eq!(args[0], channel.to_string());
            assert!(args.windows(2).any(|w| w == ["--sta-config", "sta.conf"]));
        }
        h.ordered(&[
            "tap",
            "backup",
            "proxy",
            "apply-ipv4",
            "radio",
            "release",
            "vendor",
            "restore-ipv4",
            "restore-wlan",
            "prefer Home",
            "connect-default",
        ]);
    }
}

#[test]
fn exited_radio_does_not_retake_the_card() {
    let (s, h, t) = experiment(44);
    request_concurrent(&s, t);
    s.tick(t);
    assert!(h.state().proxy);
    h.state().radio = false;
    assert_stopped(&s, &h, t, 1);
}

// Simulate Ready/connected events without running a radio or opening a TAP.
fn running(connected: bool) -> (Supervisor, Arc<MockHardwareBackend>, Instant) {
    let (s, h, t) = experiment(44);
    request_concurrent(&s, t);
    s.tick(t);
    assert!(h.state().proxy);
    h.state().awdl = true;
    {
        let mut inner = s.lock();
        inner.state = RadioState::On;
        inner.mode_changing = false;
        if connected {
            inner.wifi_state("connected", "", false, t);
        }
    }
    s.tick(t);
    (s, h, t)
}

#[test]
fn fixed_join_failures_do_not_restart_without_the_pinned_ap() {
    for wired in [false, true] {
        let (s, h, t) = running(false);
        for dt in 1..=3 {
            let mut inner = s.lock();
            assert!(inner.fixed_station_active());
            inner.wifi_state("failed", "link lost", wired, t + sec(dt));
            assert_eq!(inner.rt.net.as_ref().map(|n| n.channel), Some(44));
            assert!(inner.rt.pending.is_none());
        }
        // Leave the original association deadline intact and hand back once.
        s.tick(t + sec(21));
        assert_stopped(&s, &h, t + sec(21), 1);
    }
}

#[test]
fn slow_start_still_gets_a_full_association_window() {
    let (s, h, t) = experiment(149);
    request_concurrent(&s, t);
    s.tick(t);
    s.tick(t + sec(32));
    {
        let mut inner = s.lock();
        inner.state = RadioState::On;
        inner.mode_changing = false;
    }
    s.tick(t + sec(33));
    s.tick(t + sec(53));
    assert!(h.state().proxy);
    s.lock().wifi_state("connected", "", false, t + sec(53));
    s.tick(t + sec(74));
    assert_eq!(s.state(), RadioState::On);
    h.ordered(&["ping", "dns"]);
}

#[test]
fn missing_gateway_returns_after_grace_without_rejoin() {
    let (s, h, t) = running(true);
    h.state().no_gateway = true;
    for n in [20, 75, 91, 106, 121] {
        s.tick(t + sec(n));
        assert!(h.state().proxy);
    }
    s.tick(t + sec(136));
    assert_stopped(&s, &h, t + sec(136), 1);
    assert!(!h.state().ops.iter().any(|o| o == "rejoin"));
}

#[test]
fn never_answered_ping_is_not_a_disconnect() {
    let (s, h, t) = running(true);
    h.state().silent = true;
    for dt in [20, 35, 50, 65, 80, 95, 110, 125, 140, 155, 300] {
        s.tick(t + sec(dt));
    }
    assert_eq!(s.state(), RadioState::On);
    assert!(h.state().proxy);
    assert_eq!(s.lock().rt.failures, 0);
    assert!(!h.state().ops.iter().any(|o| o == "rejoin"));
}

#[test]
fn previously_responsive_gateway_stops_answering() {
    let (s, h, t) = running(true);
    stalled_gateway(&s, &h, t);
    assert_stopped(&s, &h, t + sec(80), 1);
}

fn stalled_gateway(s: &Supervisor, h: &MockHardwareBackend, t: Instant) {
    s.tick(t + sec(20));
    h.state().silent = true;
    for dt in [35, 50, 65, 80] {
        s.tick(t + sec(dt));
    }
    h.ordered(&["ping", "dns", "rejoin"]);
    assert!(s.lock().rt.fixed.gateway.waiting());
    assert!(h.state().proxy);
}

#[test]
fn gateway_rejoins_the_same_ap_once_then_hands_back_on_recurrence() {
    for ch in [44, 149] {
        let (s, h, t) = menu(ch);
        if ch == 149 { s.lock().config.pin_channel = ch; }
        select(&s, &h, t, ch);
        let at = t + sec(1);
        stalled_gateway(&s, &h, at);
        for (dt, state) in [(81, "failed"), (87, "associating"), (89, "connected")] {
            h.line(&format!("event: wifi {state}"));
            s.tick(at + sec(dt));
        }
        // A reconnect event is not proof of gateway reachability.
        assert!(s.lock().rt.fixed.gateway.waiting());
        h.state().silent = false;
        s.tick(at + sec(109));
        assert!(s.lock().rt.fixed.gateway == Repair::Used);
        assert_eq!(s.snapshot()["channel"], ch);
        assert_eq!(s.snapshot()["wifi"], "connected");
        assert_eq!(s.state(), RadioState::On);
        h.state().silent = true;
        for dt in [124, 139, 154, 169] {
            s.tick(at + sec(dt));
        }
        assert_stopped(&s, &h, at + sec(169), 1);
        let m = h.state();
        assert_eq!(m.ops.iter().filter(|o| *o == "rejoin").count(), 1);
        assert_eq!(m.ops.iter().filter(|o| *o == "awdld").count(), 1);
        assert!(!m.ops.iter().any(|o| o.starts_with("scan")));
    }
}

#[test]
fn rejoin_deadline_covers_lost_command_and_renewed_dhcp_grace() {
    for lost_route in [false, true] {
        let (s, h, t) = running(true);
        stalled_gateway(&s, &h, t);
        if lost_route {
            h.line("event: wifi failed");
            s.tick(t + sec(81));
            h.state().no_gateway = true;
            h.line("event: wifi connected");
            s.tick(t + sec(90));
        }
        for dt in [95, 110, 125, 129] {
            s.tick(t + sec(dt));
            assert!(h.state().proxy);
        }
        s.tick(t + sec(130));
        assert_eq!(s.snapshot()["detail"], "RTL8922AE Wi-Fi rejoin timed out");
        assert_stopped(&s, &h, t + sec(130), 1);
    }
}

#[test]
fn fixed_station_cross_checks_the_same_tap_before_disrupting_a_live_link() {
    for ch in [44, 149] {
        let (s, h, t) = menu(ch);
        if ch == 149 {
            s.lock().config.pin_channel = ch;
        }
        select(&s, &h, t, ch);
        s.tick(t + sec(21));
        h.state().silent = true;
        for dt in [36, 51, 66] {
            s.tick(t + sec(dt));
        }
        assert_eq!(s.lock().rt.failures, 3);
        h.state().tap_online = true;
        for dt in [81, 96, 111, 126, 141, 156, 171] {
            s.tick(t + sec(dt));
            assert!(s.lock().rt.confirmed);
            assert_eq!(s.lock().rt.failures, 0);
            assert!(s.snapshot()["stationRejoining"].is_null());
        }
        assert!(s.lock().rt.fixed.gateway == Repair::Available);
        assert!(!h.state().ops.iter().any(|op| op == "rejoin" || op == "vendor"));
        // Once both signals disappear, a real outage can still trigger recovery.
        h.state().tap_online = false;
        for dt in [186, 201, 216, 231] {
            s.tick(t + sec(dt));
        }
        assert_eq!(s.snapshot()["stationRejoining"], true);
        assert_eq!(h.state().ops.iter().filter(|op| *op == "rejoin").count(), 1);
    }
}

#[test]
fn fixed_rejoin_accepts_verified_tap_before_the_original_timeout() {
    for ch in [44, 149] {
        let (s, h, t) = menu(ch);
        if ch == 149 {
            s.lock().config.pin_channel = ch;
        }
        select(&s, &h, t, ch);
        let at = t + sec(1);
        stalled_gateway(&s, &h, at);
        assert_eq!(s.snapshot()["stationRejoining"], true);
        // Five seconds to re-associate, then five more to restore Internet.
        // The gateway does not answer ICMP at any point in this repair.
        h.line("event: wifi failed");
        s.tick(at + sec(81));
        h.line("event: wifi connected");
        s.tick(at + sec(86));
        h.state().tap_online = true;
        s.tick(at + sec(90));
        assert!(s.lock().rt.fixed.gateway.waiting());
        s.tick(at + sec(91));
        assert!(s.lock().rt.fixed.gateway == Repair::Used);
        assert!(s.lock().rt.confirmed);
        assert!(s.snapshot()["stationRejoining"].is_null());
        s.tick(at + sec(130));
        let snap = s.snapshot();
        assert_eq!(snap["radio"], "on");
        assert_eq!(snap["channel"], ch);
        assert_eq!(snap["wifi"], "connected");
        assert_eq!(snap["detail"], "");
        let m = h.state();
        assert!(m.radio && m.proxy && m.awdl);
        for op in ["radio", "awdld", "dns", "rejoin"] {
            assert_eq!(m.ops.iter().filter(|v| *v == op).count(), 1, "{op}");
        }
        assert!(!m.ops.iter().any(|op| op == "vendor" || op.starts_with("scan")));
    }
}

#[test]
fn fixed_repair_probes_at_five_second_intervals_but_never_rejoins_twice() {
    let (s, h, t) = running(true);
    stalled_gateway(&s, &h, t);
    h.line("event: wifi failed");
    s.tick(t + sec(81));
    h.line("event: wifi connected");
    s.tick(t + sec(90));
    let start = h.state().ops.len();
    for dt in 91..125 {
        s.tick(t + sec(dt));
        assert!(s.lock().rt.fixed.gateway.waiting());
        assert!(h.state().proxy);
    }
    assert_eq!(h.state().ops[start..].iter().filter(|op| *op == "ping").count(), 6);
    h.state().silent = false;
    s.tick(t + sec(125));
    s.tick(t + sec(131));
    assert!(s.lock().rt.fixed.gateway == Repair::Used);
    assert_eq!(s.state(), RadioState::On);
    assert_eq!(h.state().ops.iter().filter(|op| *op == "rejoin").count(), 1);
}

#[test]
fn stale_wrong_or_missing_tap_does_not_cancel_the_rejoin_deadline() {
    for case in ["lost-command", "no-route", "wrong-tap", "silent"] {
        let (s, h, t) = running(true);
        let events = Arc::new(Mutex::new(Vec::new()));
        let sink = events.clone();
        let s = s.with_log_callback(Arc::new(move |line| {
            if let Some(tag) = line.strip_prefix("rtw8922-sta: gateway-") {
                sink.lock().unwrap().push(tag.to_string());
            }
        }));
        stalled_gateway(&s, &h, t);
        if case != "lost-command" {
            h.line("event: wifi failed");
            s.tick(t + sec(81));
            h.line("event: wifi connected");
            s.tick(t + sec(90));
        }
        h.state().tap_online = case != "silent";
        h.state().no_gateway = case == "no-route";
        if case == "wrong-tap" {
            h.state().tap_id = Some(Uuid::from_u128(11));
        }
        let start = h.state().ops.len();
        for dt in 91..130 {
            s.tick(t + sec(dt));
            assert!(h.state().proxy, "{case}: {dt}");
        }
        if matches!(case, "lost-command" | "no-route") {
            assert!(!h.state().ops[start..].iter().any(|op| op == "station-online"));
        }
        s.tick(t + sec(130));
        assert_eq!(s.snapshot()["detail"], "RTL8922AE Wi-Fi rejoin timed out");
        assert!(s.snapshot()["stationRejoining"].is_null());
        let tag = match case {
            "lost-command" => "no-join",
            "no-route" => "no-route",
            _ => "no-reply",
        };
        assert_eq!(*events.lock().unwrap(), ["rejoin", tag, "timeout"]);
        assert_stopped(&s, &h, t + sec(130), 1);
        assert_eq!(h.state().ops.iter().filter(|op| *op == "rejoin").count(), 1);
    }
}

#[test]
fn failed_rejoin_and_code10_cannot_claim_a_clean_return_or_restart_via_ble() {
    for dirty in [false, true] {
        let (s, h, t) = running(true);
        stalled_gateway(&s, &h, t);
        {
            let mut m = h.state();
            m.code10 = 10;
            m.dirty = dirty;
            m.bind_succeeds_but_stopped = true;
        }
        s.tick(t + sec(130));
        assert_eq!(s.state(), RadioState::Error);
        assert!(s.lock().detail.contains("Code 10"));
        assert!(!s.lock().rt.vendor_returned);
        s.dispatch(1, &json!({"do":"wake", "fromBle":true}), t + sec(135));
        s.tick(t + sec(250));
        assert!(s.lock().rt.hold);
        let m = h.state();
        assert!(!m.ops.iter().any(|op| op == "restore-wlan"));
        for op in ["radio", "rejoin", "vendor", "proxy"] {
            assert_eq!(m.ops.iter().filter(|v| *v == op).count(), 1, "{op}");
        }
    }
}

#[test]
fn alternate_evidence_never_fabricates_an_echo_response() {
    let (s, h, t) = running(true);
    h.state().silent = true;
    h.state().tap_online = true;
    s.tick(t + sec(20));
    assert!(s.lock().rt.confirmed);
    assert!(s.lock().rt.answered.is_empty());
    h.state().tap_online = false;
    for dt in [35, 50, 65, 80, 96] {
        s.tick(t + sec(dt));
    }
    assert_eq!(s.lock().rt.failures, 0);
    assert!(!s.lock().rt.confirmed);
    assert!(!h.state().ops.iter().any(|op| op == "rejoin" || op == "dns"));
}

#[test]
fn a_missing_route_is_not_a_silent_ap() {
    let (s, h, t) = running(true);
    s.tick(t + sec(20));
    h.state().no_gateway = true;
    s.tick(t + sec(91));
    h.state().no_gateway = false;
    h.state().silent = true;
    for dt in [106, 121, 136] {
        s.tick(t + sec(dt));
    }
    assert_stopped(&s, &h, t + sec(136), 1);
    assert!(!h.state().ops.iter().any(|o| o == "rejoin"));
}

#[test]
fn awake_with_repair_pending_returns_without_reacquiring_the_radio() {
    let (s, h, t) = running(true);
    stalled_gateway(&s, &h, t);
    for dt in [81, 88, 200] {
        s.woke(t + sec(dt));
        s.tick(t + sec(dt));
    }
    assert_eq!(s.state(), RadioState::Off);
    assert_eq!(s.snapshot()["effectiveMode"], "off");
    let m = h.state();
    assert!(!m.proxy && !m.radio && !m.awdl);
    for op in ["radio", "rejoin", "release", "vendor"] {
        assert_eq!(m.ops.iter().filter(|v| *v == op).count(), 1, "{op}");
    }
}

#[test]
fn awdl_exit_on_working_station_restarts_only_the_child_once() {
    let (s, h, t) = menu(44);
    let lines = Arc::new(Mutex::new(Vec::new()));
    let sink = lines.clone();
    let s = s.with_log_callback(Arc::new(move |text| {
        if let Some(tag) = text.strip_prefix("rtw8922-sta: ") {
            sink.lock().unwrap().push(tag.to_owned());
        }
    }));
    select(&s, &h, t, 44);
    s.tick(t + sec(21));
    h.state().awdl = false;
    s.tick(t + sec(22));
    assert!(!s.lock().awdl_attached);
    assert!(h.state().awdl);
    h.line("client connected (shm=1)");
    s.tick(t + sec(24));
    s.tick(t + sec(80));
    assert!(s.lock().awdl_attached);
    assert!(s.lock().rt.fixed.awdl == Repair::Used);
    assert_eq!(s.snapshot()["wifi"], "connected");
    assert!(h.state().proxy);
    h.state().awdl = false;
    s.tick(t + sec(81));
    assert_stopped(&s, &h, t + sec(81), 1);
    assert_eq!(h.state().ops.iter().filter(|v| *v == "awdld").count(), 2);
    assert_eq!(lines.lock().unwrap().as_slice(), [
        "start", "awdl-restart", "awdl-recovered", "awdl-exit", "handback"
    ]);
}

#[test]
fn awdl_restart_requires_a_fresh_attachment_before_deadline() {
    for late_event in [false, true] {
        let (s, h, t) = menu(44);
        select(&s, &h, t, 44);
        s.tick(t + sec(21));
        h.state().awdl = false;
        s.tick(t + sec(22));
        s.tick(t + sec(36));
        assert!(h.state().proxy);
        if late_event { h.line("client connected"); }
        s.tick(t + sec(37));
        assert_eq!(s.snapshot()["detail"], "RTL8922AE AWDL reconnect timed out");
        assert_stopped(&s, &h, t + sec(37), 1);
    }
}

#[test]
fn awdl_exit_does_not_retry_during_wake_or_gateway_trouble() {
    for case in ["wake", "unconfirmed", "silent", "radio-exit", "stop"] {
        let (s, h, t) = menu(44);
        select(&s, &h, t, 44);
        if case != "unconfirmed" { s.tick(t + sec(21)); }
        let end = t + sec(39);
        match case {
            "wake" => s.woke(end),
            "silent" => { h.state().silent = true; s.tick(t + sec(36)); }
            "radio-exit" => h.state().radio = false,
            "stop" => { s.dispatch(1, &json!({"do":"mode","mode":"off"}), end); }
            _ => {}
        }
        h.state().awdl = false;
        s.tick(end);
        assert!(!h.state().proxy, "{case}");
        assert_eq!(h.state().ops.iter().filter(|v| *v == "awdld").count(), 1, "{case}");
    }
}

#[test]
fn four_hours_of_virtual_probes_do_not_retake_the_card() {
    for ch in [44, 149] {
        let (s, h, t) = menu(ch);
        if ch == 149 { s.lock().config.pin_channel = ch; }
        select(&s, &h, t, ch);
        for i in 0..960 {
            let now = t + sec(21 + i * 15);
            // Three missed probes at a time, with a success in between.
            h.state().silent = i % 97 >= 94;
            if i % 30 == 0 {
                s.dispatch(1, &json!({"do":"touch"}), now);
                s.dispatch(1, &json!({"do":"transfer-done"}), now);
            }
            s.tick(now);
            assert_eq!(s.state(), RadioState::On);
            assert_eq!(s.snapshot()["channel"], ch);
        }
        let m = h.state();
        assert_eq!(m.ops.iter().filter(|op| *op == "ping").count(), 960);
        assert!(!m.ops.iter().any(|op| op == "rejoin" || op == "vendor"));
        assert!(m.radio && m.proxy && m.awdl);
    }
}

#[test]
fn stalled_association_returns_instead_of_scanning() {
    let (s, h, t) = running(false);
    s.tick(t + sec(20));
    assert!(h.state().proxy);
    s.tick(t + sec(21));
    assert_stopped(&s, &h, t + sec(21), 1);
    assert!(!h.state().ops.iter().any(|o| o.starts_with("scan")));
}

#[test]
fn transient_gateway_loss_does_not_accumulate_across_success() {
    let (s, h, t) = running(true);
    for cycle in [20, 80] {
        h.state().silent = false;
        s.tick(t + sec(cycle));
        assert_eq!(s.lock().rt.failures, 0);
        h.state().silent = true;
        for delay in [15, 30, 45] {
            s.tick(t + sec(cycle + delay));
        }
        assert_eq!(s.lock().rt.failures, 3);
    }
    assert!(h.state().proxy);
    assert_eq!(s.state(), RadioState::On);
}

#[test]
fn stale_tap_is_released_even_when_preflight_fails() {
    let (s, h, t) = experiment(44);
    s.lock().config.station_tap_id = Some(Uuid::from_u128(10));
    h.state().current = None;
    request_concurrent(&s, t);
    s.tick(t);
    s.tick(t + sec(1));
    assert!(s.lock().config.station_tap_id.is_none());
    let m = h.state();
    assert_eq!(m.ops.iter().filter(|o| *o == "release").count(), 1);
    assert!(!m.ops.iter().any(|o| o == "proxy" || o == "radio"));
}

#[test]
fn shutdown_rechecks_proxy_even_after_native_rejection() {
    let (s, h, t) = experiment(44);
    h.state().no_tap = true;
    request_concurrent(&s, t);
    s.tick(t);
    assert_stopped(&s, &h, t, 0);
    h.state().proxy = true;
    s.shutdown();
    h.ordered(&["vendor", "restore-ipv4"]);
    assert!(!h.state().proxy);
}

#[test]
fn stale_proxy_still_needs_a_hand_back() {
    let (s, h, t) = experiment(149);
    h.state().proxy = true;
    request_concurrent(&s, t);
    s.tick(t);
    s.tick(t + sec(1));
    s.tick(t + sec(120));
    h.ordered(&["vendor", "restore-ipv4"]);
    let m = h.state();
    assert!(!m.proxy && !m.ops.iter().any(|o| o == "proxy" || o == "radio"));
}
