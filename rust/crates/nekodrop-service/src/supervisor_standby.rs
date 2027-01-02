// SPDX-License-Identifier: GPL-2.0-only
//! Correlate explicit standby intervals with the watchdog's bounded radio
//! retries. A single recovery attempt is allowed only after native hand-back.
use super::*;
use super::watchdog::{age, seconds, RADIO_RETRIES};
use std::sync::mpsc;

const CHECK_SECONDS: [u64; 3] = [45, 55, 75];
const CHAIN_GRACE: Duration = Duration::from_secs(120);
const MAX_SLEEP: Duration = Duration::from_secs(48 * 3600);
const CHECK_WINDOW: Duration = Duration::from_secs(90);
const COOLDOWN: Duration = Duration::from_secs(15 * 60);

/// Background work can only report a candidate. Only the serialized worker
/// can consume a matching result, change ownership or start a radio.
pub(super) struct Probe {
    epoch: u64,
    cycle: Standby,
    result: mpsc::Receiver<Result<Option<CardInfo>>>,
}

impl Probe {
    fn start(
        hw: &Arc<dyn HardwareBackend>, epoch: u64, cycle: Standby,
        prepare: impl FnOnce(&dyn HardwareBackend) -> Result<Option<CardInfo>> + Send + 'static,
    ) -> Self {
        let (send, result) = mpsc::channel();
        let device = hw.clone();
        hw.background(Box::new(move || {
            let _ = send.send(prepare(device.as_ref()));
        }));
        Self { epoch, cycle, result }
    }
}

impl Standby {
    pub(super) fn sleeping(&self) -> bool {
        self.entered.iter().any(Option::is_some)
    }

    pub(super) fn clear_failure(&mut self) {
        *self = Self { entered: self.entered, deferred_gap: self.deferred_gap, ..Self::default() };
    }

    pub(super) fn enter(&mut self, at: Instant, source: PowerSource) {
        let slot = source as usize;
        if self.resumed.is_some_and(|end| at <= end)
            || self.entered[slot].is_some_and(|start| at <= start)
        {
            return;
        }
        // The same sleep can be announced by both providers. A second
        // entry from one provider supersedes an unmatched older interval.
        if self.resumed.is_some() {
            *self = Self::default();
        } else if self.entered[slot].is_some() {
            // Retain a newer announcement from the other source, and
            // release any ordinary wake only when this sleep really ends.
            for start in &mut self.entered {
                if start.is_some_and(|old| old <= at) { *start = None; }
            }
        }
        if !self.sleeping() && self.first_exit.is_some_and(|r| r.exited < at) {
            self.clear_failure();
        }
        self.entered[slot] = Some(at);
    }

    fn exit(&mut self, at: Instant, source: PowerSource) -> Option<Instant> {
        let slot = source as usize;
        let start = self.entered[slot]?;
        if at < start {
            return None;
        }
        self.entered[slot] = None;
        // An old pair delivered after a newer suspend must not close it.
        if self.entered.iter().flatten().any(|&other| other > at) {
            return None;
        }
        if at - start > MAX_SLEEP {
            return self.expire(at);
        }
        if self.first_exit.is_some_and(|r| r.started <= start && start <= r.exited && r.exited <= at)
            && self.exhausted.is_none_or(|t| t <= at + CHAIN_GRACE)
        {
            self.resumed.get_or_insert(at);
        }
        // The first complete pair releases a deferred ordinary wake once.
        // A duplicate resume cannot postpone an already armed recovery.
        if self.resumed.is_some() || self.first_exit.is_none() {
            self.entered = [None; 2];
        }
        self.deferred_gap.take().map(|_| at)
    }

    pub(super) fn expire(&mut self, now: Instant) -> Option<Instant> {
        for start in &mut self.entered {
            if start.is_some_and(|at| age(now, at) > MAX_SLEEP) {
                *start = None;
            }
        }
        // Never apply a stale gap while another provider is still asleep.
        if self.sleeping() { None } else { self.deferred_gap.take() }
    }

    fn due(&mut self, now: Instant) -> bool {
        let Some(resume) = self.resumed else { return false };
        let Some(end) = self.exhausted else {
            if now > resume + CHAIN_GRACE {
                *self = Self::default();
            }
            return false;
        };
        let elapsed = age(now, resume.max(end));
        if end > resume + CHAIN_GRACE || elapsed > CHECK_WINDOW {
            *self = Self::default();
            return false;
        }
        elapsed >= seconds(CHECK_SECONDS[self.check])
    }
}

impl SupervisorInner {
    pub(super) fn remember_radio_exit(&mut self, exited: Instant) {
        if self.state == RadioState::On && self.rt.wanted && self.rt.retries == 0
            && !self.mode_changing && !self.rt.hold && !self.rt.user_off && !self.rt.retained
            && !self.rt.stopping && !self.rt.suspended && !self.rt.shutdown
            && self.effective_mode() == NetMode::Concurrent && self.started_at <= exited
        {
            self.rt.standby.first_exit.get_or_insert(RadioExit { started: self.started_at, exited });
        }
    }

    // The adapter never left Windows. Work::Return could restore the
    // wrong adapter via its fallback search, even on a normal downgrade.
    pub(super) fn finish_unclaimed_standby(&mut self, error: Option<String>) {
        self.state = if error.is_some() { RadioState::Error } else { RadioState::Off };
        self.rt.hold = error.is_some();
        self.detail = error.unwrap_or_default();
        self.mode_changing = false;
        self.rt.wanted = false;
        self.rt.net = None;
        self.rt.enterprise = None;
        self.rt.pending_join = None;
        self.rt.pending_scan = None;
        self.ssid.clear();
        self.channel = 0;
    }

    pub(super) fn standby_card_allowed(&self, c: &CardInfo, id: &str, inf: &str) -> bool {
        c.started && self.standby_native_adapter(c, id, inf)
    }
    fn standby_native_adapter(&self, c: &CardInfo, id: &str, inf: &str) -> bool {
        c.problem == 0 && card::vendor_driver_bound(Some(c), id, inf) && !card::bound_to_proxy(c)
            && self.active_profile.as_ref() == Some(&c.profile)
            && c.profile.capabilities.supports_concurrent_wifi
            && !card::matches_blocked_list(&c.instance_id, &self.config.blocked_cards)
            && !card::matches_blocked_list(&c.hardware_id, &self.config.blocked_cards)
    }
    fn standby_eligible(&self, now: Instant) -> bool {
        self.state == RadioState::Error && self.rt.hold && self.rt.retries >= RADIO_RETRIES
            && self.effective_mode() == NetMode::Concurrent
            && !self.rt.wanted && !self.rt.resume
            && (self.rt.stopping || !self.mode_changing)
            && !self.rt.shutdown && !self.rt.suspended && !self.rt.quit_return
            && !self.config.paused_after_quit && !self.rt.user_off
            && self.rt.pending.is_none_or(|work| work == Work::Return)
            && (self.rt.stopping || self.rt.retry_at.is_none())
            && !self.rt.unclean && !self.config.card_off_bus
            && !self.config.power_cycle_required.contains_key(&self.active_instance_id.to_ascii_uppercase())
            && self.rt.standby_cooldowns.get(&self.active_instance_id.to_ascii_uppercase())
                .is_none_or(|&until| now >= until)
    }
    fn standby_ready(&self, now: Instant) -> bool {
        !self.rt.stopping && !self.mode_changing && self.rt.pending.is_none()
            && self.rt.retry_at.is_none() && self.rt.vendor_returned
            && !self.rt.proxy_ready && !self.rt.bind_attempted && self.rt.card.is_none()
            && self.rt.dma_until.is_none_or(|until| now >= until)
    }
    fn defer_standby_check(&mut self, now: Instant) {
        let cycle = &mut self.rt.standby;
        if let (Some(resume), Some(end)) = (cycle.resumed, cycle.exhausted) {
            let elapsed = age(now, resume.max(end));
            if let Some(check) = CHECK_SECONDS.iter().position(|&delay| seconds(delay) > elapsed) {
                cycle.check = check;
                self.note("Standby recovery: device not ready yet, will check again");
                return;
            }
        }
        self.rt.standby = Standby::default();
        self.note("Standby recovery: device remained unavailable");
    }
}

impl Supervisor {
    pub fn worker_gap(&self, at: Instant) {
        self.record_wake(at, true);
    }

    /// Only explicit power transitions count. A stalled worker may look like
    /// sleep to the normal watchdog, but must not clear a terminal hold.
    pub fn standby_changed(&self, entering: bool, at: Instant) {
        if entering {
            self.lock().rt.standby.enter(at, PowerSource::KernelPower);
        } else {
            self.resume_interval(at, PowerSource::KernelPower);
        }
    }

    pub fn scm_resumed(&self, at: Instant) {
        self.resume_interval(at, PowerSource::Scm);
    }

    fn resume_interval(&self, at: Instant, source: PowerSource) {
        // The worker drains power events before polling the child. If the
        // process died while the worker slept, use its OS time, never the
        // time of detection after resume, to test interval membership.
        let exit = self.hw.radio_exited_at();
        let mut s = self.lock();
        if let (Some(start), Some(exited)) = (s.rt.standby.entered[source as usize], exit) {
            if start <= exited && exited <= at && at - start <= MAX_SLEEP {
                s.remember_radio_exit(exited);
            }
        }
        if let Some(gap) = s.rt.standby.exit(at, source) {
            s.rt.woke = s.rt.woke.max(Some(gap));
        }
    }

    pub fn cancel_standby(&self) {
        let mut s = self.lock();
        // Losing the log invalidates recovery evidence, but should not
        // swallow the normal fallback wake of an otherwise healthy radio.
        let cycle = std::mem::take(&mut s.rt.standby);
        if !s.rt.hold && s.rt.wanted && s.state == RadioState::On {
            s.rt.woke = s.rt.woke.max(cycle.deferred_gap);
        }
    }

    // Before ownership changes, even the final SetupAPI recheck has a
    // short bound. A late result cannot bind anything or launch a child.
    pub(super) fn standby_before_bind(&self, epoch: u64, c: &CardInfo, end: Instant) -> Option<CardInfo> {
        let budget = end.saturating_duration_since(Instant::now()).min(Duration::from_millis(150));
        if budget.is_zero() || self.lock().rt.epoch != epoch { return None; }
        let id = c.instance_id.clone();
        let probe = Probe::start(&self.hw, epoch, Standby::default(), move |hw| {
            Ok(hw.find(Some(&id)).filter(|card| !hw.bind_pending(card)
                && hw.radio_present() == Some(false)))
        });
        match probe.result.recv_timeout(budget) {
            Ok(Ok(card)) => card,
            Err(mpsc::RecvTimeoutError::Timeout) => {
                // Keep the single outstanding slot until the OS call returns.
                self.lock().rt.standby_probe = Some(probe);
                None
            }
            _ => None,
        }
    }

    pub(super) fn standby_retry(&self, now: Instant) -> Option<StandbyLaunch> {
        let mut s = self.lock();
        let due = s.rt.standby.due(now);
        if s.rt.standby_probe.is_none() {
            if !due { return None; }
            if !s.standby_eligible(now) {
                s.rt.standby = Standby::default();
                return None;
            }
            if !s.standby_ready(now) || self.reconnect.lock().unwrap_or_else(|e| e.into_inner())
                .as_ref().is_some_and(|task| !task.is_finished())
            {
                s.defer_standby_check(now);
                return None;
            }
            let (epoch, cycle) = (s.rt.epoch, s.rt.standby);
            let id = s.active_instance_id.clone();
            let inf = s.config.vendor_inf.clone();
            let inner = Arc::downgrade(&self.inner);
            let deadline = cycle.resumed?.max(cycle.exhausted?) + CHECK_WINDOW;
            drop(s);
            let probe = Probe::start(&self.hw, epoch, cycle, move |hw| {
                match hw.radio_present() {
                    Some(true) => return Err("radio still present".into()),
                    None => return Ok(None),
                    Some(false) => {}
                }
                let Some(c) = hw.find(Some(&id)) else { return Ok(None) };
                let valid = || inner.upgrade().is_some_and(|inner| {
                    let s = inner.lock().unwrap_or_else(|e| e.into_inner());
                    Instant::now() <= deadline && s.rt.epoch == epoch && s.rt.standby == cycle
                        && s.active_instance_id == id && s.config.vendor_inf == inf
                        && s.standby_eligible(now) && s.standby_ready(now)
                        && s.standby_native_adapter(&c, &id, &inf)
                });
                if !valid() { return Err("original native adapter could not be verified".into()); }
                if !c.started || hw.bind_pending(&c) { return Ok(None); }
                hw.ensure_firmware(&c, Some(deadline))
                    .map_err(|_| "firmware preparation failed".to_owned())?;
                if !valid() { return Err("cancelled during firmware preparation".into()); }
                hw.find(Some(&id)).filter(|d| d.hardware_id.eq_ignore_ascii_case(&c.hardware_id)
                    && !hw.bind_pending(d))
                    .map(Some).ok_or_else(|| "original native adapter changed".into())
            });
            s = self.lock();
            s.rt.standby_probe = Some(probe);
        }
        // A cancelled probe still occupies its slot until its sender exits.
        // Poll once per tick, without joining a SetupAPI call on the worker.
        let probe = s.rt.standby_probe.as_ref()?;
        let result = match probe.result.try_recv() {
            Err(mpsc::TryRecvError::Empty) => return None,
            Err(mpsc::TryRecvError::Disconnected) => Err("preparation interrupted".into()),
            Ok(result) => result,
        };
        let probe = s.rt.standby_probe.take()?;
        if !due || s.rt.epoch != probe.epoch || s.rt.standby != probe.cycle {
            return None;
        }
        let current = match result {
            Ok(Some(c)) => c,
            Ok(None) => {
                s.defer_standby_check(now);
                return None;
            }
            Err(error) => {
                s.rt.standby = Standby::default();
                s.note(format!("Standby recovery cancelled: {error}"));
                return None;
            }
        };
        let deadline = probe.cycle.resumed?.max(probe.cycle.exhausted?) + CHECK_WINDOW;
        let id = s.active_instance_id.clone();
        s.rt.standby = Standby::default();
        if Instant::now() > deadline || !s.standby_eligible(now) || !s.standby_ready(now)
            || self.hw.radio_present() != Some(false)
            || !s.standby_card_allowed(&current, &id, &s.config.vendor_inf)
        {
            s.note("Standby recovery cancelled before taking the native adapter");
            return None;
        }
        // Switching adapters cannot transfer (or reset) the other card's cooldown.
        s.rt.standby_cooldowns.retain(|_, until| *until > now);
        s.rt.standby_cooldowns.insert(id.to_ascii_uppercase(), now + COOLDOWN);
        s.rt.hold = false;
        // Preserve the exhausted budget and never grant a native Code 10 override.
        let ch = s.channel();
        s.queue(Work::Launch(ch));
        s.note("Windows resumed after repeated radio exits in standby; retrying once");
        Some(StandbyLaunch { epoch: s.rt.epoch, card: current, deadline })
    }
}
