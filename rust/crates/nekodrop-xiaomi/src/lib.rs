// SPDX-License-Identifier: GPL-2.0-only
//! Xiaomi ShareMe QR protocol. Kept separate from the account-based Lyra stack.
use serde_json::{json, Value};
pub type Result<T> = std::result::Result<T, Box<dyn std::error::Error + Send + Sync>>;
mod engine;
mod key;
pub use engine::run;
pub use key::check as selftest;

pub mod lyra;
