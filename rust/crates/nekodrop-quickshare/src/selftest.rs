// SPDX-License-Identifier: GPL-2.0-only
//! Offline loopback self-test for `nekodrop-quickshare`:
//! mDNS endpoint info round-trip + UKEY2 P-256 handshake + Nearby Connections
//! Introduction/Accept/PayloadTransfer loopback file transfer.

use crate::engine::{Config, Engine};
use crate::mdns::{self, ShareTargetType};
use std::time::Duration;
use tokio::net::TcpListener;

pub async fn run() -> Result<(), Box<dyn std::error::Error>> {
    // 1. mDNS `n=` endpoint info encode/decode
    let encoded = mdns::encode_endpoint_info(ShareTargetType::Tablet, "Pixel Tablet");
    let (kind, name) = mdns::decode_endpoint_info(&encoded).ok_or("mDNS endpoint decode failed")?;
    assert_eq!(kind, ShareTargetType::Tablet);
    assert_eq!(name, "Pixel Tablet");
    assert_eq!(kind.model_label(), "Quick Share Tablet");

    // 2. Full UKEY2 + Nearby Connections loopback file transfer
    let tmp = tempfile::tempdir()?;
    let src_dir = tmp.path().join("src");
    let dst_dir = tmp.path().join("dst");
    std::fs::create_dir_all(&src_dir)?;
    std::fs::create_dir_all(&dst_dir)?;
    let src_file = src_dir.join("quickshare-test.bin");
    let payload: Vec<u8> = (0..100_000u32).map(|i| (i % 251) as u8).collect();
    std::fs::write(&src_file, &payload)?;

    let listener = TcpListener::bind(("127.0.0.1", 0)).await?;
    let rx_port = listener.local_addr()?.port();

    let mut rx_cfg = Config::new("Receiver", &dst_dir);
    rx_cfg.take_all = true;
    let (rx_engine, mut rx_events) = Engine::new(rx_cfg, rx_port);
    let srv = tokio::spawn(rx_engine.clone().serve(listener));

    let tx_cfg = Config::new("Sender", &src_dir);
    let (tx_engine, mut tx_events) = Engine::new(tx_cfg, 0);
    let peer_key = tx_engine.register_lan_peer(
        "ABCD",
        "Receiver",
        ShareTargetType::Phone,
        "127.0.0.1",
        rx_port,
    );

    let job = tx_engine.send_files(
        "qs-job-1",
        &peer_key,
        &[src_file.to_string_lossy().into_owned()],
    );

    let mut sent_ok = false;
    while let Ok(Some(ev)) = tokio::time::timeout(Duration::from_secs(5), tx_events.recv()).await {
        if ev["event"] == "send" && ev["state"] == "sent" {
            sent_ok = true;
            break;
        }
        if ev["event"] == "send" && ev["state"] == "failed" {
            return Err(format!("quickshare send failed: {ev}").into());
        }
    }
    job.await?;
    if !sent_ok {
        return Err("did not receive quickshare send=sent".into());
    }

    let mut stored_ok = false;
    while let Ok(Some(ev)) = tokio::time::timeout(Duration::from_secs(5), rx_events.recv()).await {
        if ev["event"] == "stored" {
            let names = ev["names"].as_array().ok_or("missing stored names")?;
            assert_eq!(names.len(), 1);
            let got = std::fs::read(dst_dir.join(names[0].as_str().unwrap()))?;
            assert_eq!(got, payload);
            stored_ok = true;
            break;
        }
    }
    srv.abort();
    if !stored_ok {
        return Err("did not receive quickshare stored event".into());
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    #[tokio::test]
    async fn loopback_selftest_passes() {
        super::run().await.expect("Quick Share loopback selftest");
    }
}
