// SPDX-License-Identifier: GPL-2.0-only
//! Bounded length-prefixed DFile session framing over TCP.

use crate::crypto::SessionCipher;
use serde::{Deserialize, Serialize};
use std::io;
use tokio::io::{AsyncRead, AsyncReadExt, AsyncWrite, AsyncWriteExt};

pub const MAX_FRAME_BYTES: usize = 256 * 1024;
pub const FILE_CHUNK_BYTES: usize = 64 * 1024;
pub const MAX_FILES: usize = 999;

pub const FRAME_HELLO: u8 = 0x01;
pub const FRAME_CONTROL: u8 = 0x02;
pub const FRAME_DATA: u8 = 0x03;

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct HelloMessage {
    pub id: String,
    pub name: String,
    pub brand: String,
    pub kind: String,
    pub pubkey_b64: String,
    pub salt_b64: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "type", rename_all = "camelCase")]
pub enum ControlMessage {
    Offer {
        files: Vec<OfferedFile>,
        total_size: u64,
    },
    Decision {
        accept: bool,
    },
    FileStart {
        index: usize,
        name: String,
        size: u64,
    },
    FileEnd {
        index: usize,
    },
    Done,
    Cancel {
        reason: String,
    },
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct OfferedFile {
    pub name: String,
    pub size: u64,
}

pub async fn write_raw_frame<W: AsyncWrite + Unpin>(
    w: &mut W,
    kind: u8,
    payload: &[u8],
) -> io::Result<()> {
    if payload.len() > MAX_FRAME_BYTES {
        return Err(io::Error::new(
            io::ErrorKind::InvalidData,
            "DFile frame exceeds maximum size",
        ));
    }
    let len = (1 + payload.len()) as u32;
    w.write_all(&len.to_be_bytes()).await?;
    w.write_all(&[kind]).await?;
    w.write_all(payload).await?;
    w.flush().await
}

pub async fn read_raw_frame<R: AsyncRead + Unpin>(r: &mut R) -> io::Result<(u8, Vec<u8>)> {
    let mut hdr = [0u8; 4];
    r.read_exact(&mut hdr).await?;
    let len = u32::from_be_bytes(hdr) as usize;
    if len == 0 || len > MAX_FRAME_BYTES + 1 {
        return Err(io::Error::new(
            io::ErrorKind::InvalidData,
            format!("invalid DFile frame length {len}"),
        ));
    }
    let mut buf = vec![0u8; len];
    r.read_exact(&mut buf).await?;
    let kind = buf[0];
    Ok((kind, buf[1..].to_vec()))
}

pub async fn write_encrypted_frame<W: AsyncWrite + Unpin>(
    w: &mut W,
    cipher: &mut SessionCipher,
    kind: u8,
    plaintext: &[u8],
) -> io::Result<()> {
    let ct = cipher.encrypt(plaintext).map_err(io::Error::other)?;
    write_raw_frame(w, kind, &ct).await
}

pub async fn read_encrypted_frame<R: AsyncRead + Unpin>(
    r: &mut R,
    cipher: &mut SessionCipher,
) -> io::Result<(u8, Vec<u8>)> {
    let (kind, ct) = read_raw_frame(r).await?;
    let pt = cipher
        .decrypt(&ct)
        .map_err(|e| io::Error::new(io::ErrorKind::InvalidData, e))?;
    Ok((kind, pt))
}
