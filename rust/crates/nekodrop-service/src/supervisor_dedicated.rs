// SPDX-License-Identifier: GPL-2.0-only
//! Minimal lifecycle hooks for the dedicated MT7612U USB AirDrop plugin.
//!
//! Selection, per-instance device lookup, Work::Launch/Return queuing, driver
//! release, sleep/fault cleanup and recovery remain owned by the upstream
//! `Supervisor`; this module only adds the explicit-instance selection,
//! identity re-check, 149/20 MHz launch, and pause/reselect policy around it.

use super::*;
use crate::airdrop::{
    self, CardKey, IdentityStatus, PauseReason, AIRDROP_CHANNEL, AIRDROP_WIDTH_MHZ,
};
use crate::card_catalog::is_dedicated_airdrop_profile;

impl Supervisor {
    fn dedicated_profile(&self, s: &SupervisorInner) -> Option<AdapterProfile> {
        s.profiles.iter().find(|p| is_dedicated_airdrop_profile(p)).cloned()
    }

    /// Leave the dedicated AirDrop path idle without queuing a release (used
    /// before anything was taken, or when hw.radio failed before spawning).
    fn pause_idle_airdrop(&self, s: &mut SupervisorInner, reason: PauseReason, detail: &str) {
        s.state = if matches!(reason, PauseReason::AwaitingSelection) {
            RadioState::Off
        } else {
            RadioState::Error
        };
        s.detail = detail.to_string();
        s.mode_changing = false;
        s.rt.hold = true;
        s.rt.resume = false;
        s.rt.quit_return = false;
        s.rt.wanted = false;
        s.rt.stopping = false;
        s.rt.pending = None;
        s.rt.retry_at = None;
        s.rt.card = None;
        s.rt.dedicated.held = None;
        s.rt.dedicated.paused = Some(reason);
        s.rt.dedicated.release_retry_pause = None;
        s.rt.dedicated.release_retry_hold = None;
        s.rt.dedicated.release_retry_at = None;
        s.rt.dedicated.release_retries = 0;
        s.note(detail.to_string());
    }

    pub(super) fn boot_dedicated(&self) {
        let mut s = self.lock();
        if let Some(profile) = self.dedicated_profile(&s) {
            s.active_profile = Some(profile.clone());
            s.caps = profile.capabilities.clone();
            s.card_name = format!("{} {}", profile.vendor_name, profile.family_name);
        }
        let Some(selected) = s.rt.dedicated.selected.clone() else {
            self.pause_idle_airdrop(
                &mut s,
                PauseReason::AwaitingSelection,
                "no AirDrop card selected; choose an eligible interface explicitly",
            );
            drop(s);
            self.publish();
            return;
        };
        let interfaces = self.hw.airdrop_interfaces();
        match airdrop::identity_status(&selected, &interfaces) {
            IdentityStatus::Valid => {}
            IdentityStatus::Missing => {
                self.pause_idle_airdrop(
                    &mut s,
                    PauseReason::CardMissing,
                    "selected AirDrop card is missing; select it again",
                );
                drop(s);
                self.publish();
                return;
            }
            IdentityStatus::Conflict(reason) => {
                let detail = format!("AirDrop card identity conflict: {reason}");
                self.pause_idle_airdrop(
                    &mut s,
                    PauseReason::IdentityConflict(reason),
                    &detail,
                );
                drop(s);
                self.publish();
                return;
            }
        }
        match self.hw.find(Some(&selected.instance_id)) {
            Some(card) => s.card(&card),
            None => {
                self.pause_idle_airdrop(
                    &mut s,
                    PauseReason::CardMissing,
                    "selected AirDrop card is missing; select it again",
                );
                drop(s);
                self.publish();
                return;
            }
        }
        s.rt.dedicated.last_refresh = Some(Instant::now());
        if !s.config.paused_after_quit && s.effective_mode().is_always_on() {
            s.start(false)
        } else {
            s.stop()
        }
        drop(s);
        self.publish();
    }

    /// Handle explicit AirDrop instance selection (`airdrop-select` or
    /// `card-manual` with `instanceId`). Called with the state lock held.
    pub(super) fn select_airdrop(
        &self,
        s: &mut SupervisorInner,
        cmd: &Value,
        now: Instant,
    ) -> Vec<Value> {
        let error = |e: String| vec![json!({"event":"card-manual","error":e})];
        let Some(profile) = self.dedicated_profile(s) else {
            return error("dedicated AirDrop radio plugin is not loaded".into());
        };
        if s.rt.dedicated.transfer_busy {
            return error("cannot switch AirDrop card while a transfer is active".into());
        }
        let Some(instance) = cmd["instanceId"]
            .as_str()
            .map(str::trim)
            .filter(|v| !v.is_empty())
        else {
            return error("instanceId is required for explicit AirDrop selection".into());
        };
        if s.rt.dedicated.release_failed() {
            // No other instance may be selected or started until the actual held
            // card is confirmed released. Clicking the still-held card (or the
            // explicit retry command) retries only that release.
            let held = s.rt.dedicated.held.clone();
            let matches_held = held.as_ref().is_some_and(|held| {
                held.instance_id.eq_ignore_ascii_case(instance)
                    && cmd["containerId"].as_str().map(str::trim).filter(|v| !v.is_empty())
                        .is_none_or(|v| held.container_id.as_deref() == Some(v))
                    && cmd["location"].as_str().map(str::trim).filter(|v| !v.is_empty())
                        .is_none_or(|v| held.location == v)
                    && cmd["serial"].as_str().map(str::trim).filter(|v| !v.is_empty())
                        .is_none_or(|v| held.serial.as_deref() == Some(v))
            });
            if matches_held {
                self.retry_airdrop_release(s, now);
                return vec![json!({
                    "event":"card-manual",
                    "error":"",
                    "selected":instance,
                    "releaseRetry":true
                })];
            }
            return error(
                "AirDrop card release is not confirmed; retry release of the held card first"
                    .into(),
            );
        }
        let interfaces = self.hw.airdrop_interfaces();
        let identity = match airdrop::resolve_identity(
            &CardKey { instance_id: instance.to_string() },
            &interfaces,
        ) {
            Ok(id) => id,
            Err(e) => return error(e.to_string()),
        };
        if let Some(container) = cmd["containerId"]
            .as_str()
            .map(str::trim)
            .filter(|v| !v.is_empty())
        {
            if identity.container_id.as_deref() != Some(container) {
                return error("selected AirDrop card container identity mismatch".into());
            }
        }
        if let Some(location) = cmd["location"]
            .as_str()
            .map(str::trim)
            .filter(|v| !v.is_empty())
        {
            if identity.location != location {
                return error("selected AirDrop card location identity mismatch".into());
            }
        }
        if let Some(serial) = cmd["serial"]
            .as_str()
            .map(str::trim)
            .filter(|v| !v.is_empty())
        {
            if identity.serial.as_deref() != Some(serial) {
                return error("selected AirDrop card serial identity mismatch".into());
            }
        }

        // Re-clicking the currently held, still-valid instance must not bounce
        // the radio; the upstream Work/Return path is kept for actual switches.
        let same_held = s.rt.card.as_ref().is_some_and(|c| {
            c.instance_id.eq_ignore_ascii_case(&identity.instance_id)
        }) && s.rt.dedicated.held.as_ref() == Some(&identity);
        if same_held
            && s.rt.dedicated.paused.is_none()
            && !s.rt.dedicated.suspended
            && matches!(s.state, RadioState::On | RadioState::Starting)
        {
            s.rt.dedicated.selected = Some(identity.clone());
            s.config.airdrop_card_instance = identity.instance_id.clone();
            s.config.airdrop_card_container = identity.container_id.clone().unwrap_or_default();
            s.config.airdrop_card_location = identity.location.clone();
            s.config.airdrop_card_serial = identity.serial.clone().unwrap_or_default();
            self.save(s);
            return vec![json!({"event":"card-manual","error":"","selected":identity.instance_id})];
        }

        // Keep reporting the actual held card until the queued upstream
        // Work::Return has released it; `selected` already names the target.
        let releasing = s.rt.card.is_some() || matches!(s.rt.pending, Some(Work::Return));
        let old_held = s.rt.dedicated.held.clone();
        s.rt.dedicated.clear_for_selection();
        if releasing && s.rt.card.is_some() {
            s.rt.dedicated.held = old_held;
        }
        s.rt.dedicated.selected = Some(identity.clone());
        s.rt.dedicated.last_refresh = Some(now);
        s.config.airdrop_card_instance = identity.instance_id.clone();
        s.config.airdrop_card_container = identity.container_id.clone().unwrap_or_default();
        s.config.airdrop_card_location = identity.location.clone();
        s.config.airdrop_card_serial = identity.serial.clone().unwrap_or_default();
        s.active_profile = Some(profile.clone());
        s.caps = profile.capabilities.clone();
        s.card_name = format!("{} {}", profile.vendor_name, profile.family_name);
        s.rt.hold = false;
        s.rt.retry_at = None;
        s.rt.user_off = false;
        s.rt.down = None;
        s.detail.clear();

        // If an actual card is held (or its fault release is already queued),
        // reuse the upstream Return -> resume Launch ordering so the old card is
        // released before the new one is taken. Otherwise queue Launch directly.
        if releasing {
            if !matches!(s.rt.pending, Some(Work::Return)) {
                s.queue(Work::Return);
            }
            s.rt.resume = true;
            s.rt.quit_return = true;
        } else if !s.config.paused_after_quit && s.effective_mode() != NetMode::Off {
            s.queue(Work::Launch(AIRDROP_CHANNEL));
            s.rt.resume = false;
            s.rt.quit_return = false;
        } else {
            s.state = RadioState::Off;
            s.rt.wanted = false;
            s.rt.stopping = false;
            s.rt.pending = None;
            s.mode_changing = false;
        }
        self.save(s);
        vec![json!({"event":"card-manual","error":"","selected":identity.instance_id})]
    }

    /// Re-check the selected instance against the current read-only interface
    /// list. Missing or identity-conflicting cards are released through the
    /// upstream Return path and pause for explicit reselection; never fallback.
    pub(super) fn refresh_airdrop(
        &self,
        s: &mut SupervisorInner,
        now: Instant,
        explicit: bool,
    ) -> Vec<Value> {
        let mut error = String::new();
        if s.rt.dedicated.release_failed() {
            let detail = s
                .rt
                .dedicated
                .paused
                .as_ref()
                .map(PauseReason::detail)
                .unwrap_or_else(|| "AirDrop card release is not confirmed".into());
            return if explicit {
                vec![json!({
                    "event":"airdrop-refresh",
                    "error":detail,
                    "airdrop":s.rt.dedicated.to_json()
                })]
            } else {
                Vec::new()
            };
        }
        let interfaces = self.hw.airdrop_interfaces();
        if let Some(selected) = s.rt.dedicated.selected.clone() {
            match airdrop::identity_status(&selected, &interfaces) {
                IdentityStatus::Valid => {
                    s.rt.dedicated.last_refresh = Some(now);
                }
                IdentityStatus::Missing => {
                    let detail = "selected AirDrop card is missing; select it again";
                    error = detail.into();
                    self.airdrop_lost(s, PauseReason::CardMissing, detail, now);
                }
                IdentityStatus::Conflict(reason) => {
                    let detail = format!("AirDrop card identity conflict: {reason}");
                    error = detail.clone();
                    self.airdrop_lost(s, PauseReason::IdentityConflict(reason), &detail, now);
                }
            }
        }
        if explicit {
            vec![json!({
                "event":"airdrop-refresh",
                "error":error,
                "airdrop":s.rt.dedicated.to_json()
            })]
        } else {
            Vec::new()
        }
    }

    fn airdrop_lost(
        &self,
        s: &mut SupervisorInner,
        reason: PauseReason,
        detail: &str,
        now: Instant,
    ) {
        if s.rt.dedicated.release_failed() {
            return;
        }
        s.detail = detail.to_string();
        s.state = RadioState::Error;
        s.rt.hold = true;
        s.rt.resume = false;
        s.rt.quit_return = false;
        s.rt.retry_at = None;
        s.rt.dedicated.paused = Some(reason);
        s.rt.dedicated.last_refresh = Some(now);
        s.note(detail.to_string());
        if s.rt.card.is_some() {
            // Tick will stop/release only the actual held card via Return.
            s.queue(Work::Return);
            s.rt.dedicated.last_refresh = Some(now);
        } else {
            // Invalidate any in-flight launch that already took Work::Launch.
            s.rt.epoch += 1;
            s.rt.dedicated.held = None;
            s.rt.wanted = false;
            s.rt.stopping = false;
            s.rt.pending = None;
            s.mode_changing = false;
        }
    }

    pub(super) fn refresh_dedicated_if_due(&self, now: Instant) {
        let mut s = self.lock();
        if !s.rt.dedicated.is_dedicated_mode()
            || s.rt.card.is_none()
            || s.rt.dedicated.paused.is_some()
        {
            return;
        }
        let due = s
            .rt
            .dedicated
            .last_refresh
            .is_none_or(|t| now.saturating_duration_since(t) >= Duration::from_secs(2));
        if due {
            let _ = self.refresh_airdrop(&mut s, now, false);
        }
    }

    /// Queue a release retry for the card that is actually still held. This
    /// never starts, selects or looks up another card.
    pub(super) fn retry_airdrop_release(&self, s: &mut SupervisorInner, now: Instant) -> bool {
        if !s.rt.dedicated.release_failed()
            || s.rt.card.is_none()
            || s.rt.pending.is_some()
            || (s.rt.dedicated.transfer_busy && !s.rt.shutdown)
        {
            return false;
        }
        s.rt.dedicated.release_retry_at = None;
        s.rt.dedicated.last_refresh = Some(now);
        s.rt.hold = true;
        s.note("retrying AirDrop release; keeping the held card until the plugin is confirmed exited");
        s.queue(Work::Return);
        true
    }

    pub(super) fn retry_dedicated_release_if_due(&self, now: Instant) {
        let mut s = self.lock();
        if !s.rt.dedicated.is_dedicated_mode()
            || !s.rt.dedicated.release_failed()
            || s.rt.card.is_none()
            || s.rt.pending.is_some()
            || (s.rt.dedicated.transfer_busy && !s.rt.shutdown)
        {
            return;
        }
        let due = s.rt.shutdown
            || s.rt
                .dedicated
                .release_retry_at
                .is_some_and(|t| now >= t);
        if due {
            self.retry_airdrop_release(&mut s, now);
        }
    }

    /// Launch only the explicitly selected USB AirDrop instance. Uses upstream
    /// find(Some(instance)), firmware check and RadioLaunch planning; never
    /// enters the generic vendor/proxy/station/restore paths or find(None).
    pub(super) fn launch_dedicated(
        &self,
        epoch: u64,
        _requested: i32,
        now: Instant,
    ) -> Result<()> {
        let (profile, identity) = {
            let s = self.lock();
            if s.rt.epoch != epoch || s.rt.dedicated.release_failed() {
                return Ok(());
            }
            (self.dedicated_profile(&s), s.rt.dedicated.selected.clone())
        };
        let Some(identity) = identity else {
            let mut s = self.lock();
            if s.rt.epoch == epoch {
                self.pause_idle_airdrop(
                    &mut s,
                    PauseReason::AwaitingSelection,
                    "no AirDrop card selected; choose an eligible interface explicitly",
                );
            }
            return Ok(());
        };
        let Some(profile) = profile else {
            let mut s = self.lock();
            if s.rt.epoch == epoch {
                self.pause_idle_airdrop(
                    &mut s,
                    PauseReason::BackendTakeFailed("dedicated plugin not loaded".into()),
                    "dedicated AirDrop radio plugin is not loaded",
                );
            }
            return Ok(());
        };
        {
            let s = self.lock();
            if s.rt.epoch != epoch {
                return Ok(());
            }
            if s.rt.dedicated.suspended {
                drop(s);
                let mut s = self.lock();
                if s.rt.epoch == epoch {
                    self.pause_idle_airdrop(
                        &mut s,
                        PauseReason::Suspended,
                        "released on sleep; select the AirDrop card again",
                    );
                }
                return Ok(());
            }
        }
        let interfaces = self.hw.airdrop_interfaces();
        match airdrop::identity_status(&identity, &interfaces) {
            IdentityStatus::Valid => {}
            IdentityStatus::Missing => {
                let mut s = self.lock();
                if s.rt.epoch == epoch {
                    self.pause_idle_airdrop(
                        &mut s,
                        PauseReason::CardMissing,
                        "selected AirDrop card is missing; select it again",
                    );
                }
                return Ok(());
            }
            IdentityStatus::Conflict(reason) => {
                let detail = format!("AirDrop card identity conflict: {reason}");
                let mut s = self.lock();
                if s.rt.epoch == epoch {
                    self.pause_idle_airdrop(
                        &mut s,
                        PauseReason::IdentityConflict(reason),
                        &detail,
                    );
                }
                return Ok(());
            }
        }
        let Some(card) = self.hw.find(Some(&identity.instance_id)) else {
            let mut s = self.lock();
            if s.rt.epoch == epoch {
                self.pause_idle_airdrop(
                    &mut s,
                    PauseReason::CardMissing,
                    "selected AirDrop card is missing; select it again",
                );
            }
            return Ok(());
        };
        if !is_dedicated_airdrop_profile(&card.profile) {
            let mut s = self.lock();
            if s.rt.epoch == epoch {
                self.pause_idle_airdrop(
                    &mut s,
                    PauseReason::BackendTakeFailed("selected profile is not dedicated".into()),
                    "selected AirDrop profile is not the dedicated plugin",
                );
            }
            return Ok(());
        }

        let gen = {
            let mut s = self.lock();
            if s.rt.epoch != epoch {
                return Ok(());
            }
            s.state = RadioState::Starting;
            s.detail.clear();
            s.rt.generation += 1;
            s.rt.station = false;
            s.rt.retained = false;
            s.awdl_attached = false;
            s.scanning = false;
            s.rt.rows.clear();
            s.rt.joined = None;
            s.wifi.clear();
            s.rt.confirmed = false;
            s.rt.auto_wifi_failures = 0;
            s.rt.probe = None;
            s.rt.passive = None;
            s.rt.awdl_data = None;
            s.rt.unicast = None;
            s.rt.unhandled_at = None;
            s.rt.unhandled_count = 0;
            s.rt.awdl_started = false;
            s.rt.ipv6_retries = 0;
            s.rt.ipv6_retry_at = None;
            s.rt.ipv6_in_flight = false;
            s.rt.ipv6_detail = false;
            s.card(&card);
            s.rt.card = Some(card.clone());
            s.rt.radio_before = None;
            s.channel = AIRDROP_CHANNEL;
            s.rt.he = false;
            s.rt.proxy_ready = true;
            s.rt.bind_attempted = false;
            s.rt.vendor_returned = false;
            s.rt.unclean = false;
            s.started_at = now;
            s.last_awdl_heard = now;
            s.rx_to_us = 0;
            s.rx_awdl = 0;
            s.tx_stall.reset();
            s.rx_deaf.reset();
            s.rt.generation
        };
        self.publish();

        if let Err(e) = self.hw.ensure_firmware(&card) {
            let mut s = self.lock();
            if s.rt.epoch == epoch {
                self.pause_idle_airdrop(&mut s, PauseReason::BackendTakeFailed(e.clone()), &e);
            }
            return Ok(());
        }

        let mut start = RadioStart::new(profile.clone(), AIRDROP_CHANNEL);
        start.width = AIRDROP_WIDTH_MHZ;
        start.high_throughput = false;
        start.aggregate = false;
        start.fast_unlock = false;
        start.coex_plan = false;
        start.bt_coex_balanced = false;
        start.sta_conf = None;
        start.instance_id = Some(identity.instance_id.clone());
        start.card_instance = Some(identity.instance_id.clone());
        start.card_container = identity.container_id.clone();
        start.card_location = Some(identity.location.clone());
        start.card_serial = identity.serial.clone();
        let launch = radio_backends::build_radio_launch_with_width(&start, AIRDROP_WIDTH_MHZ);
        self.log(&format!(
            "starting dedicated AirDrop plugin on channel {AIRDROP_CHANNEL} at {AIRDROP_WIDTH_MHZ} MHz for {}",
            identity.instance_id
        ));
        match self.hw.radio(launch, gen) {
            Ok(()) => {
                let mut s = self.lock();
                if s.rt.epoch == epoch {
                    s.rt.dedicated.held = Some(identity);
                    s.rt.dedicated.paused = None;
                    s.rt.dedicated.suspended = false;
                    s.rt.dedicated.last_refresh = Some(now);
                    s.rt.down = None;
                }
                Ok(())
            }
            Err(e) => {
                let mut s = self.lock();
                if s.rt.epoch == epoch {
                    self.pause_idle_airdrop(&mut s, PauseReason::BackendTakeFailed(e.clone()), &e);
                }
                Ok(())
            }
        }
    }

    /// Release only the actual held card. No vendor INF, restore, reconnect,
    /// sync-wake or other-card lookup is performed. Preserves pause/suspend
    /// reasons and lets upstream Return/resume start a newly selected card.
    pub(super) fn hand_back_dedicated(&self, epoch: u64, now: Instant) -> Result<()> {
        let (card, traits) = {
            let mut s = self.lock();
            if s.rt.epoch != epoch {
                return Ok(());
            }
            s.rt.generation += 1;
            s.rt.station = false;
            s.rt.retained = false;
            (s.rt.card.clone(), s.traits())
        };
        let released = if card.is_some() {
            let _ = self.hw.stop(traits, false);
            // Forced termination of a Kill-mode plugin can return clean=false
            // even after it exited, while a retained stuck child makes alive()
            // true. Only confirmed process exit counts as release.
            !self.hw.alive(true) && !self.hw.alive(false)
        } else {
            true
        };
        let mut s = self.lock();
        if s.rt.epoch != epoch {
            return Ok(());
        }
        if !released {
            let held_instance = s
                .rt
                .dedicated
                .held
                .as_ref()
                .map(|h| h.instance_id.clone())
                .or_else(|| card.as_ref().map(|c| c.instance_id.clone()))
                .unwrap_or_else(|| "held AirDrop card".into());
            let detail = format!(
                "AirDrop release failed: the plugin process for {held_instance} is still running; the card remains held. Retry release before selecting or starting another card."
            );
            if !s.rt.dedicated.release_failed() {
                s.rt.dedicated.release_retry_pause = s.rt.dedicated.paused.clone();
                s.rt.dedicated.release_retry_hold = Some(s.rt.hold);
                s.rt.dedicated.release_retries = 0;
            }
            s.rt.dedicated.paused = Some(PauseReason::ReleaseFailed(detail.clone()));
            s.rt.dedicated.last_refresh = Some(now);
            s.state = RadioState::Error;
            s.detail = detail.clone();
            s.rt.hold = true;
            s.rt.retry_at = None;
            s.rt.stopping = false;
            s.mode_changing = false;
            s.rt.quit_return = false;
            // Keep the actual card, held identity, selection and resume intent
            // intact until a later stop confirms that the old process exited.
            const MAX_AUTO_RETRIES: u8 = 2;
            if s.rt.dedicated.release_retries < MAX_AUTO_RETRIES {
                let attempt = s.rt.dedicated.release_retries;
                s.rt.dedicated.release_retries += 1;
                s.rt.dedicated.release_retry_at =
                    Some(now + Duration::from_secs(1u64 << attempt));
            } else {
                s.rt.dedicated.release_retry_at = None;
            }
            s.note(detail.clone());
            return Err(detail.into());
        }
        if s.rt.dedicated.release_failed() {
            let restored_pause = s.rt.dedicated.release_retry_pause.take();
            let restored_hold = s
                .rt
                .dedicated
                .release_retry_hold
                .take()
                .unwrap_or(s.rt.hold);
            s.rt.dedicated.paused = restored_pause;
            s.rt.hold = restored_hold;
        }
        s.rt.dedicated.release_retry_at = None;
        s.rt.dedicated.release_retries = 0;
        s.rt.proxy_ready = false;
        s.rt.bind_attempted = false;
        s.rt.card = None;
        s.rt.radio_before = None;
        s.rt.vendor_returned = true;
        s.rt.dedicated.held = None;
        s.rt.dedicated.last_refresh = Some(now);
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
        let paused = s.rt.dedicated.paused.clone();
        if matches!(paused, Some(PauseReason::AwaitingSelection)) {
            s.state = RadioState::Off;
            s.detail = paused.as_ref().map(PauseReason::detail).unwrap_or_default();
        } else if s.rt.dedicated.suspended || paused.is_some() || s.rt.hold {
            s.state = RadioState::Error;
            if let Some(reason) = &paused {
                s.detail = reason.detail();
            }
        } else {
            s.state = RadioState::Off;
            s.detail.clear();
        }
        s.rt.quit_return = false;
        if std::mem::take(&mut s.rt.resume) && !s.rt.shutdown {
            s.start(false)
        }
        Ok(())
    }
}

#[cfg(test)]
#[path = "supervisor_dedicated_tests.rs"]
mod tests;
