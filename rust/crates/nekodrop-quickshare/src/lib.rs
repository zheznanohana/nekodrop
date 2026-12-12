// SPDX-License-Identifier: GPL-2.0-only
//! Native Rust Quick Share (Android Nearby Share) transport plugin (`NPP-User v3` + legacy bridge CLI).
//!
//! Replaces `installer/quickshare-bridge.py` with a zero-Python native binary
//! implementing mDNS (`_FC9F5ED42C8A._tcp.local.`), BLE/BT RFCOMM loopback proxy
//! integration, UKEY2 P-256 ECDH + AES-256-GCM/HMAC-SHA256 secure framing,
//! Nearby Connections OfflineFrame / WireFormat protobuf framing, and bounded
//! atomic file storage via `nekodrop-transfer`.

pub mod bt_proxy;
pub mod engine;
pub mod mdns;
pub mod proto;
pub mod selftest;
pub mod ukey2;

pub use engine::{Config, Engine};

/// Default Quick Share LAN TCP listener port.
pub const DEFAULT_PORT: u16 = 53318;
/// Quick Share mDNS service type.
pub const MDNS_SERVICE_TYPE: &str = "_FC9F5ED42C8A._tcp.local.";
