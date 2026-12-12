// SPDX-License-Identifier: GPL-2.0-only
//! Native Rust Xiaomi Share / Lyra transport plugin (`NPP-User v3`),
//! replacing `app/NekoDrop.Core/Protocols/xiaomi/`.
//!
//! Implements QR-code pairing (`miexpress://` / `lyra://`), P-256 ECDH +
//! HKDF-SHA256 + AES-256-GCM authenticated Lyra sessions on TCP `38181-38200`,
//! bounded multi-file transfer, and atomic storage via `nekodrop-transfer`.

pub mod engine;
pub mod lyra;
pub mod selftest;

pub use engine::{Config, Engine};

/// Firewall-allowed TCP port range for Xiaomi Share / ShareMe.
pub const LISTEN_PORT_START: u16 = 38181;
pub const LISTEN_PORT_END: u16 = 38200;
