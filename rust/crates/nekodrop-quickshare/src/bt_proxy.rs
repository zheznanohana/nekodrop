// SPDX-License-Identifier: GPL-2.0-only
//! Authenticated loopback Bluetooth RFCOMM proxy client (`QuickShareBluetooth.cs`).
//!
//! Connects to `127.0.0.1:<bt_proxy_port>`, authenticates using `NEKODROP_QUICKSHARE_BT_TOKEN`,
//! and requests an RFCOMM tunnel to a peer's Bluetooth MAC address.

use std::io;
use tokio::io::{AsyncBufReadExt, AsyncWriteExt, BufReader};
use tokio::net::TcpStream;

/// Opens an authenticated loopback connection to `QuickShareBluetooth.cs` and asks it
/// to dial the given Bluetooth MAC address.
pub async fn connect_rfcomm(port: u16, token: &str, bt_mac: &str) -> io::Result<TcpStream> {
    if port == 0 || bt_mac.trim().is_empty() {
        return Err(io::Error::new(
            io::ErrorKind::InvalidInput,
            "bt proxy port or MAC missing",
        ));
    }
    let stream = TcpStream::connect(("127.0.0.1", port)).await?;
    let mut reader = BufReader::new(stream);
    let handshake = serde_json::json!({
        "op": "connect",
        "token": token,
        "mac": bt_mac,
    });
    let mut line = handshake.to_string();
    line.push('\n');
    reader.get_mut().write_all(line.as_bytes()).await?;
    reader.get_mut().flush().await?;

    let mut reply = String::new();
    let n = reader.read_line(&mut reply).await?;
    if n == 0 {
        return Err(io::Error::new(
            io::ErrorKind::UnexpectedEof,
            "bt proxy closed before reply",
        ));
    }
    let val: serde_json::Value = serde_json::from_str(reply.trim())
        .map_err(|e| io::Error::new(io::ErrorKind::InvalidData, e))?;
    if val.get("ok").and_then(|v| v.as_bool()) != Some(true) {
        let err = val
            .get("error")
            .and_then(|v| v.as_str())
            .unwrap_or("bt proxy rejected connection");
        return Err(io::Error::new(io::ErrorKind::PermissionDenied, err));
    }
    Ok(reader.into_inner())
}
