// SPDX-License-Identifier: GPL-2.0-only
//! P-256 ECDH + HKDF-SHA256 + AES-256-GCM authenticated session cipher for Huawei Share.

use ring::{
    aead::{Aad, LessSafeKey, Nonce, UnboundKey, AES_256_GCM},
    agreement::{self, EphemeralPrivateKey, UnparsedPublicKey, ECDH_P256},
    hkdf,
    rand::{SecureRandom, SystemRandom},
};

const INFO_TX_INIT: &[u8] = b"nekodrop-huaweishare-init-tx-v1";
const INFO_TX_RESP: &[u8] = b"nekodrop-huaweishare-resp-tx-v1";

pub struct EphemeralKeyPair {
    private: EphemeralPrivateKey,
    pub public_bytes: Vec<u8>,
}

impl EphemeralKeyPair {
    pub fn generate() -> Result<Self, String> {
        let rng = SystemRandom::new();
        let private = EphemeralPrivateKey::generate(&ECDH_P256, &rng)
            .map_err(|_| "P-256 key generation failed".to_string())?;
        let public = private
            .compute_public_key()
            .map_err(|_| "P-256 public key compute failed".to_string())?;
        Ok(Self {
            private,
            public_bytes: public.as_ref().to_vec(),
        })
    }

    pub fn derive_session(
        self,
        peer_public: &[u8],
        salt: &[u8],
        is_initiator: bool,
    ) -> Result<SessionCipher, String> {
        let peer_key = UnparsedPublicKey::new(&ECDH_P256, peer_public);
        agreement::agree_ephemeral(self.private, &peer_key, |shared| {
            let s = hkdf::Salt::new(hkdf::HKDF_SHA256, salt);
            let prk = s.extract(shared);
            let mut k_init = [0u8; 32];
            let mut k_resp = [0u8; 32];
            prk.expand(&[INFO_TX_INIT], KeyLen32)
                .map_err(|_| "hkdf init failed".to_string())?
                .fill(&mut k_init)
                .map_err(|_| "hkdf init fill failed".to_string())?;
            prk.expand(&[INFO_TX_RESP], KeyLen32)
                .map_err(|_| "hkdf resp failed".to_string())?
                .fill(&mut k_resp)
                .map_err(|_| "hkdf resp fill failed".to_string())?;
            let (tx_raw, rx_raw) = if is_initiator {
                (k_init, k_resp)
            } else {
                (k_resp, k_init)
            };
            let tx_key = LessSafeKey::new(
                UnboundKey::new(&AES_256_GCM, &tx_raw)
                    .map_err(|_| "aes tx key init failed".to_string())?,
            );
            let rx_key = LessSafeKey::new(
                UnboundKey::new(&AES_256_GCM, &rx_raw)
                    .map_err(|_| "aes rx key init failed".to_string())?,
            );
            Ok(SessionCipher {
                tx_key,
                rx_key,
                tx_seq: 0,
                rx_seq: 0,
            })
        })
        .map_err(|_| "ECDH agreement failed".to_string())?
    }
}

struct KeyLen32;
impl hkdf::KeyType for KeyLen32 {
    fn len(&self) -> usize {
        32
    }
}

pub fn random_bytes<const N: usize>() -> Result<[u8; N], String> {
    let rng = SystemRandom::new();
    let mut buf = [0u8; N];
    rng.fill(&mut buf)
        .map_err(|_| "CSPRNG fill failed".to_string())?;
    Ok(buf)
}

pub struct SessionCipher {
    tx_key: LessSafeKey,
    rx_key: LessSafeKey,
    tx_seq: u64,
    rx_seq: u64,
}

impl SessionCipher {
    fn nonce_for(seq: u64) -> Nonce {
        let mut n = [0u8; 12];
        n[4..12].copy_from_slice(&seq.to_be_bytes());
        Nonce::assume_unique_for_key(n)
    }

    pub fn encrypt(&mut self, plaintext: &[u8]) -> Result<Vec<u8>, String> {
        let seq = self.tx_seq;
        self.tx_seq = self
            .tx_seq
            .checked_add(1)
            .ok_or_else(|| "tx sequence overflow".to_string())?;
        let mut buf = plaintext.to_vec();
        self.tx_key
            .seal_in_place_append_tag(Self::nonce_for(seq), Aad::empty(), &mut buf)
            .map_err(|_| "AES-GCM encrypt failed".to_string())?;
        Ok(buf)
    }

    pub fn decrypt(&mut self, ciphertext: &[u8]) -> Result<Vec<u8>, String> {
        let seq = self.rx_seq;
        self.rx_seq = self
            .rx_seq
            .checked_add(1)
            .ok_or_else(|| "rx sequence overflow".to_string())?;
        let mut buf = ciphertext.to_vec();
        let plain = self
            .rx_key
            .open_in_place(Self::nonce_for(seq), Aad::empty(), &mut buf)
            .map_err(|_| "AES-GCM decrypt/auth failed".to_string())?;
        Ok(plain.to_vec())
    }
}
