// SPDX-License-Identifier: GPL-2.0-only
use super::*;
impl SupervisorInner {
    /// The last Windows session or a sleep may have left a `safe_hand_back` card's DMA
    /// running (#72), so no radio starts on it before the Windows driver had the card. On
    /// demand the card only has to be back; Concurrent waits until that driver has settled.
    pub(super) fn driver_first(&self) -> bool {
        self.caps.safe_hand_back
            && !self.rt.driver_ran
            && (self.rt.driver_until.is_none() || self.effective_mode() == NetMode::Concurrent)
    }
    /// The Windows driver needs a new turn: the radio may have left the card in any state.
    pub(super) fn driver_lost(&mut self) {
        self.rt.driver_ran = false;
        self.rt.driver_until = None
    }
    /// Another card has had no turn yet.
    pub(super) fn driver_is_for(&mut self, c: &CardInfo) {
        if self.rt.driver_card != c.instance_id {
            self.rt.driver_card = c.instance_id.clone();
            self.driver_lost()
        }
    }
    /// Gives the card back unless it is; `settle` starts the radio afterwards.
    pub(super) fn wait_for_windows_driver(&mut self) {
        self.note("the radio starts after the Windows driver has run on the card");
        if !(self.rt.vendor_returned
            && self.rt.driver_until.is_some()
            && self.state == RadioState::Off)
        {
            self.queue(Work::Return)
        }
        self.rt.waiting = true;
        self.rt.look_at = None
    }
    /// The Windows driver got the card at `now`, or had it before (`bound` false).
    fn driver_took_card(&mut self, c: &CardInfo, bound: bool, now: Instant) {
        self.driver_is_for(c);
        self.rt.returns_failed = 0;
        self.rt.resets_refused = 0;
        let until = self.rt.driver_until;
        if until.is_none() || bound && until.is_some_and(|t| t > now) {
            self.rt.driver_until = Some(now + self.rt.driver_wait)
        }
    }
    /// A hand-back failed while the radio waits: try again, less and less often.
    pub(super) fn return_failed(&mut self, now: Instant) {
        self.rt.returns_failed += 1;
        let wait = (10u64 << self.rt.returns_failed.min(5)).min(300);
        self.rt.look_at = Some(now + Duration::from_secs(wait));
        self.note(format!(
            "the card did not go back to Windows; trying again in {wait} s"
        ))
    }
}
impl Supervisor {
    /// Restarts the device after an unclean radio stop or vendor Code 10; true when
    /// the Windows driver runs afterwards. `failed`: it did not start, so try a second time,
    /// but not again and again when hand-backs keep failing.
    fn reset_card(&self, c: &CardInfo, failed: bool) -> bool {
        let tries = {
            let s = self.lock();
            match (failed, s.rt.returns_failed, s.rt.resets_refused) {
                (false, _, 0..=2) => 1,
                (true, 0..=1, _) => 2,
                _ => 0,
            }
        };
        for _ in 0..tries {
            self.log(if failed {
                "restarting the Wi-Fi device after the Windows driver failed to start"
            } else {
                "restarting the Wi-Fi device after an unclean radio shutdown"
            });
            if self.hw.restart(c) {
                if c.profile.capabilities.safe_hand_back {
                    self.lock().rt.unclean = false // reset, even if its driver does not start
                }
                if self.hw.vendor_running(c) {
                    return true;
                }
            } else if !failed {
                self.lock().rt.resets_refused += 1
            }
        }
        false
    }
    /// Resets a card after an unclean stop. Only a `safe_hand_back` card must then run.
    fn reset_unclean(&self, c: &CardInfo) -> Result<()> {
        if self.reset_card(c, false)
            || !c.profile.capabilities.safe_hand_back
            || self.reset_card(c, true)
        {
            return Ok(());
        }
        Err("the Windows Wi-Fi driver did not start after the device was reset".into())
    }
    pub(super) fn hand_back(&self, epoch: u64, now: Instant) -> Result<()> {
        self.wait_restore();
        let began = Instant::now();
        let (card, traits, cfg, before, preferred, reconnect, taken, fast) = {
            let mut s = self.lock();
            s.rt.generation += 1;
            s.rt.station = false;
            s.rt.retained = false;
            let preferred =
                s.rt.net
                    .as_ref()
                    .map(|n| n.ssid.clone())
                    .or_else(|| Some(s.rt.windows_ssid.clone()).filter(|n| !n.is_empty()))
                    .or_else(|| {
                        s.rt.known
                            .all()
                            .into_iter()
                            .filter(|e| e.auto_connect)
                            .min_by_key(|e| e.hidden)
                            .map(|e| e.ssid.clone())
                    })
                    .unwrap_or_default();
            (
                s.rt.card.clone(),
                s.traits(),
                s.config.clone(),
                s.rt.radio_before,
                preferred,
                !s.rt.user_off,
                s.rt.card.is_some(),
                std::mem::take(&mut s.rt.fast),
            )
        };
        let stopped = if fast {
            // The radio resets the card at once instead of finishing a scan first.
            self.hw.command("quit-now");
            let at_once = ChipTraits {
                finish_scan_before_stop: false,
                ..traits
            };
            self.hw.stop(at_once, false)
        } else {
            self.hw.stop(traits, false)
        };
        if fast && !stopped {
            self.log("the radio did not stop in time; the card is reset when it goes back")
        }
        let mut reset = {
            let mut s = self.lock();
            if !stopped && traits.finish_scan_before_stop {
                s.rt.unclean = true;
                s.driver_lost()
            }
            if s.rt.epoch != epoch {
                return Ok(());
            }
            s.rt.unclean
        };
        if let Some(id) = cfg.station_tap_id {
            match self.hw.release(id) {
                Ok(()) => {
                    let mut s = self.lock();
                    s.config.station_tap_id = None;
                    self.save(&s)
                }
                Err(e) => self.log(&e),
            }
        }
        if fast && self.lock().rt.shutdown {
            // Windows installs no driver while it shuts down (0xe0000223), and trying held
            // the shutdown up. The next boot gives the card back.
            if taken {
                self.log(
                    "Windows is shutting down; the card goes back when the service starts next",
                )
            }
            let mut s = self.lock();
            s.rt.stopping = false;
            s.mode_changing = false;
            s.state = RadioState::Off;
            return Ok(());
        }
        if let Some(c) = card.or_else(|| self.hw.find(None)) {
            let current = self.hw.find(Some(&c.instance_id));
            let ours = card::bound_to_proxy(&c)
                || current.as_ref().is_some_and(card::bound_to_proxy)
                || taken;
            if c.profile.capabilities.safe_hand_back && !taken && ours {
                // Left on the proxy by an earlier run or a Windows shutdown: nobody knows
                // whether its radio stopped. It stays ours until its Windows driver runs.
                let mut s = self.lock();
                s.rt.unclean = true;
                s.rt.card = Some(c.clone());
                reset = true
            }
            if ours && !c.profile.proxy_inf_name.is_empty() {
                if cfg.card_off_bus {
                    if self.hw.still_off_bus(&c) {
                        return Err("The Wi-Fi card stopped responding (it is off the PCIe bus). Shut the PC down, unplug its power for a minute, then start it again.".into());
                    }
                    let mut s = self.lock();
                    s.config.card_off_bus = false;
                    s.rt.hold = false;
                    self.save(&s)
                }
                if self.hw.bind_pending(&c) {
                    let mut s = self.lock();
                    if s.rt.epoch == epoch {
                        s.rt.retry_at = Some(now + Duration::from_secs(2));
                        s.rt.stopping = true;
                    }
                    return Ok(());
                }
                let vendor = current.as_ref().is_some_and(|o| {
                    card::vendor_driver_started(Some(o), &c.instance_id, &cfg.vendor_inf)
                });
                if !vendor {
                    self.log("returning Wi-Fi card to Windows");
                    if let Err(e) = self.hw.bind_vendor(&c, &cfg.vendor_inf) {
                        if !self.hw.bind_pending(&c) && e != "driver bind pending" {
                            // A card that lost its state (sleep #474, or MT7922 after failed
                            // firmware start #598) can fail the vendor driver's first start
                            // with Code 10; restart the device even after a clean stop.
                            if !self.reset_card(&c, true) {
                                return Err(e);
                            }
                            self.log("the Windows driver started after a device restart");
                        } else {
                            let mut s = self.lock();
                            if s.rt.epoch == epoch {
                                s.rt.retry_at = Some(now + Duration::from_secs(2));
                                s.rt.stopping = true;
                                s.detail = e;
                                s.state = RadioState::Error;
                            }
                            return Ok(());
                        }
                    } else if reset {
                        self.reset_unclean(&c)?;
                    } else if !self.hw.vendor_running(&c) {
                        // SetupAPI UpdateDriverForPlugAndPlayDevices can return success
                        // while the vendor driver fails to start with Code 10 (#598).
                        if !self.reset_card(&c, true) {
                            return Err("the Windows Wi-Fi driver failed to start (Code 10)".into());
                        }
                        self.log("the Windows driver started after a device restart");
                    }
                } else if reset {
                    self.reset_unclean(&c)?;
                }
                self.lock().rt.unclean = false;
            }
            self.lock()
                .driver_took_card(&c, ours, now + began.elapsed());
            let hw = self.hw.clone();
            let inner = self.inner.clone();
            let task = self.hw.background(Box::new(move || {
                let cancel = || inner.lock().unwrap_or_else(|e| e.into_inner()).rt.epoch != epoch;
                if !cancel()
                    && !hw.restore(&c, &preferred, before, reconnect && ours, &cancel)
                    && ours
                    && !cancel()
                    && hw.restart(&c)
                    && !cancel()
                {
                    hw.restore(&c, &preferred, before, reconnect, &cancel);
                }
                if !cancel() {
                    hw.sync_wake(&c, &cancel)
                }
            }));
            *self.reconnect.lock().unwrap_or_else(|e| e.into_inner()) = task;
        }
        let mut s = self.lock();
        s.rt.proxy_ready = false;
        s.rt.card = None;
        s.rt.radio_before = None;
        s.rt.vendor_returned = true;
        if s.rt.epoch != epoch {
            return Ok(());
        }
        s.rt.stopping = false;
        s.mode_changing = false;
        s.awdl_attached = false;
        s.channel = 0;
        s.wifi.clear();
        s.ssid.clear();
        s.scanning = false;
        s.rt.net = None;
        s.rt.manual = false;
        s.rt.joined = None;
        s.rt.scan.clear();
        s.rt.scan_at = None;
        s.rt.scan_backoff_at = None;
        if s.rt.hold {
            s.state = RadioState::Error
        } else {
            s.state = RadioState::Off;
            s.detail.clear()
        }
        s.rt.quit_return = false;
        if std::mem::take(&mut s.rt.resume) && !s.rt.shutdown {
            s.start(false)
        }
        Ok(())
    }
    /// Starts the radio that waits for the Windows driver, once that driver had its time on
    /// the card and its Wi-Fi interface is up. Never gives up.
    pub(super) fn settle(&self, now: Instant) {
        {
            let mut s = self.lock();
            let running = matches!(s.state, RadioState::Starting | RadioState::On);
            if running && s.rt.pending.is_none() && !s.rt.stopping {
                s.rt.waiting = false // another path started it
            }
            if s.rt.woke.is_some() && s.caps.safe_hand_back {
                s.rt.driver_wait = WAKE_SETTLE;
                s.rt.driver_until = s.rt.driver_until.map(|_| now + WAKE_SETTLE)
            }
        }
        let due = |s: &SupervisorInner| {
            s.rt.waiting
                && !matches!(s.state, RadioState::Starting | RadioState::On)
                && s.rt.pending.is_none()
                && !s.rt.stopping
                && s.rt.look_at.is_none_or(|t| now >= t)
        };
        if !due(&self.lock()) {
            return;
        }
        let card = self.hw.find(None);
        let mut s = self.lock();
        if !due(&s) {
            return;
        }
        match card {
            Some(c) if card::bound_to_proxy(&c) || s.rt.card.is_some() => {
                s.queue(Work::Return);
                return;
            }
            Some(c) if c.started && c.network_interface_id.is_some() => {
                s.card(&c);
                s.driver_took_card(&c, false, now);
                let until = s.rt.driver_until.unwrap_or(now);
                if now >= until {
                    s.rt.driver_ran = true
                }
                if !s.driver_first() {
                    s.rt.waiting = false;
                    s.note("the Windows driver is up; starting the radio");
                    s.start(false);
                    return;
                }
                s.rt.look_at = Some(until);
                s.state = RadioState::Off
            }
            // No card, or its driver is still starting.
            _ => s.rt.look_at = Some(now + WAKE_SETTLE),
        }
        if s.state != RadioState::Error {
            s.detail = "waiting for the Windows Wi-Fi driver".into()
        }
    }
}
