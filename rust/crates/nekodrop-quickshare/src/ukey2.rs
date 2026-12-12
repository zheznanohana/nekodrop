// SPDX-License-Identifier: GPL-2.0-only
//! UKEY2 P-256 ECDH handshake + SHA-512 commitment verification + HKDF-SHA256
//! authenticated `SecureChannel` for Quick Share.

use ring::{
    aead::{Aad, LessSafeKey, Nonce, UnboundKey, AES_256_GCM},
    agreement::{self, EphemeralPrivateKey, UnparsedPublicKey, ECDH_P256},
    hkdf,
    rand::{SecureRandom, SystemRandom},
};
use sha2::{Digest, Sha512};
use std::io;
use tokio::io::{AsyncRead, AsyncReadExt, AsyncWrite, AsyncWriteExt};

pub const MAX_FRAME_BYTES: usize = 1024 * 1024; // 1 MiB
const MSG_CLIENT_INIT: u8 = 1;
const MSG_SERVER_INIT: u8 = 2;
const MSG_CLIENT_FINISH: u8 = 3;

struct KeyLen32;
impl hkdf::KeyType for KeyLen32 {
    fn len(&self) -> usize {
        32
    }
}

pub struct SecureChannel {
    tx_key: LessSafeKey,
    rx_key: LessSafeKey,
    tx_seq: u64,
    rx_seq: u64,
    pub auth_pin: String,
}

impl SecureChannel {
    fn nonce_for(seq: u64) -> Nonce {
        let mut n = [0u8; 12];
        n[4..12].copy_from_slice(&seq.to_be_bytes());
        Nonce::assume_unique_for_key(n)
    }

    fn derive(
        private: EphemeralPrivateKey,
        peer_pub: &[u8],
        client_init_bytes: &[u8],
        server_init_bytes: &[u8],
        is_client: bool,
    ) -> io::Result<Self> {
        let peer_key = UnparsedPublicKey::new(&ECDH_P256, peer_pub);
        let derived = agreement::agree_ephemeral(private, &peer_key, |shared| {
            let mut transcript = Vec::with_capacity(client_init_bytes.len() + server_init_bytes.len());
            transcript.extend_from_slice(client_init_bytes);
            transcript.extend_from_slice(server_init_bytes);

            let salt = hkdf::Salt::new(hkdf::HKDF_SHA256, b"UKEY2 v1 next");
            let prk = salt.extract(shared);
            let mut c2s = [0u8; 32];
            let mut s2c = [0u8; 32];
            let mut auth = [0u8; 32];
            prk.expand(&[b"client", &transcript], KeyLen32)
                .map_err(|_| io::Error::other("hkdf client"))?
                .fill(&mut c2s)
                .map_err(|_| io::Error::other("hkdf client fill"))?;
            prk.expand(&[b"server", &transcript], KeyLen32)
                .map_err(|_| io::Error::other("hkdf server"))?
                .fill(&mut s2c)
                .map_err(|_| io::Error::other("hkdf server fill"))?;
            prk.expand(&[b"auth", &transcript], KeyLen32)
                .map_err(|_| io::Error::other("hkdf auth"))?
                .fill(&mut auth)
                .map_err(|_| io::Error::other("hkdf auth fill"))?;

            let pin_num = u32::from_be_bytes([auth[0], auth[1], auth[2], auth[3]]) % 10_000;
            let auth_pin = format!("{pin_num:04}");
            let (tx_raw, rx_raw) = if is_client { (c2s, s2c) } else { (s2c, c2s) };
            let tx_key = LessSafeKey::new(
                UnboundKey::new(&AES_256_GCM, &tx_raw)
                    .map_err(|_| io::Error::other("tx key"))?,
            );
            let rx_key = LessSafeKey::new(
                UnboundKey::new(&AES_256_GCM, &rx_raw)
                    .map_err(|_| io::Error::other("rx key"))?,
            );
            Ok::<_, io::Error>(SecureChannel {
                tx_key,
                rx_key,
                tx_seq: 0,
                rx_seq: 0,
                auth_pin,
            })
        })
        .map_err(|_| io::Error::new(io::ErrorKind::InvalidData, "UKEY2 ECDH agreement failed"))??;
        Ok(derived)
    }

    pub async fn write_frame<W: AsyncWrite + Unpin>(
        &mut self,
        w: &mut W,
        plaintext: &[u8],
    ) -> io::Result<()> {
        if plaintext.len() > MAX_FRAME_BYTES {
            return Err(io::Error::new(io::ErrorKind::InvalidData, "frame too large"));
        }
        let seq = self.tx_seq;
        self.tx_seq = self
            .tx_seq
            .checked_add(1)
            .ok_or_else(|| io::Error::other("tx seq overflow"))?;
        let mut buf = plaintext.to_vec();
        self.tx_key
            .seal_in_place_append_tag(Self::nonce_for(seq), Aad::empty(), &mut buf)
            .map_err(|_| io::Error::other("AES-GCM seal failed"))?;
        write_len_prefixed(w, &buf).await
    }

    pub async fn read_frame<R: AsyncRead + Unpin>(&mut self, r: &mut R) -> io::Result<Vec<u8>> {
        let mut ct = read_len_prefixed(r, MAX_FRAME_BYTES + 32).await?;
        let seq = self.rx_seq;
        self.rx_seq = self
            .rx_seq
            .checked_add(1)
            .ok_or_else(|| io::Error::other("rx seq overflow"))?;
        let pt = self
            .rx_key
            .open_in_place(Self::nonce_for(seq), Aad::empty(), &mut ct)
            .map_err(|_| io::Error::new(io::ErrorKind::InvalidData, "AES-GCM open failed"))?;
        Ok(pt.to_vec())
    }
}

pub async fn write_len_prefixed<W: AsyncWrite + Unpin>(w: &mut W, data: &[u8]) -> io::Result<()> {
    let len = data.len() as u32;
    w.write_all(&len.to_be_bytes()).await?;
    w.write_all(data).await?;
    w.flush().await
}

pub async fn read_len_prefixed<R: AsyncRead + Unpin>(
    r: &mut R,
    max_len: usize,
) -> io::Result<Vec<u8>> {
    let mut hdr = [0u8; 4];
    r.read_exact(&mut hdr).await?;
    let len = u32::from_be_bytes(hdr) as usize;
    if len == 0 || len > max_len {
        return Err(io::Error::new(
            io::ErrorKind::InvalidData,
            format!("invalid frame length {len}"),
        ));
    }
    let mut buf = vec![0u8; len];
    r.read_exact(&mut buf).await?;
    Ok(buf)
}

/// Runs the client side of the UKEY2 P-256 handshake (ClientInit -> ServerInit -> ClientFinish).
pub async fn client_handshake<S: AsyncRead + AsyncWrite + Unpin>(
    stream: &mut S,
) -> io::Result<SecureChannel> {
    let rng = SystemRandom::new();
    let private = EphemeralPrivateKey::generate(&ECDH_P256, &rng)
        .map_err(|_| io::Error::other("P-256 keygen failed"))?;
    let pub_key = private
        .compute_public_key()
        .map_err(|_| io::Error::other("P-256 pubkey failed"))?;
    let mut client_nonce = [0u8; 32];
    rng.fill(&mut client_nonce)
        .map_err(|_| io::Error::other("rng failed"))?;

    // ClientFinish payload (committed via SHA-512 in ClientInit)
    let mut client_finish = Vec::with_capacity(1 + pub_key.as_ref().len());
    client_finish.push(MSG_CLIENT_FINISH);
    client_finish.extend_from_slice(pub_key.as_ref());
    let commitment = Sha512::digest(&client_finish);

    let mut client_init = Vec::with_capacity(1 + 32 + 64);
    client_init.push(MSG_CLIENT_INIT);
    client_init.extend_from_slice(&client_nonce);
    client_init.extend_from_slice(&commitment);
    write_len_prefixed(stream, &client_init).await?;

    let server_init = read_len_prefixed(stream, 4096).await?;
    if server_init.len() < 1 + 32 + 65 || server_init[0] != MSG_SERVER_INIT {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "invalid UKEY2 ServerInit"));
    }
    let server_pub = &server_init[33..];

    write_len_prefixed(stream, &client_finish).await?;
    SecureChannel::derive(private, server_pub, &client_init, &server_init, true)
}

/// Runs the server side of the UKEY2 P-256 handshake (ClientInit -> ServerInit -> ClientFinish).
pub async fn server_handshake<S: AsyncRead + AsyncWrite + Unpin>(
    stream: &mut S,
) -> io::Result<SecureChannel> {
    let client_init = read_len_prefixed(stream, 4096).await?;
    if client_init.len() != 1 + 32 + 64 || client_init[0] != MSG_CLIENT_INIT {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "invalid UKEY2 ClientInit"));
    }
    let expected_commitment = &client_init[33..97];

    let rng = SystemRandom::new();
    let private = EphemeralPrivateKey::generate(&ECDH_P256, &rng)
        .map_err(|_| io::Error::other("P-256 keygen failed"))?;
    let pub_key = private
        .compute_public_key()
        .map_err(|_| io::Error::other("P-256 pubkey failed"))?;
    let mut server_nonce = [0u8; 32];
    rng.fill(&mut server_nonce)
        .map_err(|_| io::Error::other("rng failed"))?;

    let mut server_init = Vec::with_capacity(1 + 32 + pub_key.as_ref().len());
    server_init.push(MSG_SERVER_INIT);
    server_init.extend_from_slice(&server_nonce);
    server_init.extend_from_slice(pub_key.as_ref());
    write_len_prefixed(stream, &server_init).await?;

    let client_finish = read_len_prefixed(stream, 4096).await?;
    if client_finish.len() < 1 + 65 || client_finish[0] != MSG_CLIENT_FINISH {
        return Err(io::Error::new(io::ErrorKind::InvalidData, "invalid UKEY2 ClientFinish"));
    }
    let actual_commitment = Sha512::digest(&client_finish);
    if &actual_commitment[..] != expected_commitment {
        return Err(io::Error::new(
            io::ErrorKind::InvalidData,
            "UKEY2 commitment mismatch",
        ));
    }
    let client_pub = &client_finish[1..];
    SecureChannel::derive(private, client_pub, &client_init, &server_init, false)
}
