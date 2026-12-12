// SPDX-License-Identifier: GPL-2.0-only
//! Minimal CoAP v1 (RFC 7252) packet codec and Huawei Share LAN advertisement helpers.

use serde::{Deserialize, Serialize};
use std::net::Ipv4Addr;

pub const COAP_VERSION: u8 = 1;
pub const TYPE_NON: u8 = 1;
pub const CODE_POST: u8 = 0x02;
pub const PAYLOAD_MARKER: u8 = 0xFF;
pub const MAX_DATAGRAM_BYTES: usize = 8192;

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DiscoveryPayload {
    pub id: String,
    pub name: String,
    pub brand: String,
    pub kind: String,
    pub host: String,
    pub port: u16,
    #[serde(default)]
    pub pubkey_b64: String,
}

/// Encodes a non-confirmable CoAP POST packet carrying a JSON discovery payload.
pub fn encode_advertisement(msg_id: u16, payload: &DiscoveryPayload) -> Result<Vec<u8>, String> {
    let body = serde_json::to_vec(payload).map_err(|e| e.to_string())?;
    let path = b"hwshare";
    let mut out = Vec::with_capacity(16 + path.len() + body.len());
    // Ver=1 (01), Type=NON (01), TKL=0 (0000) -> 0x50
    out.push((COAP_VERSION << 6) | (TYPE_NON << 4));
    out.push(CODE_POST);
    out.extend_from_slice(&msg_id.to_be_bytes());
    // Option 11 (Uri-Path), delta=11, len=path.len()
    out.push((11 << 4) | (path.len() as u8 & 0x0F));
    out.extend_from_slice(path);
    out.push(PAYLOAD_MARKER);
    out.extend_from_slice(&body);
    if out.len() > MAX_DATAGRAM_BYTES {
        return Err("CoAP advertisement exceeds 8192 bytes".into());
    }
    Ok(out)
}

/// Decodes a CoAP discovery packet and validates it came from the same LAN subnet
/// and not from our own address or device ID.
pub fn decode_advertisement(
    raw: &[u8],
    sender_ip: Ipv4Addr,
    local_ip: Ipv4Addr,
    prefix: u8,
    own_id: &str,
) -> Option<DiscoveryPayload> {
    if raw.len() < 6 || raw.len() > MAX_DATAGRAM_BYTES {
        return None;
    }
    if sender_ip == local_ip || !same_subnet(sender_ip, local_ip, prefix) {
        return None;
    }
    let ver = raw[0] >> 6;
    if ver != COAP_VERSION {
        return None;
    }
    let tkl = (raw[0] & 0x0F) as usize;
    let mut pos = 4 + tkl;
    if pos >= raw.len() {
        return None;
    }
    while pos < raw.len() {
        let b = raw[pos];
        if b == PAYLOAD_MARKER {
            pos += 1;
            break;
        }
        let mut delta = (b >> 4) as usize;
        let mut len = (b & 0x0F) as usize;
        pos += 1;
        if delta == 13 {
            delta = *raw.get(pos)? as usize + 13;
            pos += 1;
        } else if delta == 14 {
            let hi = *raw.get(pos)? as usize;
            let lo = *raw.get(pos + 1)? as usize;
            delta = ((hi << 8) | lo) + 269;
            pos += 2;
        } else if delta == 15 {
            return None;
        }
        let _ = delta;
        if len == 13 {
            len = *raw.get(pos)? as usize + 13;
            pos += 1;
        } else if len == 14 {
            let hi = *raw.get(pos)? as usize;
            let lo = *raw.get(pos + 1)? as usize;
            len = ((hi << 8) | lo) + 269;
            pos += 2;
        } else if len == 15 {
            return None;
        }
        pos = pos.checked_add(len)?;
        if pos > raw.len() {
            return None;
        }
    }
    if pos >= raw.len() {
        return None;
    }
    let mut payload: DiscoveryPayload = serde_json::from_slice(&raw[pos..]).ok()?;
    if payload.id.is_empty() || payload.id == own_id || payload.port == 0 {
        return None;
    }
    if payload.host.is_empty() {
        payload.host = sender_ip.to_string();
    }
    Some(payload)
}

pub fn same_subnet(a: Ipv4Addr, b: Ipv4Addr, prefix: u8) -> bool {
    let mask = if prefix == 0 {
        0u32
    } else if prefix >= 32 {
        u32::MAX
    } else {
        !0u32 << (32 - prefix)
    };
    (u32::from(a) & mask) == (u32::from(b) & mask)
}

pub fn broadcast_addr(local_ip: Ipv4Addr, prefix: u8) -> Ipv4Addr {
    let mask = if prefix == 0 {
        0u32
    } else if prefix >= 32 {
        u32::MAX
    } else {
        !0u32 << (32 - prefix)
    };
    Ipv4Addr::from(u32::from(local_ip) | !mask)
}

/// Sanitizes a Huawei Share peer display name to printable UTF-8 <= 90 chars.
pub fn clean_peer_name(raw: &str) -> String {
    let s: String = raw
        .chars()
        .filter(|c| !c.is_control())
        .take(90)
        .collect::<String>()
        .trim()
        .to_string();
    if s.is_empty() {
        "Huawei".into()
    } else {
        s
    }
}

/// Maps device kind (`phone`/`tablet`/`computer`) to the model label used by the UI.
pub fn model_label(brand: &str, kind: &str) -> String {
    let brand = if brand.trim().is_empty() { "Huawei" } else { brand.trim() };
    let suffix = match kind {
        "phone" => "手机",
        "tablet" => "平板",
        "computer" => "电脑",
        _ => "",
    };
    if suffix.is_empty() {
        brand.to_string()
    } else {
        format!("{brand} {suffix}")
    }
}
