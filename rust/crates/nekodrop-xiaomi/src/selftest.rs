// SPDX-License-Identifier: GPL-2.0-only
//! Offline loopback self-test for `nekodrop-xiaomi` (QR pairing + Lyra encrypted transfer).

use crate::engine::{localhost_ip, Config, Engine};
use crate::lyra::QrPairingInfo;
use std::time::Duration;

pub async fn run() -> Result<(), Box<dyn std::error::Error>> {
    let tmp = tempfile::tempdir()?;
    let src_dir = tmp.path().join("src");
    let dst_dir = tmp.path().join("dst");
    std::fs::create_dir_all(&src_dir)?;
    std::fs::create_dir_all(&dst_dir)?;
    let src_file = src_dir.join("xiaomi-photo.bin");
    let payload: Vec<u8> = (0..90_000u32).map(|i| (i % 241) as u8).collect();
    std::fs::write(&src_file, &payload)?;

    let listener = Engine::bind_listener(localhost_ip(), Some(0)).await?;
    let rx_port = listener.local_addr()?.port();

    let mut rx_cfg = Config::new("Xiaomi PC", &dst_dir);
    rx_cfg.take_all = true;
    let (rx_engine, mut rx_events) = Engine::new(rx_cfg, rx_port);
    let srv = tokio::spawn(rx_engine.clone().serve(listener));

    let qr_uri = rx_engine.qr_pairing_info().to_uri();
    let parsed = QrPairingInfo::from_uri(&qr_uri).ok_or("QR URI round-trip failed")?;
    assert_eq!(parsed.port, rx_port);
    assert_eq!(parsed.name, "Xiaomi PC");

    let tx_cfg = Config::new("Xiaomi Phone", &src_dir);
    let (tx_engine, mut tx_events) = Engine::new(tx_cfg, 0);
    let peer_key = tx_engine
        .pair_from_qr(&qr_uri)
        .ok_or("pair_from_qr failed")?;

    let job = tx_engine.send_files("mi-1", &peer_key, &[src_file.to_string_lossy().into_owned()]);
    let mut sent = false;
    while let Ok(Some(ev)) = tokio::time::timeout(Duration::from_secs(5), tx_events.recv()).await {
        if ev["event"] == "send" && ev["state"] == "sent" {
            sent = true;
            break;
        }
        if ev["event"] == "send" && ev["state"] == "failed" {
            return Err(format!("xiaomi send failed: {ev}").into());
        }
    }
    job.await?;
    if !sent {
        return Err("xiaomi send did not complete".into());
    }

    let mut stored = false;
    while let Ok(Some(ev)) = tokio::time::timeout(Duration::from_secs(5), rx_events.recv()).await {
        if ev["event"] == "stored" {
            let names = ev["names"].as_array().ok_or("missing names")?;
            let got = std::fs::read(dst_dir.join(names[0].as_str().unwrap()))?;
            assert_eq!(got, payload);
            stored = true;
            break;
        }
    }
    srv.abort();
    if !stored {
        return Err("xiaomi receiver did not store file".into());
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    #[tokio::test]
    async fn loopback_selftest_passes() {
        super::run().await.expect("Xiaomi Share loopback selftest");
    }
}
