// SPDX-License-Identifier: GPL-2.0-only
//! Dedicated USB AirDrop radio selection and lifecycle.
//!
//! This module is production service code: `Supervisor` calls it for the
//! dedicated NPP-Radio v1 plugin and `RadioPluginHost` loads its manifest.
//! It never touches WinUSB directly; hardware access goes through the existing
//! `HardwareBackend` implementation and the plugin executable. Offline tests use
//! the service's mock backend and a real manifest loaded by `RadioPluginHost`.

use crate::card_catalog::AdapterProfile;
use crate::config::ServiceConfig;
use serde::{Deserialize, Serialize};
use std::path::Path;

pub const AIRDROP_VENDOR_ID: u16 = 0x0E8D;
pub const AIRDROP_PRODUCT_ID: u16 = 0x7612;
pub const AIRDROP_CHANNEL: i32 = 149;
pub const AIRDROP_WIDTH_MHZ: i32 = 20;
pub const DEDICATED_PLUGIN_ID: &str = "org.nekodrop.mt7612u-usb";

/// Parse the exact JSON emitted by the plugin's `--list-interfaces`. Using the
/// plugin's own nusb enumeration keeps the service and plugin identity
/// representation identical (instance, location, serial, driver).
pub fn interfaces_from_plugin_json(stdout: &str) -> Vec<InterfaceInfo> {
    stdout
        .lines()
        .rev()
        .find_map(|line| serde_json::from_str::<Vec<InterfaceInfo>>(line.trim()).ok())
        .unwrap_or_default()
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Bus {
    Usb,
    Pci,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct InterfaceInfo {
    pub instance_id: String,
    #[serde(default)]
    pub container_id: Option<String>,
    pub bus: Bus,
    pub interface: String,
    pub model: String,
    pub vendor_id: u16,
    pub product_id: u16,
    pub driver: String,
    pub location: String,
    #[serde(default)]
    pub serial: Option<String>,
    pub network: String,
}

impl InterfaceInfo {
    pub fn is_airdrop_eligible(&self) -> bool {
        self.bus == Bus::Usb
            && self.vendor_id == AIRDROP_VENDOR_ID
            && self.product_id == AIRDROP_PRODUCT_ID
            && self.driver.eq_ignore_ascii_case("winusb")
    }

    pub fn key(&self) -> CardKey {
        CardKey {
            instance_id: self.instance_id.clone(),
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CardKey {
    pub instance_id: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CardIdentity {
    pub instance_id: String,
    #[serde(default)]
    pub container_id: Option<String>,
    pub location: String,
    #[serde(default)]
    pub serial: Option<String>,
}

impl CardIdentity {
    pub fn key(&self) -> CardKey {
        CardKey {
            instance_id: self.instance_id.clone(),
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum IdentityStatus {
    Valid,
    Missing,
    Conflict(String),
}

fn clean_opt(value: Option<&str>) -> Option<String> {
    value.map(str::trim).filter(|v| !v.is_empty()).map(str::to_string)
}

fn has_prefix_ci(value: &str, prefix: &str) -> bool {
    value
        .get(..prefix.len())
        .is_some_and(|head| head.eq_ignore_ascii_case(prefix))
}

/// A real Windows USB PnP instance id for the exact VID/PID plus a non-empty
/// suffix. Unlike list position or VID/PID alone, this identifies one device
/// and its port, so two identical MT7612U sticks are distinguishable.
pub fn is_reliable_instance_id(instance_id: &str) -> bool {
    const PREFIX: &str = r"USB\VID_0E8D&PID_7612\";
    if !has_prefix_ci(instance_id, PREFIX) {
        return false;
    }
    instance_id
        .get(PREFIX.len()..)
        .is_some_and(|suffix| suffix.len() >= 4 && !suffix.trim().is_empty())
}

fn duplicate_location(snapshot: &[InterfaceInfo], row: &InterfaceInfo) -> bool {
    let location = row.location.trim();
    !location.is_empty()
        && snapshot
            .iter()
            .filter(|other| other.location.trim().eq_ignore_ascii_case(location))
            .count()
            > 1
}

fn identity_from_interface(row: &InterfaceInfo) -> Result<CardIdentity, &'static str> {
    if !row.is_airdrop_eligible() {
        return Err("not a USB 0E8D:7612 WinUSB interface");
    }
    if !is_reliable_instance_id(&row.instance_id) || row.location.trim().is_empty() {
        return Err("unreliable device instance or location");
    }
    Ok(CardIdentity {
        instance_id: row.instance_id.clone(),
        container_id: clean_opt(row.container_id.as_deref()),
        location: row.location.trim().to_string(),
        serial: clean_opt(row.serial.as_deref()),
    })
}

/// Resolve an explicit user choice to exactly one reliable AirDrop interface.
pub fn resolve_identity(
    key: &CardKey,
    snapshot: &[InterfaceInfo],
) -> Result<CardIdentity, &'static str> {
    let mut matches = snapshot
        .iter()
        .filter(|row| row.instance_id.eq_ignore_ascii_case(key.instance_id.trim()));
    let Some(row) = matches.next() else {
        return Err("selected AirDrop card is not present");
    };
    if matches.next().is_some() {
        return Err("selected AirDrop card instance is ambiguous");
    }
    let identity = identity_from_interface(row)?;
    if duplicate_location(snapshot, row) {
        return Err("AirDrop card location is ambiguous");
    }
    Ok(identity)
}

/// Strictly re-check a captured identity against a fresh enumeration.
pub fn identity_status(identity: &CardIdentity, snapshot: &[InterfaceInfo]) -> IdentityStatus {
    let mut matches = snapshot
        .iter()
        .filter(|row| row.instance_id.eq_ignore_ascii_case(&identity.instance_id));
    let Some(row) = matches.next() else {
        return IdentityStatus::Missing;
    };
    if matches.next().is_some() {
        return IdentityStatus::Conflict("duplicate device instance id".into());
    }
    if !row.is_airdrop_eligible() {
        return IdentityStatus::Conflict("interface or driver changed".into());
    }
    if row.location.trim() != identity.location {
        return IdentityStatus::Conflict("physical location changed".into());
    }
    if clean_opt(row.container_id.as_deref()) != identity.container_id {
        return IdentityStatus::Conflict("container id changed".into());
    }
    if clean_opt(row.serial.as_deref()) != identity.serial {
        return IdentityStatus::Conflict("serial number changed".into());
    }
    if duplicate_location(snapshot, row) {
        return IdentityStatus::Conflict("location ambiguous".into());
    }
    IdentityStatus::Valid
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum PauseReason {
    AwaitingSelection,
    CardMissing,
    IdentityConflict(String),
    BackendTakeFailed(String),
    ReleaseFailed(String),
    RadioFault(String),
    Suspended,
    Released(String),
}

impl PauseReason {
    pub fn as_str(&self) -> &'static str {
        match self {
            Self::AwaitingSelection => "awaitingSelection",
            Self::CardMissing => "cardMissing",
            Self::IdentityConflict(_) => "identityConflict",
            Self::BackendTakeFailed(_) => "backendTakeFailed",
            Self::ReleaseFailed(_) => "releaseFailed",
            Self::RadioFault(_) => "radioFault",
            Self::Suspended => "suspended",
            Self::Released(_) => "released",
        }
    }

    pub fn detail(&self) -> String {
        match self {
            Self::IdentityConflict(s)
            | Self::BackendTakeFailed(s)
            | Self::ReleaseFailed(s)
            | Self::RadioFault(s)
            | Self::Released(s) => s.clone(),
            Self::CardMissing => "selected AirDrop card is missing; select it again".into(),
            Self::AwaitingSelection => {
                "no AirDrop card selected; choose an eligible interface explicitly".into()
            }
            Self::Suspended => "released on sleep; select the AirDrop card again".into(),
        }
    }
}

#[derive(Debug, Clone, Default)]
pub struct DedicatedState {
    /// True when the dedicated AirDrop plugin is loaded. In that mode the
    /// service must never boot/fall back into the built-in (BE200) path.
    pub required: bool,
    pub selected: Option<CardIdentity>,
    pub held: Option<CardIdentity>,
    pub transfer_busy: bool,
    pub suspended: bool,
    pub paused: Option<PauseReason>,
    pub last_refresh: Option<std::time::Instant>,
    /// State from before a failed release, restored only after confirmed exit.
    pub release_retry_pause: Option<PauseReason>,
    pub release_retry_hold: Option<bool>,
    pub release_retry_at: Option<std::time::Instant>,
    pub release_retries: u8,
}

impl DedicatedState {
    pub fn from_config(config: &ServiceConfig) -> Self {
        let mut state = Self::default();
        if !config.airdrop_card_instance.trim().is_empty() {
            state.selected = Some(CardIdentity {
                instance_id: config.airdrop_card_instance.trim().to_string(),
                container_id: clean_opt(Some(config.airdrop_card_container.as_str())),
                location: config.airdrop_card_location.trim().to_string(),
                serial: clean_opt(Some(config.airdrop_card_serial.as_str())),
            });
        }
        state
    }

    pub fn selected_instance(&self) -> Option<&str> {
        self.selected.as_ref().map(|id| id.instance_id.as_str())
    }

    pub fn is_configured(&self) -> bool {
        self.selected.is_some()
    }

    /// Dedicated plugin is loaded or explicitly configured. This is the guard
    /// used by launch/hand-back/boot hooks to prevent BE200 fallback.
    pub fn is_dedicated_mode(&self) -> bool {
        self.required || self.selected.is_some()
    }

    pub fn is_active(&self) -> bool {
        self.held.is_some() && self.paused.is_none() && !self.suspended
    }

    pub fn requires_reselect(&self) -> bool {
        self.suspended || self.paused.is_some()
    }

    pub fn release_failed(&self) -> bool {
        matches!(self.paused, Some(PauseReason::ReleaseFailed(_)))
    }

    pub fn pause(&mut self, reason: PauseReason) {
        self.paused = Some(reason);
    }

    pub fn clear_for_selection(&mut self) {
        self.paused = None;
        self.suspended = false;
        self.held = None;
        self.transfer_busy = false;
        self.last_refresh = None;
        self.release_retry_pause = None;
        self.release_retry_hold = None;
        self.release_retry_at = None;
        self.release_retries = 0;
    }

    pub fn selected_json(&self) -> Option<serde_json::Value> {
        self.selected.as_ref().map(|id| serde_json::to_value(id).unwrap_or_default())
    }

    pub fn held_json(&self) -> Option<serde_json::Value> {
        self.held.as_ref().map(|id| serde_json::to_value(id).unwrap_or_default())
    }

    pub fn to_json(&self) -> serde_json::Value {
        serde_json::json!({
            "required": self.required,
            "selected": self.selected_json(),
            "held": self.held_json(),
            "transferBusy": self.transfer_busy,
            "suspended": self.suspended,
            "paused": self.paused.as_ref().map(|p| p.as_str()),
            "pauseDetail": self.paused.as_ref().map(PauseReason::detail).unwrap_or_default(),
            "active": self.is_active(),
        })
    }
}

/// A row shown to the user: every interface with interface/model/location/
/// network state, plus whether it is an eligible selectable AirDrop card.
#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct InterfaceRow {
    pub key: CardKey,
    pub instance_id: String,
    pub container_id: Option<String>,
    pub bus: Bus,
    pub interface: String,
    pub model: String,
    pub vendor_id: String,
    pub product_id: String,
    pub driver: String,
    pub location: String,
    pub serial: Option<String>,
    pub network: String,
    pub eligible: bool,
    pub selected: bool,
    pub held: bool,
}

impl InterfaceRow {
    pub fn display_line(&self) -> String {
        format!(
            "interface={}; model={}; location={}; network={}; driver={}; eligible={}; selected={}; held={}",
            self.interface,
            self.model,
            self.location,
            self.network,
            self.driver,
            self.eligible,
            self.selected,
            self.held
        )
    }
}

pub fn interface_rows(
    snapshot: &[InterfaceInfo],
    selected: Option<&CardKey>,
    held: Option<&CardIdentity>,
) -> Vec<InterfaceRow> {
    snapshot
        .iter()
        .map(|row| InterfaceRow {
            key: row.key(),
            instance_id: row.instance_id.clone(),
            container_id: row.container_id.clone(),
            bus: row.bus,
            interface: row.interface.clone(),
            model: row.model.clone(),
            vendor_id: format!("{:04X}", row.vendor_id),
            product_id: format!("{:04X}", row.product_id),
            driver: row.driver.clone(),
            location: row.location.clone(),
            serial: row.serial.clone(),
            network: row.network.clone(),
            eligible: row.is_airdrop_eligible(),
            selected: selected.is_some_and(|key| {
                row.instance_id.eq_ignore_ascii_case(key.instance_id.trim())
            }),
            held: held.is_some_and(|id| {
                row.instance_id.eq_ignore_ascii_case(&id.instance_id)
                    && row.location.trim() == id.location
            }),
        })
        .collect()
}

/// Validate that the dedicated plugin's declared user-supplied firmware files
/// exist beside the plugin executable. Never downloads or bundles firmware.
pub fn verify_plugin_firmware(profile: &AdapterProfile) -> Result<(), String> {
    let meta = profile
        .plugin_launch
        .as_ref()
        .ok_or("AirDrop plugin launch metadata is missing")?;
    if !meta.dedicated {
        return Ok(());
    }
    if meta.firmware_dir.is_empty() || meta.firmware_required.is_empty() {
        return Err("AirDrop plugin manifest must declare firmware.dir and firmware.required".into());
    }
    let exe = meta
        .exe_path
        .as_deref()
        .ok_or("AirDrop plugin executable path is missing")?;
    let exe_dir = Path::new(exe)
        .parent()
        .ok_or("AirDrop plugin executable has no directory")?;
    let firmware_dir = exe_dir.join(&meta.firmware_dir);
    let mut missing = Vec::new();
    for name in &meta.firmware_required {
        let path = firmware_dir.join(name);
        if !path.is_file() {
            missing.push(name.clone());
        }
    }
    if missing.is_empty() {
        Ok(())
    } else {
        Err(format!(
            "AirDrop firmware is user-supplied and not bundled; missing {} in {}",
            missing.join(", "),
            firmware_dir.display()
        ))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn be200() -> InterfaceInfo {
        InterfaceInfo {
            instance_id: r"PCI\VEN_8086&DEV_272B&SUBSYS_17741A56&REV_1A\4&1".into(),
            container_id: Some("container-be200".into()),
            bus: Bus::Pci,
            interface: "PCIe Wi-Fi function (vendor driver)".into(),
            model: "Killer BE1750x (BE200 8086:272B)".into(),
            vendor_id: 0x8086,
            product_id: 0x272B,
            driver: "Netwaw18".into(),
            location: "pci:slot=0".into(),
            serial: Some("BE200-SN".into()),
            network: "online".into(),
        }
    }

    fn mt(instance: &str, location: &str, container: &str) -> InterfaceInfo {
        InterfaceInfo {
            instance_id: instance.into(),
            container_id: Some(container.into()),
            bus: Bus::Usb,
            interface: "USB interface 0 (WinUSB)".into(),
            model: "MediaTek MT7612U (0E8D:7612)".into(),
            vendor_id: AIRDROP_VENDOR_ID,
            product_id: AIRDROP_PRODUCT_ID,
            driver: "WinUSB".into(),
            location: location.into(),
            serial: None,
            network: "offline".into(),
        }
    }

    const MT_A: &str = r"USB\VID_0E8D&PID_7612\CARD-A";
    const MT_B: &str = r"USB\VID_0E8D&PID_7612\CARD-B";

    fn a() -> InterfaceInfo {
        mt(MT_A, "usb bus=2 port=1:3", "container-mt-a")
    }

    fn b() -> InterfaceInfo {
        mt(MT_B, "usb bus=2 port=1:5", "container-mt-b")
    }

    #[test]
    fn usb_identity_representation_matches_plugin_contract() {
        let plugin_json = r#"[{"instanceId":"USB\\VID_0E8D&PID_7612\\CARD-A","containerId":null,"bus":"usb","interface":"USB interface (WinUSB)","model":"MediaTek MT7612U","vendorId":3725,"productId":30226,"driver":"WinUSB","location":"USB:bus=2;port_chain=[1, 3]","serial":null,"network":"offline"},{"instanceId":"USB\\VID_0E8D&PID_7612\\CARD-B","containerId":null,"bus":"usb","interface":"USB interface (WinUSB)","model":"MediaTek MT7612U","vendorId":3725,"productId":30226,"driver":"WinUSB","location":"USB:bus=2;port_chain=[1, 5]","serial":"SN-B","network":"offline"}]"#;
        let rows = interfaces_from_plugin_json(&format!("log line\n{plugin_json}\n"));
        assert_eq!(rows.len(), 2);
        assert_eq!(rows[0].instance_id, r"USB\VID_0E8D&PID_7612\CARD-A");
        assert_eq!(rows[0].location, "USB:bus=2;port_chain=[1, 3]");
        assert_eq!(rows[0].driver, "WinUSB");
        assert_eq!(rows[1].serial.as_deref(), Some("SN-B"));
        let a = resolve_identity(&rows[0].key(), &rows).unwrap();
        let b = resolve_identity(&rows[1].key(), &rows).unwrap();
        assert_eq!(a.location, "USB:bus=2;port_chain=[1, 3]");
        assert_eq!(b.serial.as_deref(), Some("SN-B"));
        assert_ne!(a, b);
        assert!(interfaces_from_plugin_json("").is_empty());
    }

    #[test]
    fn distinct_same_model_cards_resolve_by_instance_and_rows_show_fields() {
        let snap = vec![be200(), a(), b()];
        let id_b = resolve_identity(&CardKey { instance_id: MT_B.into() }, &snap).unwrap();
        assert_eq!(id_b.instance_id, MT_B);
        assert_ne!(
            id_b,
            resolve_identity(&CardKey { instance_id: MT_A.into() }, &snap).unwrap()
        );
        let rows = interface_rows(&snap, Some(&id_b.key()), Some(&id_b));
        assert_eq!(rows.len(), 3);
        assert!(!rows[0].eligible);
        assert_eq!(rows[0].network, "online");
        assert!(rows[1].eligible && !rows[1].selected);
        assert!(rows[2].eligible && rows[2].selected && rows[2].held);
        let line = rows[2].display_line();
        assert!(line.contains("model=MediaTek MT7612U"));
        assert!(line.contains("location=usb bus=2 port=1:5"));
        assert!(line.contains("network=offline"));
        assert!(rows[0].display_line().contains("network=online"));
    }

    #[test]
    fn enumeration_order_does_not_change_resolved_identity_or_status() {
        let snap1 = vec![a(), b()];
        let snap2 = vec![b(), be200(), a()];
        let key = CardKey { instance_id: MT_B.into() };
        let id1 = resolve_identity(&key, &snap1).unwrap();
        let id2 = resolve_identity(&key, &snap2).unwrap();
        assert_eq!(id1, id2);
        assert_eq!(identity_status(&id1, &snap1), IdentityStatus::Valid);
        assert_eq!(identity_status(&id1, &snap2), IdentityStatus::Valid);
    }

    #[test]
    fn missing_ambiguous_and_conflicting_identity_are_rejected() {
        let snap = vec![be200(), a(), b()];
        let id_a = resolve_identity(&CardKey { instance_id: MT_A.into() }, &snap).unwrap();
        assert!(matches!(
            resolve_identity(&CardKey { instance_id: r"USB\VID_0E8D&PID_7612\MISSING".into() }, &snap),
            Err(_)
        ));
        let dup = vec![a(), a(), b()];
        assert!(resolve_identity(&CardKey { instance_id: MT_A.into() }, &dup).is_err());
        let moved = vec![be200(), mt(MT_A, "usb bus=3 port=9:9", "container-mt-a"), b()];
        assert!(matches!(identity_status(&id_a, &moved), IdentityStatus::Conflict(_)));
        let container = vec![be200(), mt(MT_A, "usb bus=2 port=1:3", "container-other"), b()];
        assert!(matches!(identity_status(&id_a, &container), IdentityStatus::Conflict(_)));
        assert_eq!(identity_status(&id_a, &[be200(), b()]), IdentityStatus::Missing);
        assert!(!be200().is_airdrop_eligible());
        assert!(!is_reliable_instance_id(r"USB\VID_0E8D&PID_7612\1"));
        assert!(is_reliable_instance_id(MT_A));
    }
}
