// SPDX-License-Identifier: GPL-2.0-only
//! Offline loopback self-test for `nekodrop-mta`.

use crate::engine::{Config, Engine};
use crate::protocol::brand_name;
use std::time::Duration;
use tokio::net::TcpListener;

pub async fn run() -> Result<(), Box<dyn std::error::Error>> {
    assert_eq!(brand_name(0x01), "OPPO");
    assert_eq!(brand_name(0x02), "vivo");
    assert_eq!(brand_name(0x03), "Xiaomi");

    let tmp = tempfile::tempdir()?;
    let src_dir = tmp.path().join("src");
    let dst_dir = tmp.path().join("dst");
    std::fs::create_dir_all(&src_dir)?;
    std::fs::create_dir_all(&dst_dir)?;
    let src_file = src_dir.join("mta-sample.bin");
    let payload: Vec<u8> = (0..80_000u32).map(|i| (i % 199) as u8).collect();
    std::fs::write(&src_file, &payload)?;

    let listener = TcpListener::bind(("127.0.0.1", 0)).await?;
    let rx_port = listener.local_addr()?.port();

    let mut rx_cfg = Config::new("MTA Receiver", &dst_dir);
    rx_cfg.take_all = true;
    let (rx_engine, mut rx_events) = Engine::new(rx_cfg, rx_port);
    let srv = tokio::spawn(rx_engine.clone().serve(listener));

    let tx_cfg = Config::new("MTA Sender", &src_dir);
    let (tx_engine, mut tx_events) = Engine::new(tx_cfg, 0);
    let peer_key = tx_engine.register_peer("MTAPEER01", "MTA Receiver", 0x01, "127.0.0.1", rx_port);

    let job = tx_engine.send_files("mta-1", &peer_key, &[src_file.to_string_lossy().into_owned()]);
    let mut sent = false;
    while let Ok(Some(ev)) = tokio::time::timeout(Duration::from_secs(5), tx_events.recv()).await {
        if ev["event"] == "send" && ev["state"] == "sent" {
            sent = true;
            break;
        }
        if ev["event"] == "send" && ev["state"] == "failed" {
            return Err(format!("mta send failed: {ev}").into());
        }
    }
    job.await?;
    if !sent {
        return Err("mta send did not complete".into());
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
        return Err("mta receiver did not store file".into());
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    #[tokio::test]
    async fn loopback_selftest_passes() {
        super::run().await.expect("MTA loopback selftest");
    }
}
