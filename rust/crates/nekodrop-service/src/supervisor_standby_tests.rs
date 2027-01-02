// SPDX-License-Identifier: GPL-2.0-only
use super::*;

fn standby_failure(profile: AdapterProfile, during_sleep: bool) -> (Supervisor, Arc<MockHardwareBackend>, Instant) {
    let id = format!(r"{}\MOCK", profile.hardware_id());
    let mut cfg = ServiceConfig::default();
    cfg.record_mode_choice(&id, NetMode::Concurrent);
    let h = Arc::new(MockHardwareBackend::with_profile(profile));
    h.state().instance_id = Some(id);
    let s = Supervisor::with_backend(cfg, &RadioPluginHost::default(), h.clone());
    let t = Instant::now();
    boot(&s, &h, t);
    if during_sleep {
        s.standby_changed(true, t);
    }
    exhaust_radio(&s, &h, t);
    assert!(s.lock().rt.vendor_returned);
    assert!(!h.state().proxy);
    (s, h, t + sec(700))
}

fn exhaust_radio(s: &Supervisor, h: &MockHardwareBackend, mut t: Instant) -> Instant {
    for delay in [5, 10, 20, 30, 30] {
        h.state().radio_exited = true;
        t += sec(1);
        s.tick(t);
        t += sec(delay);
        s.tick(t);
        h.line("ready on channel 6");
        s.tick(t);
    }
    h.state().dirty = true;
    h.state().radio_exited = true;
    s.tick(t + sec(1));
    assert_eq!(s.snapshot()["detail"], "the radio keeps failing");
    t + sec(1)
}

#[test]
fn standby_late_detection_requires_an_exit_inside_the_matched_interval() {
    for source in [PowerSource::KernelPower, PowerSource::Scm] {
        for (exit, expected) in [(Some(2), false), (Some(20), true), (Some(31), false), (None, false)] {
            let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
            boot(&s, &h, t);
            s.lock().rt.standby.enter(t + sec(5), source);
            h.state().radio_exited = true;
            h.state().exited_at = exit.map(|n| t + sec(n));
            let wake = t + sec(30);
            if source == PowerSource::Scm {
                s.scm_resumed(wake);
            } else {
                s.standby_changed(false, wake);
            }
            s.woke(wake);
            let before = h.state().generation;
            s.tick(wake + sec(2));
            assert_eq!(h.state().generation == before, expected, "exit={exit:?}");
            if !expected {
                assert!(s.lock().rt.standby.resumed.is_none());
                continue;
            }
            assert_eq!(s.lock().rt.standby.first_exit.unwrap().exited, t + sec(20));
            s.tick(wake + sec(7));
            h.line("ready on channel 6");
            s.tick(wake + sec(7));
            for delay in [10, 20, 30, 30] {
                let at = s.lock().started_at + sec(1);
                h.state().radio_exited = true;
                s.tick(at);
                s.tick(at + sec(delay));
                h.line("ready on channel 6");
                s.tick(at + sec(delay));
            }
            let end = s.lock().started_at + sec(1);
            h.state().radio_exited = true;
            s.tick(end);
            assert!(s.lock().rt.vendor_returned);
            s.tick(end + sec(45));
            assert!(h.state().proxy);
        }
    }
}

#[test]
fn standby_retryable_reports_need_a_real_initial_exit_and_respect_dma_holds() {
    for case in ["exited", "report-only", "exit-then-report", "dma", "unknown"] {
        let (s, h, mut t) = setup(ServiceConfig::default(), ChipKind::Iwx);
        boot(&s, &h, t);
        s.standby_changed(true, t);
        for delay in [5, 10, 20, 30, 30, 0] {
            t += sec(1);
            if case != "report-only" {
                h.state().radio_exited = true;
                h.state().exited_at = Some(t);
            }
            if delay == 0 && case == "dma" {
                h.line("bring-up failed: DMA memory is fragmented. Restart Windows and try again.");
            } else if delay == 0 && case == "unknown" {
                h.line(r#"{"event":"fault","kind":"unknown","detail":"unexpected"}"#);
            } else if case != "exit-then-report" || delay != 5 {
                h.line("bring-up failed: radio initialization failed");
            }
            s.tick(t);
            if delay > 0 {
                t += sec(delay);
                s.tick(t);
                h.line("ready on channel 6");
                s.tick(t);
            }
        }
        assert!(s.lock().rt.vendor_returned);
        s.standby_changed(false, t);
        s.tick(t + sec(45));
        assert_eq!(h.state().proxy, matches!(case, "exited" | "exit-then-report"), "{case}");
    }
}

#[test]
fn standby_worker_gap_does_not_restart_the_radio_in_sleep() {
    let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
    boot(&s, &h, t);
    let before = h.state().generation;
    s.standby_changed(true, t + sec(1));
    s.worker_gap(t + sec(10));
    s.tick(t + sec(45));
    assert_eq!(h.state().generation, before);
    let wake = exhaust_radio(&s, &h, t + sec(45)) + sec(10);
    s.standby_changed(false, wake);
    s.tick(wake + sec(44));
    assert!(!h.state().proxy);
    s.tick(wake + sec(45));
    assert!(h.state().proxy);
}

#[test]
fn standby_on_demand_fallback_never_restores_or_binds_a_native_card() {
    for remembered in [false, true] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        s.standby_changed(false, t);
        if remembered {
            s.lock().config.unsupported_networks.insert("Campus".into(),
                crate::config::UnsupportedNetwork { reason: "enterprise".into(), seen_utc: utc(now_ms()) });
        }
        h.state().current = Some(WlanNetwork {
            ssid: "Campus".into(), channel: 36, security: "WPA2-Enterprise".into(),
            ..Default::default()
        });
        h.state().ops.clear();
        for n in [45, 46, 55, 75] { s.tick(t + sec(n)); }
        let snap = s.snapshot();
        assert_eq!(snap["effectiveMode"], "ondemand");
        assert_eq!(snap["concurrentFallback"], "enterprise");
        assert_eq!(snap["radio"], "off");
        assert!(s.lock().rt.vendor_returned);
        let m = h.state();
        assert!(!m.proxy);
        assert!(!m.ops.iter().any(|op| matches!(op.as_str(),
            "proxy" | "vendor" | "radio" | "restart" | "restore-ipv4" | "restore-wlan" | "sync-wake"
        )), "{:?}", m.ops);
    }
}

#[test]
fn standby_native_driver_starting_without_a_problem_can_be_rechecked() {
    for pending in [true, false] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        s.standby_changed(false, t);
        h.state().ops.clear();
        h.state().native_starting = !pending;
        h.state().proxy_bind_pending = pending;
        s.tick(t + sec(45));
        assert!(!h.state().ops.iter().any(|op| op == "proxy" || op == "backup"));
        h.state().native_starting = false;
        h.state().proxy_bind_pending = false;
        s.tick(t + sec(55));
        assert!(h.state().proxy);
    }
}

#[test]
fn standby_expired_entry_releases_only_the_ordinary_wake() {
    for has_exit in [true, false] {
        let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
        boot(&s, &h, t);
        let before = h.state().generation;
        s.standby_changed(true, t);
        s.worker_gap(t + sec(10));
        let late = t + sec(48 * 3600 + 1);
        if has_exit { s.standby_changed(false, late); }
        s.tick(late);
        assert!(h.state().generation > before, "exit={has_exit}");
        assert!(s.lock().rt.standby.resumed.is_none());
    }
}

#[test]
fn standby_gap_restarts_a_healthy_radio_once_after_exit() {
    for paired in [true, false] {
        let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
        boot(&s, &h, t);
        let before = h.state().generation;
        if paired {
            s.standby_changed(true, t + sec(1));
        }
        s.worker_gap(t + sec(10));
        s.tick(t + sec(45));
        if paired {
            assert_eq!(h.state().generation, before);
            s.standby_changed(false, t + sec(48));
            s.tick(t + sec(49));
        }
        let after = h.state().generation;
        assert!(after > before);
        s.standby_changed(false, t + sec(50));
        s.tick(t + sec(51));
        assert_eq!(h.state().generation, after);
    }
}

#[test]
fn standby_sources_pair_independently_without_extending_the_deadline() {
    for first in [PowerSource::Scm, PowerSource::KernelPower] {
        let other = if first == PowerSource::Scm { PowerSource::KernelPower } else { PowerSource::Scm };
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, false);
        s.lock().rt.standby.enter(t - sec(700), first);
        s.lock().rt.standby.enter(t - sec(699), other);
        if first == PowerSource::Scm {
            s.scm_resumed(t);
            s.standby_changed(false, t + sec(20));
        } else {
            s.standby_changed(false, t);
            s.scm_resumed(t + sec(20));
        }
        s.tick(t + sec(44));
        assert!(!h.state().proxy);
        s.tick(t + sec(45));
        assert!(h.state().proxy);
    }
}

#[test]
fn standby_delayed_old_pair_cannot_release_a_newer_suspend() {
    let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
    boot(&s, &h, t);
    let before = h.state().generation;
    s.lock().rt.standby.enter(t + sec(30), PowerSource::Scm);
    s.worker_gap(t + sec(40));
    s.standby_changed(true, t + sec(1));
    s.standby_changed(false, t + sec(20));
    s.tick(t + sec(80));
    assert_eq!(h.state().generation, before);
    assert!(s.lock().rt.standby.sleeping());
    s.scm_resumed(t + sec(90));
    s.woke(t + sec(90));
    s.tick(t + sec(91));
    assert!(h.state().generation > before);
}

#[test]
fn standby_old_scm_resume_cannot_restart_a_newer_sleep() {
    let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
    boot(&s, &h, t);
    let before = h.state().generation;
    s.lock().rt.standby.enter(t + sec(1), PowerSource::Scm);
    s.standby_changed(true, t + sec(30));
    s.worker_gap(t + sec(40));
    s.scm_resumed(t + sec(20));
    s.woke(t + sec(20));
    s.tick(t + sec(50));
    assert_eq!(h.state().generation, before);
    s.standby_changed(false, t + sec(60));
    s.tick(t + sec(61));
    assert_eq!(h.state().generation, before + 1);
}

#[test]
fn standby_replaced_entry_preserves_a_deferred_ordinary_wake() {
    let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
    boot(&s, &h, t);
    let before = h.state().generation;
    s.standby_changed(true, t + sec(1));
    s.worker_gap(t + sec(10));
    s.standby_changed(true, t + sec(30));
    s.tick(t + sec(40));
    assert_eq!(h.state().generation, before);
    s.standby_changed(false, t + sec(60));
    s.tick(t + sec(61));
    assert_eq!(h.state().generation, before + 1);
}

#[test]
fn standby_detection_after_entry_does_not_move_an_earlier_exit_into_sleep() {
    let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
    boot(&s, &h, t);
    h.state().radio_exited = true;
    h.state().exited_at = Some(t + sec(2));
    s.standby_changed(true, t + sec(5));
    let end = exhaust_radio(&s, &h, t + sec(10));
    s.standby_changed(false, end + sec(1));
    s.tick(end + sec(46));
    assert!(!h.state().proxy);
}

#[test]
fn standby_lost_subscription_preserves_only_the_ordinary_wake() {
    let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
    boot(&s, &h, t);
    let before = h.state().generation;
    s.standby_changed(true, t + sec(1));
    s.worker_gap(t + sec(10));
    s.cancel_standby();
    s.tick(t + sec(45));
    assert!(h.state().generation > before);
    assert!(!s.lock().rt.standby.sleeping());
    assert!(s.lock().rt.standby_cooldowns.is_empty());
}

#[test]
fn standby_slow_preparation_never_blocks_the_worker_or_binds_late() {
    use std::sync::mpsc;
    for stage in ["find", "firmware", "deadline", "sleep"] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        let s = Arc::new(s);
        s.standby_changed(false, t);
        let (started, running) = mpsc::channel();
        let (release, wait) = mpsc::channel();
        let block = Box::new(move || {
            started.send(()).unwrap();
            let _ = wait.recv_timeout(sec(5));
        });
        h.state().async_jobs = true;
        h.state().ops.clear();
        if stage == "find" {
            h.state().on_find = Some(block);
        } else {
            h.state().on_firmware = Some(block);
        }
        let (done, ticked) = mpsc::channel();
        let worker = s.clone();
        let thread = std::thread::spawn(move || {
            worker.tick(t + sec(45));
            let _ = done.send(());
        });
        running.recv_timeout(sec(3)).unwrap();
        let free = ticked.recv_timeout(sec(1)).is_ok();
        if free {
            assert!(s.worker.try_lock().is_ok());
            s.tick(t + sec(46));
            match stage {
                "deadline" => s.tick(t + sec(91)),
                "sleep" => s.standby_changed(true, t + sec(47)),
                _ => { s.dispatch(1, &json!({"do":"client-quit"}), t + sec(47)); }
            }
        }
        let _ = release.send(());
        thread.join().unwrap();
        assert!(free, "the {stage} probe held the serialized worker");
        let check = t + sec(if stage == "deadline" { 92 } else { 48 });
        for _ in 0..200 {
            s.tick(check);
            if s.lock().rt.standby_probe.is_none() { break; }
            std::thread::sleep(Duration::from_millis(1));
        }
        assert!(s.lock().rt.standby_probe.is_none());
        let m = h.state();
        assert!(!m.proxy && !m.ops.iter().any(|op| matches!(op.as_str(),
            "backup" | "proxy" | "restore-wlan" | "restore-ipv4" | "sync-wake"
        )), "{stage}: {:?}", m.ops);
        assert_eq!(m.ops.iter().filter(|op| *op == "find").count(), 1, "{stage}: {:?}", m.ops);
    }
}

#[test]
fn standby_async_probe_binds_once_and_discards_a_late_final_recheck() {
    use std::sync::mpsc;
    for slow in [false, true] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        s.standby_changed(false, t);
        let (send, wait) = mpsc::channel();
        let hw = h.clone();
        h.state().async_jobs = true;
        h.state().ops.clear();
        if slow {
            h.state().on_backup = Some(Box::new(move || {
                hw.state().on_find = Some(Box::new(move || { let _ = wait.recv_timeout(sec(3)); }));
            }));
        }
        let start = Instant::now();
        while !h.state().ops.iter().any(|op| op == "backup") && start.elapsed() < sec(2) {
            s.tick(t + sec(45));
            std::thread::sleep(Duration::from_millis(2));
        }
        assert!(start.elapsed() < sec(2));
        if slow {
            assert!(s.lock().rt.hold);
            assert!(s.lock().rt.standby_probe.is_some());
            let _ = send.send(());
        }
        for _ in 0..200 {
            s.tick(t + sec(46));
            if s.lock().rt.standby_probe.is_none() { break; }
            std::thread::sleep(Duration::from_millis(1));
        }
        assert!(s.lock().rt.standby_probe.is_none());
        s.tick(t + sec(75));
        let m = h.state();
        assert_eq!(m.ops.iter().filter(|op| *op == "proxy").count(), usize::from(!slow));
        assert_eq!(m.proxy, !slow);
        assert!(!m.ops.iter().any(|op| matches!(op.as_str(), "restore-wlan" | "restore-ipv4" | "sync-wake")));
    }
}

#[test]
fn standby_user_blocks_adapter_while_firmware_is_preparing() {
    let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
    let s = Arc::new(s);
    s.standby_changed(false, t);
    let id = h.profile.hardware_id();
    let client = s.clone();
    h.state().ops.clear();
    h.state().on_firmware = Some(Box::new(move || {
        client.dispatch(1, &json!({"do":"card-block","hw":id,"blocked":true}), t + sec(45));
    }));
    for n in [45, 46, 55, 75] {
        s.tick(t + sec(n));
    }
    assert!(!s.lock().config.blocked_cards.is_empty());
    let m = h.state();
    assert!(!m.proxy);
    assert!(!m.ops.iter().any(|op| matches!(op.as_str(),
        "current" | "backup" | "proxy" | "vendor" | "restore-ipv4" | "restore-wlan" | "sync-wake"
    )), "{:?}", m.ops);
}

#[test]
fn standby_transient_handback_or_dma_delay_only_defers_the_probe() {
    for dma in [true, false] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        s.standby_changed(false, t);
        if dma {
            s.lock().rt.dma_until = Some(t + sec(60));
        } else {
            s.lock().rt.vendor_returned = false;
        }
        h.state().ops.clear();
        s.tick(t + sec(45));
        s.tick(t + sec(55));
        assert!(h.state().ops.iter().all(|op| op != "find"));
        s.lock().rt.vendor_returned = true;
        s.tick(t + sec(74));
        assert!(!h.state().proxy);
        s.tick(t + sec(75));
        assert!(h.state().proxy);
    }
}

#[test]
fn standby_explicit_stop_while_return_pending_cancels_only_the_relaunch() {
    for before_resume in [true, false] {
        let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
        boot(&s, &h, t);
        s.standby_changed(true, t);
        h.state().proxy_bind_pending = true;
        let wake = exhaust_radio(&s, &h, t) + sec(2);
        assert!(s.lock().rt.stopping);
        if before_resume {
            s.dispatch(1, &json!({"do":"stop"}), wake - sec(1));
        }
        s.standby_changed(false, wake);
        h.state().ops.clear();
        s.tick(wake + sec(45));
        if !before_resume {
            s.dispatch(1, &json!({"do":"stop"}), wake + sec(46));
        }
        h.state().proxy_bind_pending = false;
        s.tick(wake + sec(48));
        assert!(s.lock().rt.vendor_returned);
        for delay in [55, 75, 91] { s.tick(wake + sec(delay)); }
        let m = h.state();
        assert!(m.ops.iter().any(|op| op == "vendor"));
        assert!(!m.proxy && !m.ops.iter().any(|op| op == "proxy" || op == "radio"),
            "before_resume={before_resume}: {:?}", m.ops);
    }
}

#[test]
fn standby_waits_for_pending_vendor_bind_then_launches_once() {
    let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
    boot(&s, &h, t);
    s.standby_changed(true, t);
    h.state().proxy_bind_pending = true;
    let wake = exhaust_radio(&s, &h, t) + sec(1);
    assert!(s.lock().rt.stopping);
    s.standby_changed(false, wake);
    h.state().ops.clear();
    s.tick(wake + sec(45));
    assert!(s.lock().rt.stopping);
    h.state().proxy_bind_pending = false;
    s.tick(wake + sec(48));
    assert!(s.lock().rt.vendor_returned);
    assert!(!h.state().proxy);
    s.tick(wake + sec(55));
    h.ordered(&["vendor", "proxy", "radio"]);
    assert_eq!(h.state().ops.iter().filter(|op| *op == "proxy").count(), 1);
}

#[test]
fn standby_failed_spawn_during_backoff_keeps_the_original_exit() {
    for awdl in [false, true] {
        let (s, h, mut t) = setup(ServiceConfig::default(), ChipKind::Iwx);
        boot(&s, &h, t);
        s.standby_changed(true, t);
        h.state().radio_exited = true;
        t += sec(1);
        s.tick(t);
        h.state().fail_awdl = awdl;
        h.state().fail_radio = !awdl;
        t += sec(5);
        s.tick(t);
        if awdl {
            h.line("ready on channel 6");
            s.tick(t);
        }
        assert!(s.lock().rt.retry_at.is_some());
        for delay in [10, 20, 30, 30] {
            t += sec(delay);
            s.tick(t);
            h.line("ready on channel 6");
            s.tick(t);
            h.state().radio_exited = true;
            t += sec(1);
            s.tick(t);
        }
        assert!(s.lock().rt.vendor_returned);
        s.standby_changed(false, t);
        s.tick(t + sec(45));
        assert!(h.state().proxy, "awdl={awdl}");
    }
}

#[test]
fn standby_late_cancellation_never_restores_an_unclaimed_adapter() {
    for case in ["blocked", "failed", "sleep", "quit", "pending", "profile"] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        let s = Arc::new(s);
        s.standby_changed(false, t);
        let client = s.clone();
        let hw = h.clone();
        h.state().ops.clear();
        h.state().on_backup = Some(Box::new(move || match case {
            "blocked" => client.lock().config.blocked_cards.push(hw.profile.hardware_id()),
            "failed" => hw.state().fail_backup = true,
            "sleep" => client.suspend(),
            "quit" => { client.dispatch(1, &json!({"do":"client-quit"}), t + sec(45)); }
            "pending" => hw.state().proxy_bind_pending = true,
            "profile" => {
                let id = client.lock().active_instance_id.clone();
                let mut changed = hw.profile.clone();
                changed.radio_family = Some("different".into());
                hw.state().manual_profiles.insert(id, changed);
            }
            _ => unreachable!(),
        }));
        s.tick(t + sec(45));
        s.tick(t + sec(46));
        assert!(s.lock().rt.vendor_returned && !h.state().proxy, "{case}");
        if case == "quit" {
            assert!(s.lock().config.paused_after_quit);
        } else {
            assert!(s.lock().rt.hold, "{case}");
        }
        let m = h.state();
        assert!(m.ops.iter().any(|op| op == "backup"));
        assert!(!m.ops.iter().any(|op| matches!(op.as_str(),
            "proxy" | "vendor" | "restore-ipv4" | "restore-wlan" | "sync-wake"
        )), "{case}: {:?}", m.ops);
    }
}

#[test]
fn standby_retries_exhausted_concurrent_radio_once_across_backends() {
    let profiles: Vec<_> = builtin_profiles().into_iter()
        .filter(|p| p.capabilities.supports_concurrent_wifi).collect();
    assert!(!profiles.is_empty());
    eprintln!("Testing {} concurrent adapter profiles", profiles.len());
    for profile in profiles {
        let chip = profile.chip;
        let (s, h, t) = standby_failure(profile, true);
        let before = h.state().generation;
        s.tick(t);
        s.standby_changed(false, t);
        s.standby_changed(false, t + sec(2));
        s.tick(t + sec(44));
        assert_eq!(h.state().generation, before);
        s.tick(t + sec(45));
        assert!(h.state().generation > before, "{chip:?}");
        assert!(h.state().proxy);
        h.line("ready on channel 6");
        s.tick(t + sec(46));
        assert_eq!(s.snapshot()["radio"], "on");
        assert_eq!(s.snapshot()["effectiveMode"], "concurrent");

        // A failed recovery must not buy another five automatic attempts.
        h.state().radio_exited = true;
        s.tick(t + sec(47));
        s.standby_changed(false, t + sec(48));
        s.tick(t + sec(1000));
        assert!(!h.state().proxy);
        assert!(s.lock().rt.retry_at.is_none());
        assert!(s.lock().rt.hold);
    }
}

#[test]
fn standby_does_not_restart_healthy_or_previously_failed_radios() {
    let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
    boot(&s, &h, t);
    let before = h.state().generation;
    s.standby_changed(true, t);
    s.standby_changed(false, t + sec(20));
    s.tick(t + sec(70));
    assert_eq!(h.state().generation, before);
    let (s, h, t) = standby_failure(h.profile.clone(), false);
    s.standby_changed(true, t);
    s.standby_changed(false, t + sec(20));
    s.tick(t + sec(70));
    assert!(!h.state().proxy);
}

#[test]
fn standby_user_quit_during_native_probe_cancels_the_retry() {
    let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
    let s = Arc::new(s);
    s.standby_changed(false, t);
    s.woke(t);
    let before = h.state().generation;
    let client = s.clone();
    h.state().on_find = Some(Box::new(move || {
        client.dispatch(1, &json!({"do":"client-quit"}), t + sec(45));
    }));
    s.tick(t + sec(45));
    assert!(s.lock().config.paused_after_quit);
    assert_eq!(h.state().generation, before);
    assert!(!h.state().proxy);
}

#[test]
fn standby_rechecks_intent_native_driver_and_safety_gates() {
    for case in ["off", "quit", "ondemand", "user-off", "missing", "replacement", "driver",
                 "code10", "locked", "cleanup", "bus", "cooldown", "sleep-again"] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        s.standby_changed(false, t);
        match case {
            "off" | "ondemand" => { s.dispatch(1, &json!({"do":"mode","mode":case}), t); }
            "quit" => { s.dispatch(1, &json!({"do":"client-quit"}), t); }
            "user-off" => s.lock().rt.user_off = true,
            "missing" => h.state().no_card = true,
            "replacement" => h.state().instance_id = Some("other".into()),
            "driver" => h.state().native_inf = Some("other.inf".into()),
            "code10" => h.state().code10 = 1,
            "locked" => {
                let id = s.lock().active_instance_id.to_ascii_uppercase();
                s.lock().config.power_cycle_required.insert(id, "vendor.inf".into());
            }
            "cleanup" => h.state().radio = true,
            "bus" => s.lock().config.card_off_bus = true,
            "cooldown" => {
                let id = s.lock().active_instance_id.to_ascii_uppercase();
                s.lock().rt.standby_cooldowns.insert(id, t + sec(890));
            }
            "sleep-again" => s.standby_changed(true, t + sec(10)),
            _ => unreachable!(),
        }
        let before = h.state().generation;
        s.tick(t + sec(46));
        s.tick(t + sec(1100));
        assert_eq!(h.state().generation, before, "{case}");
        assert!(!h.state().proxy, "{case}");
    }
}

#[test]
fn standby_cooldown_is_per_instance_and_drops_expired_entries() {
    let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
    s.standby_changed(false, t);
    s.lock().rt.standby_cooldowns.insert("OTHER".into(), t + sec(890));
    s.lock().rt.standby_cooldowns.insert("EXPIRED".into(), t - sec(1));
    s.tick(t + sec(45));
    assert!(h.state().proxy);
    let state = s.lock();
    let cooldowns = &state.rt.standby_cooldowns;
    assert_eq!(cooldowns.len(), 2);
    assert_eq!(cooldowns["OTHER"], t + sec(890));
    assert_eq!(cooldowns[&state.active_instance_id.to_ascii_uppercase()], t + sec(945));
}

#[test]
fn standby_late_pair_uses_event_times_not_delivery_order() {
    for (enter, exit, expected) in [(700, 0, true), (500, 0, false), (700, 600, false), (701, 0, false)] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, false);
        // The helper starts at t-700. Both records arrive after hand-back.
        s.standby_changed(true, t - sec(enter));
        s.standby_changed(false, t - sec(exit));
        s.tick(t + sec(45));
        assert_eq!(h.state().proxy, expected, "enter={enter}, exit={exit}");
    }
}

#[test]
fn standby_lost_exit_and_new_entry_never_reuse_an_old_failure() {
    for case in ["new-cycle", "subscription-loss", "expired", "unpaired-scm"] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        match case {
            "new-cycle" => s.standby_changed(true, t + sec(3600)),
            "subscription-loss" => s.cancel_standby(),
            "expired" => {
                s.standby_changed(false, t + sec(48 * 3600));
                s.tick(t + sec(48 * 3600 + 45));
                assert!(!h.state().proxy);
                continue;
            }
            "unpaired-scm" => {
                s.scm_resumed(t);
                s.woke(t);
                s.tick(t + sec(45));
                assert!(!h.state().proxy);
                continue;
            }
            _ => unreachable!(),
        }
        s.standby_changed(false, t + sec(3700));
        s.tick(t + sec(3745));
        assert!(!h.state().proxy, "{case}");
    }
}

#[test]
fn standby_scm_resume_requires_its_own_matching_suspend() {
    let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, false);
    s.lock().rt.standby.enter(t - sec(700), PowerSource::Scm);
    s.standby_changed(false, t - sec(1));
    s.scm_resumed(t);
    s.woke(t);
    s.tick(t + sec(44));
    assert!(!h.state().proxy);
    s.tick(t + sec(45));
    assert!(h.state().proxy);
}

#[test]
fn standby_revalidates_the_original_card_after_firmware_preparation() {
    for case in ["blocked", "replacement", "code10", "driver", "off", "profile"] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        let s = Arc::new(s);
        s.standby_changed(false, t);
        let client = s.clone();
        let hw = h.clone();
        h.state().ops.clear();
        h.state().on_firmware = Some(Box::new(move || match case {
            "blocked" => client.lock().config.blocked_cards.push(hw.profile.hardware_id()),
            "off" => client.lock().rt.user_off = true,
            "replacement" => hw.state().instance_id = Some("other".into()),
            "profile" => {
                let id = client.lock().active_instance_id.clone();
                let mut changed = hw.profile.clone();
                changed.radio_family = Some("different".into());
                hw.state().manual_profiles.insert(id, changed);
            }
            "code10" => hw.state().code10 = 1,
            "driver" => hw.state().native_inf = Some("other.inf".into()),
            _ => unreachable!(),
        }));
        let before = h.state().generation;
        s.tick(t + sec(45));
        assert!(h.state().on_firmware.is_none(), "{case}");
        assert!(!h.state().proxy, "{case}");
        assert_eq!(h.state().generation, before, "{case}");
        assert!(s.lock().rt.hold, "{case}");
        s.tick(t + sec(46));
        s.tick(t + sec(75));
        assert!(s.lock().rt.vendor_returned);
        assert!(s.lock().rt.card.is_none());
        let m = h.state();
        assert!(!m.ops.iter().any(|op| matches!(op.as_str(),
            "current" | "backup" | "proxy" | "restore-ipv4" | "restore-wlan" | "sync-wake"
        )), "{case}: {:?}", m.ops);
    }
}

#[test]
fn standby_permanent_gates_do_not_get_a_later_probe() {
    for case in ["replacement", "code10", "manual-disconnect"] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        s.standby_changed(false, t);
        let id = h.state().instance_id.clone();
        if case == "replacement" {
            h.state().instance_id = Some("replacement".into());
        } else if case == "code10" {
            h.state().code10 = 1;
        } else {
            h.state().no_card = true;
        }
        s.tick(t + sec(45));
        if case == "manual-disconnect" {
            s.lock().disconnect();
        }
        h.state().no_card = false;
        h.state().instance_id = id;
        h.state().code10 = 0;
        s.tick(t + sec(55));
        s.tick(t + sec(75));
        assert!(!h.state().proxy, "{case}");
    }
}

#[test]
fn standby_waits_for_native_enumeration_without_more_takeovers() {
    for ready in [46, 56, 76] {
        let (s, h, t) = standby_failure(MockHardwareBackend::new(ChipKind::Iwx).profile, true);
        s.standby_changed(false, t);
        h.state().ops.clear();
        for n in 44..=90 {
            h.state().no_card = n < ready;
            s.tick(t + sec(n));
            if h.state().proxy {
                assert_eq!(n, if ready == 46 { 55 } else { 75 });
                break;
            }
        }
        let m = h.state();
        assert_eq!(m.ops.iter().filter(|op| *op == "radio").count(), usize::from(ready < 76));
        if ready == 76 {
            assert_eq!(m.ops.iter().filter(|op| *op == "find").count(), 3);
        }
    }
}

#[test]
fn standby_successful_retry_still_restarts_on_normal_wake() {
    let (s, h, t) = setup(ServiceConfig::default(), ChipKind::Iwx);
    boot(&s, &h, t);
    s.standby_changed(true, t);
    h.state().radio_exited = true;
    s.tick(t + sec(1));
    s.tick(t + sec(6));
    h.line("ready on channel 6");
    s.tick(t + sec(6));
    assert_eq!(s.lock().rt.retries, 1);
    assert!(s.lock().rt.retry_at.is_none());
    assert_eq!(s.snapshot()["radio"], "on");
    let before = h.state().generation;
    s.standby_changed(false, t + sec(15));
    s.woke(t + sec(15));
    s.tick(t + sec(16));
    assert!(h.state().generation > before);
    assert_eq!(s.lock().rt.retries, 0);
    assert!(s.lock().rt.standby.first_exit.is_none());
}

#[test]
fn standby_only_follows_a_backoff_that_began_before_wake() {
    for (wake_during_backoff, after, expected) in [(true, 1, true), (true, 121, false), (false, 1, false)] {
        let (s, h, mut t) = setup(ServiceConfig::default(), ChipKind::Iwx);
        boot(&s, &h, t);
        s.standby_changed(true, t);
        if !wake_during_backoff {
            s.standby_changed(false, t);
        }
        for delay in [5, 10, 20, 30, 30] {
            h.state().radio_exited = true;
            t += sec(1);
            s.tick(t);
            if wake_during_backoff && s.lock().rt.retries == 4 {
                s.scm_resumed(t + sec(1));
                s.woke(t + sec(1));
                s.standby_changed(false, t + sec(2));
                s.tick(t + sec(2));
                assert_eq!(s.lock().rt.retries, 4);
            }
            t += sec(delay);
            s.tick(t);
            h.line("ready on channel 6");
            s.tick(t);
        }
        h.state().radio_exited = true;
        t += sec(after);
        s.tick(t);
        assert!(s.lock().rt.vendor_returned);
        s.tick(t + sec(44));
        assert!(!h.state().proxy);
        s.tick(t + sec(45));
        assert_eq!(h.state().proxy, expected);
    }
}
