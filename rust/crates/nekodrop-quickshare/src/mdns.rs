// SPDX-License-Identifier: GPL-2.0-only
//! Quick Share endpoint info codec (`_FC9F5ED42C8A._tcp.local.` `n=` record)
//! and dual-transport (LAN + BLE) peer table matching `quickshare-bridge.py`.

use base64::Engine as _;
use std::time::{Duration, Instant};

pub const LAN_TTL: Duration = Duration::from_secs(15);
pub const BLE_TTL: Duration = Duration::from_secs(20);

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[repr(u8)]
pub enum ShareTargetType {
    Unknown = 0,
    Phone = 1,
    Tablet = 2,
    Laptop = 3,
}

impl ShareTargetType {
    pub fn from_u8(v: u8) -> Self {
        match v {
            1 => Self::Phone,
            2 => Self::Tablet,
            3 => Self::Laptop,
            _ => Self::Unknown,
        }
    }

    pub fn model_label(self) -> &'static str {
        match self {
            Self::Tablet => "Quick Share Tablet",
            _ => "Quick Share",
        }
    }
}

/// Encodes a Quick Share `n=` base64url endpoint info blob:
/// `[flags(1) | 16 zero salt/id bytes | name_len(1) | utf8_name]`
pub fn encode_endpoint_info(device_type: ShareTargetType, name: &str) -> String {
    let name_bytes = name.as_bytes();
    let trimmed = &name_bytes[..name_bytes.len().min(60)];
    let mut raw = Vec::with_capacity(18 + trimmed.len());
    // Version 0, visibility bit 0, device type in bits 1..3
    raw.push(((device_type as u8) & 0x07) << 1);
    raw.extend_from_slice(&[0u8; 16]);
    raw.push(trimmed.len() as u8);
    raw.extend_from_slice(trimmed);
    base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(&raw)
}

/// Decodes a Quick Share `n=` base64url endpoint info blob into `(ShareTargetType, name)`.
pub fn decode_endpoint_info(b64: &str) -> Option<(ShareTargetType, String)> {
    let raw = base64::engine::general_purpose::URL_SAFE_NO_PAD
        .decode(b64.trim())
        .or_else(|_| base64::engine::general_purpose::URL_SAFE.decode(b64.trim()))
        .ok()?;
    if raw.len() < 18 {
        return None;
    }
    let kind = ShareTargetType::from_u8((raw[0] >> 1) & 0x07);
    let len = raw[17] as usize;
    if raw.len() < 18 + len {
        return None;
    }
    let name = String::from_utf8_lossy(&raw[18..18 + len]).into_owned();
    Some((kind, clean_device_name(&name)))
}

pub fn peer_name(raw: &str) -> String {
    let text: String = raw
        .chars()
        .take(90)
        .filter(|c| !c.is_control())
        .collect::<String>()
        .trim()
        .to_string();
    if text == "(unnamed device)" {
        String::new()
    } else {
        text
    }
}

pub fn clean_device_name(raw: &str) -> String {
    let n = peer_name(raw);
    if n.is_empty() {
        "Quick Share".into()
    } else {
        n
    }
}

#[derive(Debug, Clone)]
pub struct PeerEntry {
    pub endpoint_id: String,
    pub device_name: String,
    pub device_type: ShareTargetType,
    pub lan_address: String,
    pub lan_port: u16,
    pub lan_seen: Option<Instant>,
    pub bt_mac: String,
    pub bt_seen: Option<Instant>,
}

impl PeerEntry {
    pub fn new(endpoint_id: impl Into<String>) -> Self {
        Self {
            endpoint_id: endpoint_id.into(),
            device_name: "Quick Share".into(),
            device_type: ShareTargetType::Phone,
            lan_address: String::new(),
            lan_port: 0,
            lan_seen: None,
            bt_mac: String::new(),
            bt_seen: None,
        }
    }

    pub fn has_fresh_lan(&self, now: Instant) -> bool {
        !self.lan_address.is_empty()
            && self.lan_port > 0
            && self
                .lan_seen
                .is_some_and(|t| now.saturating_duration_since(t) <= LAN_TTL)
    }

    pub fn has_fresh_bt(&self, now: Instant) -> bool {
        !self.bt_mac.is_empty()
            && self
                .bt_seen
                .is_some_and(|t| now.saturating_duration_since(t) <= BLE_TTL)
    }

    pub fn is_alive(&self, now: Instant) -> bool {
        self.has_fresh_lan(now) || self.has_fresh_bt(now)
    }

    pub fn update_identity(&mut self, name: &str, kind: ShareTargetType) {
        let cleaned = peer_name(name);
        if !cleaned.is_empty() {
            self.device_name = cleaned;
            self.device_type = kind;
        }
    }
}
