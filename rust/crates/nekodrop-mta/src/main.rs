// SPDX-License-Identifier: GPL-2.0-only
fn main() -> Result<(), Box<dyn std::error::Error + Send + Sync>> {
    if std::env::args().any(|s| s == "--selftest") {
        nekodrop_mta::selftest::run()?;
        println!(r#"{{"mta_selftest":"passed"}}"#);
        return Ok(());
    }
    nekodrop_mta::run()
}
