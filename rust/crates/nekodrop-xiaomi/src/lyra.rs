// SPDX-License-Identifier: GPL-2.0-only
//! Xiaomi Lyra QR-pairing codec, P-256 + HKDF-SHA256 + AES-256-GCM session crypto,
//! and bounded length-prefixed framing.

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

pub const FRAME_AUTH: u8 = 0x01;
pub const FRAME_CTRL: u8 = 0x02;
pub const FRAME_DATA: u8 = 0x03;

/// QR-code pairing payload for Xiaomi Share / MiExpress.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct QrPairingInfo {
    pub id: String,
    pub name: String,
    pub host: String,
    pub port: u16,
    pub token: String,
}

impl QrPairingInfo {
    pub fn to_uri(&self) -> String {
        format!(
            "miexpress://pair?id={}&host={}&port={}&token={}&name={}",
            self.id,
            self.host,
            self.port,
            self.token,
            percent_encode(&self.name)
        )
    }

    pub fn from_uri(uri: &str) -> Option<Self> {
        let query = uri
            .strip_prefix("miexpress://pair?")
            .or_else(|| uri.strip_prefix("lyra://pair?"))?;
        let mut id = String::new();
        let mut host = String::new();
        let mut port = 0u16;
        let mut token = String::new();
        let mut name = String::new();
        for pair in query.split('&') {
            let Some((k, v)) = pair.split_once('=') else {
                continue;
            };
            match k {
                "id" => id = v.to_string(),
                "host" => host = v.to_string(),
                "port" => port = v.parse().ok()?,
                "token" => token = v.to_string(),
                "name" => name = percent_decode(v),
                _ => {}
            }
        }
        if id.is_empty() || host.is_empty() || port == 0 || token.is_empty() {
            return None;
        }
        Some(Self {
            id,
            name: clean_name(&name),
            host,
            port,
            token,
        })
    }
}

fn percent_encode(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for b in s.bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~') {
            out.push(b as char);
        } else {
            out.push_str(&format!("%{b:02X}"));
        }
    }
    out
}

fn percent_decode(s: &str) -> String {
    let bytes = s.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0usize;
    while i < bytes.len() {
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            if let Ok(hex_str) = std::str::from_utf8(&bytes[i + 1..i + 3]) {
                if let Ok(v) = u8::from_str_radix(hex_str, 16) {
                    out.push(v);
                    i += 3;
                    continue;
                }
            }
        }
        out.push(bytes[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}

pub fn clean_name(raw: &str) -> String {
    let s: String = raw
        .chars()
        .filter(|c| !c.is_control())
        .take(90)
        .collect::<String>()
        .trim()
        .to_string();
    if s.is_empty() {
        "Xiaomi".into()
    } else {
        s
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct AuthHello {
    pub id: String,
    pub name: String,
    pub token: String,
    pub pubkey_b64: String,
    pub salt_b64: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct FileItem {
    pub name: String,
    pub size: u64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "type", rename_all = "camelCase")]
pub enum LyraControl {
    Offer { files: Vec<FileItem>, total: u64 },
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
    ) -> io::Result<LyraCipher> {
        let peer_key = UnparsedPublicKey::new(&ECDH_P256, peer_pub);
        agreement::agree_ephemeral(self.private, &peer_key, |shared| {
            let s = hkdf::Salt::new(hkdf::HKDF_SHA256, salt);
            let prk = s.extract(shared);
            let mut k_tx = [0u8; 32];
            let mut k_rx = [0u8; 32];
            prk.expand(&[b"nekodrop-lyra-init-v1"], KeyLen32)
                .map_err(|_| io::Error::other("hkdf init"))?
                .fill(&mut k_tx)
                .map_err(|_| io::Error::other("hkdf init fill"))?;
            prk.expand(&[b"nekodrop-lyra-resp-v1"], KeyLen32)
                .map_err(|_| io::Error::other("hkdf resp"))?
                .fill(&mut k_rx)
                .map_err(|_| io::Error::other("hkdf resp fill"))?;
            let (tx_raw, rx_raw) = if is_initiator {
                (k_tx, k_rx)
            } else {
                (k_rx, k_tx)
            };
            Ok::<_, io::Error>(LyraCipher {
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
        .map_err(|_| io::Error::new(io::ErrorKind::InvalidData, "Lyra ECDH failed"))?
    }
}

pub fn random_bytes<const N: usize>() -> io::Result<[u8; N]> {
    let mut buf = [0u8; N];
    SystemRandom::new()
        .fill(&mut buf)
        .map_err(|_| io::Error::other("rng failed"))?;
    Ok(buf)
}

pub struct LyraCipher {
    tx: LessSafeKey,
    rx: LessSafeKey,
    tx_seq: u64,
    rx_seq: u64,
}

impl LyraCipher {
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
    c: &mut LyraCipher,
    kind: u8,
    plain: &[u8],
) -> io::Result<()> {
    let ct = c.encrypt(plain)?;
    write_raw(w, kind, &ct).await
}

pub async fn read_enc<R: AsyncRead + Unpin>(
    r: &mut R,
    c: &mut LyraCipher,
) -> io::Result<(u8, Vec<u8>)> {
    let (kind, ct) = read_raw(r).await?;
    let pt = c.decrypt(&ct)?;
    Ok((kind, pt))
}
