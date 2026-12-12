// SPDX-License-Identifier: GPL-2.0-only
//! Offline loopback self-test for `nekodrop-huaweishare`.

use crate::coap::{self, DiscoveryPayload};
use crate::engine::{Config, Engine};
use std::net::{IpAddr, Ipv4Addr};
use std::time::Duration;

pub async fn run() -> Result<(), Box<dyn std::error::Error>> {
    // 1. CoAP advertisement round-trip & subnet filtering
    let pkt = coap::encode_advertisement(
        42,
        &DiscoveryPayload {
            id: "AAAAAAAAAAAA".into(),
            name: "Huawei Mate 70".into(),
            brand: "Huawei".into(),
            kind: "phone".into(),
            host: "192.168.50.20".into(),
            port: 38790,
            pubkey_b64: String::new(),
        },
    )?;
    let decoded = coap::decode_advertisement(
        &pkt,
        Ipv4Addr::new(192, 168, 50, 20),
        Ipv4Addr::new(192, 168, 50, 10),
        24,
        "BBBBBBBBBBBB",
    )
    .ok_or("CoAP decode failed")?;
    assert_eq!(decoded.host, "192.168.50.20");
    assert_eq!(decoded.port, 38790);
    // Reject cross-subnet spoof
    assert!(coap::decode_advertisement(
        &pkt,
        Ipv4Addr::new(10, 0, 0, 5),
        Ipv4Addr::new(192, 168, 50, 10),
        24,
        "BBBBBBBBBBBB",
    )
    .is_none());

    // 2. Full encrypted DFile loopback transfer (sender -> receiver)
    let tmp = tempfile::tempdir()?;
    let src_dir = tmp.path().join("src");
    let dst_dir = tmp.path().join("dst");
    std::fs::create_dir_all(&src_dir)?;
    std::fs::create_dir_all(&dst_dir)?;
    let src_file = src_dir.join("hello-huawei.txt");
    let content = b"Hello from Rust Huawei Share loopback selftest!";
    std::fs::write(&src_file, content)?;

    let listener = Engine::bind_listener(IpAddr::V4(Ipv4Addr::LOCALHOST), Some(0)).await?;
    let rx_port = listener.local_addr()?.port();

    let mut rx_cfg = Config::new("Receiver PC", &dst_dir, Ipv4Addr::LOCALHOST, 8);
    rx_cfg.take_all = true;
    let (rx_engine, mut rx_events) = Engine::new(rx_cfg, rx_port);
    let srv = tokio::spawn(rx_engine.clone().serve(listener));

    let tx_cfg = Config::new("Sender PC", &src_dir, Ipv4Addr::LOCALHOST, 8);
    let (tx_engine, mut tx_events) = Engine::new(tx_cfg, 0);
    let peer_key = tx_engine.register_peer_for_test("RXPEER123456", "Receiver PC", "127.0.0.1", rx_port);

    let send_job = tx_engine.send_files(
        "job-1",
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
            return Err(format!("send failed: {ev}").into());
        }
    }
    send_job.await?;
    if !sent_ok {
        return Err("did not receive send=sent event".into());
    }

    let mut stored_ok = false;
    while let Ok(Some(ev)) = tokio::time::timeout(Duration::from_secs(5), rx_events.recv()).await {
        if ev["event"] == "stored" {
            let names = ev["names"].as_array().ok_or("missing names")?;
            assert_eq!(names.len(), 1);
            let received = std::fs::read(dst_dir.join(names[0].as_str().unwrap()))?;
            assert_eq!(received.as_slice(), content);
            stored_ok = true;
            break;
        }
    }
    srv.abort();
    if !stored_ok {
        return Err("did not receive stored event".into());
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    #[tokio::test]
    async fn loopback_selftest_passes() {
        super::run().await.expect("Huawei Share loopback selftest");
    }
}
