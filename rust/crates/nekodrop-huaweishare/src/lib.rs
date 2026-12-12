// SPDX-License-Identifier: GPL-2.0-only
//! Native Rust Huawei Share LAN transport plugin (`NPP-User v3` + legacy bridge CLI).
//!
//! Replaces `installer/huaweishare/huaweishare-bridge.py` with a zero-Python
//! native binary using CoAP UDP discovery (port 5684), P-256 + AES-256-GCM
//! authenticated sessions, bounded DFile TCP transfers (ports 38790-38819),
//! and `nekodrop-transfer` for safe atomic file storage.

pub mod coap;
pub mod crypto;
pub mod dfile;
pub mod engine;
pub mod selftest;

pub use engine::{Config, Engine};

/// CoAP LAN discovery port used by Huawei Share.
pub const DEFAULT_DISCOVERY_PORT: u16 = 5684;
/// IPv4 multicast group for Huawei Share discovery.
pub const DISCOVERY_MULTICAST: std::net::Ipv4Addr = std::net::Ipv4Addr::new(224, 0, 0, 1);
/// Firewall-allowed TCP receive port range for DFile sessions.
pub const LISTEN_PORT_START: u16 = 38790;
pub const LISTEN_PORT_END: u16 = 38819;
