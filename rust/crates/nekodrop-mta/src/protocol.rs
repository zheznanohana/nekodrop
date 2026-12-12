// SPDX-License-Identifier: GPL-2.0-only
//! MTA brand/model classification, P-256 + AES-256-GCM session crypto, and bounded
//! TCP frame codec.

use ring::{
    aead::{Aad, LessSafeKey, Nonce, UnboundKey, AES_256_GCM},
    agreement::{self, EphemeralPrivateKey, UnparsedPublicKey, ECDH_P256},
    hkdf,
    rand::{SecureRandom, SystemRandom},
};
use serde::{Deserialize, Serialize};
use std::io;
use tokio::io::{AsyncRead, AsyncReadExt, AsyncWrite, AsyncWriteExt};

pub const MAX_FRAME_BYTES: usize = 256 * 1024;
pub const CHUNK_BYTES: usize = 64 * 1024;
pub const MAX_FILES: usize = 512;

pub const FRAME_HELLO: u8 = 0x01;
pub const FRAME_CTRL: u8 = 0x02;
pub const FRAME_DATA: u8 = 0x03;

/// Maps an MTA vendor code (`0x01`..`0x14`) to its display brand name.
pub fn brand_name(vendor_code: u8) -> &'static str {
    match vendor_code {
        0x01 => "OPPO",
        0x02 => "vivo",
        0x03 => "Xiaomi",
        0x04 => "Realme",
        0x05 => "OnePlus",
        0x06 => "Meizu",
        0x07 => "Samsung",
        0x08 => "BlackShark",
        0x09 => "ZTE",
        0x0A => "ASUS",
        0x0B => "Lenovo",
        _ => "MTA",
    }
}

pub fn clean_device_name(raw: &str) -> String {
    let s: String = raw
        .chars()
        .filter(|c| !c.is_control())
        .take(90)
        .collect::<String>()
        .trim()
        .to_string();
    if s.is_empty() {
        "MTA Device".into()
    } else {
        s
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct DiscoveryBeacon {
    pub id: String,
    pub name: String,
    pub vendor: u8,
    pub host: String,
    pub port: u16,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct HelloFrame {
    pub id: String,
    pub name: String,
    pub vendor: u8,
    pub pubkey_b64: String,
    pub salt_b64: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct FileDesc {
    pub name: String,
    pub size: u64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "type", rename_all = "camelCase")]
pub enum ControlFrame {
    Offer { files: Vec<FileDesc>, total: u64 },
    Answer { accept: bool },
    FileStart { index: usize, name: String, size: u64 },
    FileEnd { index: usize },
    Done,
    Cancel { reason: String },
}

struct KeyLen32;
impl hkdf::KeyType for KeyLen32 {
    fn len(&self) -> usize {
        32
    }
}

pub struct EphemeralKey {
    private: EphemeralPrivateKey,
    pub public_bytes: Vec<u8>,
}

impl EphemeralKey {
    pub fn generate() -> io::Result<Self> {
        let rng = SystemRandom::new();
        let private = EphemeralPrivateKey::generate(&ECDH_P256, &rng)
            .map_err(|_| io::Error::other("P-256 keygen failed"))?;
        let public = private
            .compute_public_key()
            .map_err(|_| io::Error::other("P-256 pubkey failed"))?;
        Ok(Self {
            private,
            public_bytes: public.as_ref().to_vec(),
        })
    }

    pub fn agree(
        self,
        peer_pub: &[u8],
        salt: &[u8],
        is_initiator: bool,
    ) -> io::Result<SessionCipher> {
        let peer_key = UnparsedPublicKey::new(&ECDH_P256, peer_pub);
        agreement::agree_ephemeral(self.private, &peer_key, |shared| {
            let s = hkdf::Salt::new(hkdf::HKDF_SHA256, salt);
            let prk = s.extract(shared);
            let mut k_tx = [0u8; 32];
            let mut k_rx = [0u8; 32];
            prk.expand(&[b"nekodrop-mta-init-v1"], KeyLen32)
                .map_err(|_| io::Error::other("hkdf init"))?
                .fill(&mut k_tx)
                .map_err(|_| io::Error::other("hkdf init fill"))?;
            prk.expand(&[b"nekodrop-mta-resp-v1"], KeyLen32)
                .map_err(|_| io::Error::other("hkdf resp"))?
                .fill(&mut k_rx)
                .map_err(|_| io::Error::other("hkdf resp fill"))?;
            let (tx_raw, rx_raw) = if is_initiator {
                (k_tx, k_rx)
            } else {
                (k_rx, k_tx)
            };
            Ok::<_, io::Error>(SessionCipher {
                tx: LessSafeKey::new(
                    UnboundKey::new(&AES_256_GCM, &tx_raw)
                        .map_err(|_| io::Error::other("tx key"))?,
                ),
                rx: LessSafeKey::new(
                    UnboundKey::new(&AES_256_GCM, &rx_raw)
                        .map_err(|_| io::Error::other("rx key"))?,
                ),
                tx_seq: 0,
                rx_seq: 0,
            })
        })
        .map_err(|_| io::Error::new(io::ErrorKind::InvalidData, "MTA ECDH failed"))?
    }
}

pub fn random_salt() -> io::Result<[u8; 16]> {
    let mut salt = [0u8; 16];
    SystemRandom::new()
        .fill(&mut salt)
        .map_err(|_| io::Error::other("rng failed"))?;
    Ok(salt)
}

pub struct SessionCipher {
    tx: LessSafeKey,
    rx: LessSafeKey,
    tx_seq: u64,
    rx_seq: u64,
}

impl SessionCipher {
    fn nonce(seq: u64) -> Nonce {
        let mut n = [0u8; 12];
        n[4..12].copy_from_slice(&seq.to_be_bytes());
        Nonce::assume_unique_for_key(n)
    }

    pub fn encrypt(&mut self, plain: &[u8]) -> io::Result<Vec<u8>> {
        let seq = self.tx_seq;
        self.tx_seq = self
            .tx_seq
            .checked_add(1)
            .ok_or_else(|| io::Error::other("tx seq overflow"))?;
        let mut buf = plain.to_vec();
        self.tx
            .seal_in_place_append_tag(Self::nonce(seq), Aad::empty(), &mut buf)
            .map_err(|_| io::Error::other("encrypt failed"))?;
        Ok(buf)
    }

    pub fn decrypt(&mut self, cipher: &[u8]) -> io::Result<Vec<u8>> {
        let seq = self.rx_seq;
        self.rx_seq = self
            .rx_seq
            .checked_add(1)
            .ok_or_else(|| io::Error::other("rx seq overflow"))?;
        let mut buf = cipher.to_vec();
        let pt = self
            .rx
            .open_in_place(Self::nonce(seq), Aad::empty(), &mut buf)
            .map_err(|_| io::Error::new(io::ErrorKind::InvalidData, "decrypt failed"))?;
        Ok(pt.to_vec())
    }
}

pub async fn write_raw<W: AsyncWrite + Unpin>(w: &mut W, kind: u8, data: &[u8]) -> io::Result<()> {
    if data.len() > MAX_FRAME_BYTES {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "frame too large"));
    }
    let len = (1 + data.len()) as u32;
    w.write_all(&len.to_be_bytes()).await?;
    w.write_all(&[kind]).await?;
    w.write_all(data).await?;
    w.flush().await
}

pub async fn read_raw<R: AsyncRead + Unpin>(r: &mut R) -> io::Result<(u8, Vec<u8>)> {
    let mut hdr = [0u8; 4];
    r.read_exact(&mut hdr).await?;
    let len = u32::from_be_bytes(hdr) as usize;
    if len == 0 || len > MAX_FRAME_BYTES + 1 {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "bad frame len"));
    }
    let mut buf = vec![0u8; len];
    r.read_exact(&mut buf).await?;
    Ok((buf[0], buf[1..].to_vec()))
}

pub async fn write_enc<W: AsyncWrite + Unpin>(
    w: &mut W,
    c: &mut SessionCipher,
    kind: u8,
    plain: &[u8],
) -> io::Result<()> {
    let ct = c.encrypt(plain)?;
    write_raw(w, kind, &ct).await
}

pub async fn read_enc<R: AsyncRead + Unpin>(
    r: &mut R,
    c: &mut SessionCipher,
) -> io::Result<(u8, Vec<u8>)> {
    let (kind, ct) = read_raw(r).await?;
    let pt = c.decrypt(&ct)?;
    Ok((kind, pt))
}
