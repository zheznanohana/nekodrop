// SPDX-License-Identifier: GPL-2.0-only
//! Authenticated loopback Bluetooth RFCOMM proxy client (`QuickShareBluetooth.cs`).
//!
//! Connects to `127.0.0.1:<bt_proxy_port>`, authenticates using `NEKODROP_QUICKSHARE_BT_TOKEN`,
//! and requests an RFCOMM tunnel to a peer's Bluetooth MAC address.

use std::io;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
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
    if bt_mac.len() > 32
        || !bt_mac
            .bytes()
            .all(|c| c.is_ascii_hexdigit() || matches!(c, b':' | b'-'))
        || token.is_empty()
        || !token.bytes().all(|c| c.is_ascii_hexdigit())
    {
        return Err(io::Error::new(
            io::ErrorKind::InvalidInput,
            "invalid proxy credentials",
        ));
    }
    let mut stream = TcpStream::connect(("127.0.0.1", port)).await?;
    stream
        .write_all(format!("CONNECT {bt_mac} {token}\n").as_bytes())
        .await?;
    if read_header(&mut stream).await? != b"OK" {
        return Err(io::Error::new(
            io::ErrorKind::PermissionDenied,
            "Bluetooth proxy rejected connection",
        ));
    }
    Ok(stream)
}

// Do not buffer beyond the newline: the first frame may already follow it.
async fn read_header(stream: &mut TcpStream) -> io::Result<Vec<u8>> {
    let mut bytes = Vec::new();
    while bytes.len() < 256 {
        match stream.read_u8().await? {
            b'\n' => return Ok(bytes),
            b'\r' => continue,
            byte => bytes.push(byte),
        }
    }
    Err(io::Error::new(
        io::ErrorKind::InvalidData,
        "invalid proxy header",
    ))
}

pub(crate) async fn accepts(stream: &mut TcpStream, token: &str) -> bool {
    if token.is_empty() {
        return false;
    }
    let Ok(bytes) = read_header(stream).await else {
        return false;
    };
    let Ok(header) = serde_json::from_slice::<serde_json::Value>(&bytes) else {
        return false;
    };
    header["token"].as_str() == Some(token)
}

#[cfg(test)]
mod tests {
    use super::*;
    use tokio::net::TcpListener;

    #[tokio::test]
    async fn desktop_proxy_framing_preserves_first_data_byte() {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let port = listener.local_addr().unwrap().port();
        let server = tokio::spawn(async move {
            let (mut conn, _) = listener.accept().await.unwrap();
            assert_eq!(
                read_header(&mut conn).await.unwrap(),
                b"CONNECT 00:11:22:33:44:55 abcd"
            );
            conn.write_all(b"OK\nx").await.unwrap();
            assert!(accepts(&mut conn, "abcd").await);
            assert_eq!(conn.read_u8().await.unwrap(), b'y');
            assert!(!accepts(&mut conn, "abcd").await);
        });
        let mut client = connect_rfcomm(port, "abcd", "00:11:22:33:44:55")
            .await
            .unwrap();
        assert_eq!(client.read_u8().await.unwrap(), b'x');
        client
            .write_all(b"{\"token\":\"abcd\"}\ny{\"token\":\"wrong\"}\n")
            .await
            .unwrap();
        server.await.unwrap();
    }
}
