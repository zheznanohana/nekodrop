// SPDX-License-Identifier: GPL-2.0-only
//! Native Rust MTA (Mutual Transfer Alliance / 互传联盟) LAN transport plugin
//! (`NPP-User v3`), replacing `app/NekoDrop.Core/Protocols/MtaEngine.cs`.
//!
//! Implements UDP LAN discovery (brand/model mapping for OPPO, vivo, Xiaomi,
//! Realme, OnePlus, Meizu, Samsung), P-256 ECDH + AES-256-GCM authenticated
//! TCP file transfer, and atomic storage via `nekodrop-transfer`.

pub mod engine;
pub mod protocol;
pub mod selftest;

pub use engine::{Config, Engine};

/// Default MTA LAN discovery UDP port.
pub const DEFAULT_DISCOVERY_PORT: u16 = 53319;
/// Default MTA TCP transfer port.
pub const DEFAULT_TRANSFER_PORT: u16 = 53320;
