// SPDX-License-Identifier: GPL-2.0-only
//! Correlate explicit standby intervals with the watchdog's bounded radio
//! retries. A single recovery attempt is allowed only after native hand-back.
use super::*;
use super::watchdog::{age, seconds, RADIO_RETRIES};

const CHECK_SECONDS: [u64; 3] = [45, 55, 75];
const CHAIN_GRACE: Duration = Duration::from_secs(120);
const MAX_SLEEP: Duration = Duration::from_secs(48 * 3600);
const CHECK_WINDOW: Duration = Duration::from_secs(90);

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
            // A late replacement 506 may itself precede the recorded failure.
            self.entered = [None; 2];
            self.deferred_gap = None;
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
        if at - start > MAX_SLEEP || self.entered.iter().flatten().any(|&other| other > at) {
            return None;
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

    fn due(&mut self, now: Instant) -> bool {
        for start in &mut self.entered {
            if start.is_some_and(|at| age(now, at) > MAX_SLEEP) {
                *start = None;
            }
        }
        if !self.sleeping() {
            self.deferred_gap = None;
        }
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
    pub(super) fn standby_card_allowed(&self, c: &CardInfo, id: &str, inf: &str) -> bool {
        card::vendor_driver_started(Some(c), id, inf) && !card::bound_to_proxy(c)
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
            && self.rt.last_standby_retry.is_none_or(|last| age(now, last) >= seconds(900))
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
        let mut s = self.lock();
        if entering {
            s.rt.standby.enter(at, PowerSource::KernelPower);
        } else if let Some(gap) = s.rt.standby.exit(at, PowerSource::KernelPower) {
            s.rt.woke = s.rt.woke.max(Some(gap));
        }
    }

    pub fn scm_resumed(&self, at: Instant) {
        let _ = self.lock().rt.standby.exit(at, PowerSource::Scm);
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

    pub(super) fn standby_retry(&self, now: Instant) -> Option<StandbyLaunch> {
        let (epoch, id, inf, cycle) = {
            let mut s = self.lock();
            if !s.rt.standby.due(now) {
                return None;
            }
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
            (s.rt.epoch, s.active_instance_id.clone(), s.config.vendor_inf.clone(), s.rt.standby)
        };
        // Do not hold the supervisor mutex during SetupAPI. An unavailable
        // child lock or a missing PnP entry can be transient. A live child,
        // a replacement device, or a driver problem is a hard stop.
        let present = self.hw.radio_present();
        let card = if present == Some(false) { self.hw.find(Some(&id)) } else { None };
        let mut s = self.lock();
        if s.rt.epoch != epoch || s.rt.standby != cycle {
            return None;
        }
        if !s.standby_eligible(now) || s.active_instance_id != id
            || s.config.vendor_inf != inf || present == Some(true)
        {
            s.rt.standby = Standby::default();
            return None;
        }
        let Some(c) = card.filter(|_| s.standby_ready(now)) else {
            s.defer_standby_check(now);
            return None;
        };
        if !s.standby_card_allowed(&c, &id, &inf) {
            s.rt.standby = Standby::default();
            s.note("Standby recovery: original native adapter could not be verified");
            return None;
        }
        // Prepare while Windows still owns the card. A cancelled check must
        // never queue a hand-back or restore a network we did not take.
        drop(s);
        let deadline = cycle.resumed?.max(cycle.exhausted?) + CHECK_WINDOW;
        let firmware = self.hw.ensure_firmware(&c);
        let current = self.hw.find(Some(&id));
        let idle = self.hw.radio_present() == Some(false);
        let mut s = self.lock();
        if s.rt.epoch != epoch || s.rt.standby != cycle {
            return None;
        }
        s.rt.standby = Standby::default();
        if let Err(e) = firmware {
            s.note(format!("Standby recovery: firmware preparation failed: {e}"));
            return None;
        }
        let Some(current) = current.filter(|d| {
            idle && Instant::now() <= deadline && s.standby_eligible(now) && s.standby_ready(now)
                && s.active_instance_id == id && s.config.vendor_inf == inf
                && d.hardware_id.eq_ignore_ascii_case(&c.hardware_id)
                && s.standby_card_allowed(d, &id, &inf)
        }) else {
            s.note("Standby recovery cancelled before taking the native adapter");
            return None;
        };
        s.rt.last_standby_retry = Some(now);
        s.rt.hold = false;
        // Preserve the exhausted budget and never grant a native Code 10 override.
        let ch = s.channel();
        s.queue(Work::Launch(ch));
        s.note("Windows resumed after repeated radio exits in standby; retrying once");
        Some(StandbyLaunch { epoch: s.rt.epoch, card: current, deadline })
    }
}
