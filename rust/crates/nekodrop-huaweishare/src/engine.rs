// SPDX-License-Identifier: GPL-2.0-only
//! Async Huawei Share engine: UDP 5684 CoAP discovery + TCP 38790-38819 encrypted DFile transfer.

use crate::coap::{self, DiscoveryPayload};
use crate::crypto::{random_bytes, EphemeralKeyPair};
use crate::dfile::{
    self, ControlMessage, HelloMessage, OfferedFile, FILE_CHUNK_BYTES, FRAME_CONTROL, FRAME_DATA,
    FRAME_HELLO, MAX_FILES,
};
use crate::{DEFAULT_DISCOVERY_PORT, DISCOVERY_MULTICAST, LISTEN_PORT_END, LISTEN_PORT_START};
use base64::Engine as _;
use nekodrop_transfer::{atomic::AtomicTempFile as AtomicFile, disk, names, progress::ProgressTracker, store};
use serde_json::{json, Value};
use std::collections::HashMap;
use std::io::Write;
use std::net::{IpAddr, Ipv4Addr, SocketAddr, SocketAddrV4};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use tokio::fs::File;
use tokio::io::AsyncReadExt;
use tokio::net::{TcpListener, TcpStream, UdpSocket};
use tokio::sync::{mpsc, oneshot};
use uuid::Uuid;

const PEER_TTL: Duration = Duration::from_secs(20);
const ANNOUNCE_INTERVAL: Duration = Duration::from_secs(3);
const APPROVE_TIMEOUT: Duration = Duration::from_secs(45);
const DISK_RESERVE_BYTES: u64 = 1024 * 1024 * 1024; // 1 GiB

#[derive(Debug, Clone)]
pub struct Config {
    pub name: String,
    pub folder: PathBuf,
    pub address: Ipv4Addr,
    pub prefix: u8,
    pub take_all: bool,
    pub discoverable: bool,
}

impl Config {
    pub fn new(name: impl Into<String>, folder: impl Into<PathBuf>, address: Ipv4Addr, prefix: u8) -> Self {
        Self {
            name: name.into(),
            folder: folder.into(),
            address,
            prefix,
            take_all: false,
            discoverable: true,
        }
    }
}

#[derive(Debug, Clone)]
struct PeerInfo {
    name: String,
    brand: String,
    kind: String,
    host: String,
    port: u16,
    last_seen: Instant,
}

struct State {
    config: Config,
    discovering: bool,
    peers: HashMap<String, PeerInfo>,
    shown: HashMap<String, String>,
    decisions: HashMap<String, oneshot::Sender<bool>>,
    active_cancels: HashMap<String, oneshot::Sender<()>>,
}

pub struct Engine {
    pub device_id: String,
    listen_port: u16,
    state: Mutex<State>,
    events: mpsc::UnboundedSender<Value>,
}

impl Engine {
    pub fn new(config: Config, listen_port: u16) -> (Arc<Self>, mpsc::UnboundedReceiver<Value>) {
        let (tx, rx) = mpsc::unbounded_channel();
        let device_id = Uuid::new_v4().simple().to_string()[..12].to_ascii_uppercase();
        let engine = Arc::new(Self {
            device_id,
            listen_port,
            state: Mutex::new(State {
                config,
                discovering: false,
                peers: HashMap::new(),
                shown: HashMap::new(),
                decisions: HashMap::new(),
                active_cancels: HashMap::new(),
            }),
            events: tx,
        });
        (engine, rx)
    }

    pub fn listen_port(&self) -> u16 {
        self.listen_port
    }

    fn emit(&self, event: &str, mut body: Value) {
        if let Some(obj) = body.as_object_mut() {
            obj.insert("event".into(), Value::String(event.into()));
            obj.insert("protocol".into(), Value::String("huawei".into()));
        }
        let _ = self.events.send(body);
    }

    pub fn configure(&self, cfg: Config) {
        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
        st.config = cfg;
    }

    pub fn look(&self, on: bool) {
        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
        st.discovering = on;
        self.publish_peers_locked(&mut st);
    }

    pub fn answer(&self, id: &str, accept: bool) {
        let key = id.strip_prefix("hr:").unwrap_or(id);
        let tx = {
            let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
            st.decisions.remove(key)
        };
        if let Some(tx) = tx {
            let _ = tx.send(accept);
        }
    }

    pub fn cancel(&self, id: &str) {
        let tx = {
            let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
            st.active_cancels.remove(id)
        };
        if let Some(tx) = tx {
            let _ = tx.send(());
        }
    }

    pub fn register_peer_for_test(&self, id: &str, name: &str, host: &str, port: u16) -> String {
        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
        let key = format!("hw:{id}");
        st.peers.insert(
            key.clone(),
            PeerInfo {
                name: coap::clean_peer_name(name),
                brand: "Huawei".into(),
                kind: "phone".into(),
                host: host.into(),
                port,
                last_seen: Instant::now(),
            },
        );
        self.publish_peers_locked(&mut st);
        key
    }

    fn publish_peers_locked(&self, st: &mut State) {
        let now = Instant::now();
        st.peers
            .retain(|_, p| now.saturating_duration_since(p.last_seen) <= PEER_TTL);
        let mut current: HashMap<String, PeerInfo> = HashMap::new();
        if st.discovering {
            for (k, p) in &st.peers {
                current.insert(k.clone(), p.clone());
            }
        }
        for (key, p) in &current {
            if st.shown.get(key).map(String::as_str) != Some(p.name.as_str()) {
                self.emit(
                    "peer",
                    json!({
                        "id": key,
                        "name": p.name,
                        "model": coap::model_label(&p.brand, &p.kind),
                    }),
                );
            }
        }
        let gone: Vec<String> = st
            .shown
            .keys()
            .filter(|k| !current.contains_key(*k))
            .cloned()
            .collect();
        for key in gone {
            self.emit("peer_gone", json!({ "id": key }));
        }
        st.shown = current.into_iter().map(|(k, p)| (k, p.name)).collect();
    }

    pub fn observe_datagram(&self, raw: &[u8], sender_ip: Ipv4Addr) {
        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
        let Some(p) = coap::decode_advertisement(
            raw,
            sender_ip,
            st.config.address,
            st.config.prefix,
            &self.device_id,
        ) else {
            return;
        };
        let key = format!("hw:{}", p.id);
        st.peers.insert(
            key,
            PeerInfo {
                name: coap::clean_peer_name(&p.name),
                brand: p.brand,
                kind: p.kind,
                host: p.host,
                port: p.port,
                last_seen: Instant::now(),
            },
        );
        self.publish_peers_locked(&mut st);
    }

    /// Binds a TCP listener inside the firewall-allowed Huawei Share port range (`38790-38819`),
    /// or on an explicit port (0 for ephemeral in tests).
    pub async fn bind_listener(bind_ip: IpAddr, preferred_port: Option<u16>) -> std::io::Result<TcpListener> {
        if let Some(p) = preferred_port {
            return TcpListener::bind(SocketAddr::new(bind_ip, p)).await;
        }
        for port in LISTEN_PORT_START..=LISTEN_PORT_END {
            if let Ok(l) = TcpListener::bind(SocketAddr::new(bind_ip, port)).await {
                return Ok(l);
            }
        }
        TcpListener::bind(SocketAddr::new(bind_ip, 0)).await
    }

    pub async fn serve(self: Arc<Self>, listener: TcpListener) {
        loop {
            let Ok((stream, _peer_addr)) = listener.accept().await else {
                break;
            };
            let me = self.clone();
            tokio::spawn(async move {
                me.handle_incoming(stream).await;
            });
        }
    }

    pub async fn run_discovery(self: Arc<Self>) {
        let (local_ip, prefix) = {
            let st = self.state.lock().unwrap_or_else(|e| e.into_inner());
            (st.config.address, st.config.prefix)
        };
        let Ok(sock) = open_discovery_socket(local_ip) else {
            return;
        };
        let mut buf = vec![0u8; coap::MAX_DATAGRAM_BYTES + 1];
        let mut msg_id: u16 = 1;
        let mut tick = tokio::time::interval(ANNOUNCE_INTERVAL);

        loop {
            tokio::select! {
                _ = tick.tick() => {
                    let (discoverable, name, host, port) = {
                        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
                        self.publish_peers_locked(&mut st);
                        (st.config.discoverable || st.discovering, st.config.name.clone(), st.config.address, self.listen_port)
                    };
                    if discoverable {
                        let payload = DiscoveryPayload {
                            id: self.device_id.clone(),
                            name,
                            brand: "NekoDrop".into(),
                            kind: "computer".into(),
                            host: host.to_string(),
                            port,
                            pubkey_b64: String::new(),
                        };
                        if let Ok(pkt) = coap::encode_advertisement(msg_id, &payload) {
                            msg_id = msg_id.wrapping_add(1);
                            let _ = sock.send_to(&pkt, SocketAddrV4::new(DISCOVERY_MULTICAST, DEFAULT_DISCOVERY_PORT)).await;
                            let bcast = coap::broadcast_addr(local_ip, prefix);
                            let _ = sock.send_to(&pkt, SocketAddrV4::new(bcast, DEFAULT_DISCOVERY_PORT)).await;
                        }
                    }
                }
                res = sock.recv_from(&mut buf) => {
                    if let Ok((n, SocketAddr::V4(src))) = res {
                        self.observe_datagram(&buf[..n], *src.ip());
                    }
                }
            }
        }
    }

    async fn handle_incoming(self: Arc<Self>, mut stream: TcpStream) {
        let session_id = Uuid::new_v4().simple().to_string();
        let req_id = format!("hr:{session_id}");

        let (kind, raw_hello) = match dfile::read_raw_frame(&mut stream).await {
            Ok(v) => v,
            Err(_) => return,
        };
        if kind != FRAME_HELLO {
            return;
        }
        let peer_hello: HelloMessage = match serde_json::from_slice(&raw_hello) {
            Ok(h) => h,
            Err(_) => return,
        };
        let Ok(peer_pub) = base64::engine::general_purpose::STANDARD.decode(&peer_hello.pubkey_b64) else {
            return;
        };
        let Ok(salt) = base64::engine::general_purpose::STANDARD.decode(&peer_hello.salt_b64) else {
            return;
        };
        let Ok(kp) = EphemeralKeyPair::generate() else {
            return;
        };
        let (our_name, dest_folder, take_all) = {
            let st = self.state.lock().unwrap_or_else(|e| e.into_inner());
            (st.config.name.clone(), st.config.folder.clone(), st.config.take_all)
        };
        let our_hello = HelloMessage {
            id: self.device_id.clone(),
            name: our_name,
            brand: "NekoDrop".into(),
            kind: "computer".into(),
            pubkey_b64: base64::engine::general_purpose::STANDARD.encode(&kp.public_bytes),
            salt_b64: peer_hello.salt_b64.clone(),
        };
        let Ok(our_hello_bytes) = serde_json::to_vec(&our_hello) else {
            return;
        };
        if dfile::write_raw_frame(&mut stream, FRAME_HELLO, &our_hello_bytes).await.is_err() {
            return;
        }
        let Ok(mut cipher) = kp.derive_session(&peer_pub, &salt, false) else {
            return;
        };

        let (offer_kind, offer_bytes) = match dfile::read_encrypted_frame(&mut stream, &mut cipher).await {
            Ok(v) => v,
            Err(_) => return,
        };
        if offer_kind != FRAME_CONTROL {
            return;
        }
        let (files, total_size) = match serde_json::from_slice::<ControlMessage>(&offer_bytes) {
            Ok(ControlMessage::Offer { files, total_size }) if !files.is_empty() && files.len() <= MAX_FILES => {
                (files, total_size)
            }
            _ => return,
        };

        let accepted = if take_all {
            true
        } else {
            let (tx, rx) = oneshot::channel();
            {
                let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
                st.decisions.insert(session_id.clone(), tx);
            }
            let file_list: Vec<Value> = files
                .iter()
                .map(|f| json!({ "name": names::safe_name(&f.name, "file"), "size": f.size, "type": "" }))
                .collect();
            self.emit(
                "asked",
                json!({
                    "id": req_id,
                    "sender": coap::clean_peer_name(&peer_hello.name),
                    "model": coap::model_label(&peer_hello.brand, &peer_hello.kind),
                    "waits": true,
                    "total": total_size,
                    "files": file_list,
                }),
            );
            let res = tokio::time::timeout(APPROVE_TIMEOUT, rx)
                .await
                .ok()
                .and_then(|r| r.ok())
                .unwrap_or(false);
            self.state
                .lock()
                .unwrap_or_else(|e| e.into_inner())
                .decisions
                .remove(&session_id);
            res
        };

        let decision_bytes = serde_json::to_vec(&ControlMessage::Decision { accept: accepted }).unwrap_or_default();
        if dfile::write_encrypted_frame(&mut stream, &mut cipher, FRAME_CONTROL, &decision_bytes)
            .await
            .is_err()
        {
            return;
        }
        if !accepted {
            self.emit("lost", json!({ "id": req_id, "reason": "cancelled" }));
            return;
        }

        if let Err(e) = std::fs::create_dir_all(&dest_folder) {
            self.emit("lost", json!({ "id": req_id, "reason": e.to_string() }));
            return;
        }
        if !disk::has_free_space(&dest_folder, total_size, DISK_RESERVE_BYTES).unwrap_or(true) {
            self.emit("lost", json!({ "id": req_id, "reason": "not enough free disk space" }));
            return;
        }

        let (cancel_tx, mut cancel_rx) = oneshot::channel();
        {
            let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
            st.active_cancels.insert(req_id.clone(), cancel_tx);
        }

        let mut stored_names: Vec<String> = Vec::new();
        let mut done_bytes: u64 = 0;
        let mut tracker = ProgressTracker::new(total_size);
        let mut active_file: Option<(String, AtomicFile, u64)> = None;
        let mut failed_reason: Option<String> = None;

        loop {
            let frame = tokio::select! {
                _ = &mut cancel_rx => {
                    failed_reason = Some("cancelled".into());
                    break;
                }
                r = dfile::read_encrypted_frame(&mut stream, &mut cipher) => r,
            };
            let (kind, payload) = match frame {
                Ok(v) => v,
                Err(e) => {
                    failed_reason = Some(e.to_string());
                    break;
                }
            };
            match kind {
                FRAME_CONTROL => match serde_json::from_slice::<ControlMessage>(&payload) {
                    Ok(ControlMessage::FileStart { name, size, .. }) => {
                        let safe = names::safe_name(&name, "file");
                        match AtomicFile::new(&dest_folder, size.max(1), false) {
                            Ok(af) => active_file = Some((safe, af, size)),
                            Err(e) => {
                                failed_reason = Some(e.to_string());
                                break;
                            }
                        }
                    }
                    Ok(ControlMessage::FileEnd { .. }) => {
                        if let Some((safe, af, _expected)) = active_file.take() {
                            match af.commit(&safe) {
                                Ok(final_path) => {
                                    store::mark_as_downloaded(&final_path);
                                    if let Some(n) = final_path.file_name().and_then(|s| s.to_str()) {
                                        stored_names.push(n.to_string());
                                    }
                                }
                                Err(e) => {
                                    failed_reason = Some(e.to_string());
                                    break;
                                }
                            }
                        }
                    }
                    Ok(ControlMessage::Done) => break,
                    Ok(ControlMessage::Cancel { reason }) => {
                        failed_reason = Some(if reason.is_empty() { "cancelled".into() } else { reason });
                        break;
                    }
                    _ => {
                        failed_reason = Some("unexpected DFile control message".into());
                        break;
                    }
                },
                FRAME_DATA => {
                    if let Some((_, ref mut af, _)) = active_file {
                        if let Err(e) = af.write_all(&payload) {
                            failed_reason = Some(e.to_string());
                            break;
                        }
                        done_bytes = done_bytes.saturating_add(payload.len() as u64);
                        if let Some(snap) = tracker.update(done_bytes) {
                            self.emit(
                                "incoming",
                                json!({ "id": req_id, "done": snap.done, "total": snap.total }),
                            );
                        }
                    }
                }
                _ => {
                    failed_reason = Some("unknown DFile frame".into());
                    break;
                }
            }
        }

        self.state
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .active_cancels
            .remove(&req_id);

        if let Some(reason) = failed_reason {
            self.emit("lost", json!({ "id": req_id, "reason": reason }));
        } else {
            self.emit(
                "stored",
                json!({
                    "id": req_id,
                    "folder": dest_folder.to_string_lossy(),
                    "names": stored_names,
                }),
            );
        }
    }

    pub fn send_files(
        self: &Arc<Self>,
        job_id: &str,
        peer_key: &str,
        paths: &[String],
    ) -> tokio::task::JoinHandle<()> {
        let me = self.clone();
        let job_id = job_id.to_string();
        let peer_key = peer_key.to_string();
        let paths: Vec<PathBuf> = paths.iter().map(PathBuf::from).collect();
        tokio::spawn(async move {
            me.run_send(job_id, peer_key, paths).await;
        })
    }

    async fn run_send(self: Arc<Self>, job_id: String, peer_key: String, paths: Vec<PathBuf>) {
        let peer = {
            let st = self.state.lock().unwrap_or_else(|e| e.into_inner());
            st.peers.get(&peer_key).cloned()
        };
        let Some(peer) = peer else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "peer not found" }));
            return;
        };
        if paths.is_empty() || paths.len() > MAX_FILES {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "invalid file list" }));
            return;
        }

        let mut offered = Vec::with_capacity(paths.len());
        let mut total_size: u64 = 0;
        for p in &paths {
            let Ok(meta) = std::fs::metadata(p) else {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "file unreadable" }));
                return;
            };
            let name = p
                .file_name()
                .and_then(|s| s.to_str())
                .unwrap_or("file")
                .to_string();
            offered.push(OfferedFile { name, size: meta.len() });
            total_size = total_size.saturating_add(meta.len());
        }

        let addr = format!("{}:{}", peer.host, peer.port);
        let mut stream = match TcpStream::connect(&addr).await {
            Ok(s) => s,
            Err(e) => {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": e.to_string() }));
                return;
            }
        };

        let Ok(kp) = EphemeralKeyPair::generate() else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "keygen failed" }));
            return;
        };
        let Ok(salt) = random_bytes::<16>() else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "rng failed" }));
            return;
        };
        let our_name = self.state.lock().unwrap_or_else(|e| e.into_inner()).config.name.clone();
        let hello = HelloMessage {
            id: self.device_id.clone(),
            name: our_name,
            brand: "NekoDrop".into(),
            kind: "computer".into(),
            pubkey_b64: base64::engine::general_purpose::STANDARD.encode(&kp.public_bytes),
            salt_b64: base64::engine::general_purpose::STANDARD.encode(salt),
        };
        let Ok(hello_bytes) = serde_json::to_vec(&hello) else {
            return;
        };
        if dfile::write_raw_frame(&mut stream, FRAME_HELLO, &hello_bytes).await.is_err() {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "handshake write failed" }));
            return;
        }
        let Ok((FRAME_HELLO, peer_hello_bytes)) = dfile::read_raw_frame(&mut stream).await else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "handshake read failed" }));
            return;
        };
        let Ok(peer_hello) = serde_json::from_slice::<HelloMessage>(&peer_hello_bytes) else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "invalid peer hello" }));
            return;
        };
        let Ok(peer_pub) = base64::engine::general_purpose::STANDARD.decode(&peer_hello.pubkey_b64) else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "invalid peer key" }));
            return;
        };
        let Ok(mut cipher) = kp.derive_session(&peer_pub, &salt, true) else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "key agreement failed" }));
            return;
        };

        self.emit("send", json!({ "id": job_id, "state": "sending", "done": 0, "total": total_size }));
        let offer_bytes = serde_json::to_vec(&ControlMessage::Offer {
            files: offered.clone(),
            total_size,
        })
        .unwrap_or_default();
        if dfile::write_encrypted_frame(&mut stream, &mut cipher, FRAME_CONTROL, &offer_bytes)
            .await
            .is_err()
        {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "offer send failed" }));
            return;
        }
        let Ok((FRAME_CONTROL, dec_bytes)) = dfile::read_encrypted_frame(&mut stream, &mut cipher).await else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "decision read failed" }));
            return;
        };
        match serde_json::from_slice::<ControlMessage>(&dec_bytes) {
            Ok(ControlMessage::Decision { accept: true }) => {}
            Ok(ControlMessage::Decision { accept: false }) => {
                self.emit("send", json!({ "id": job_id, "state": "declined" }));
                return;
            }
            _ => {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "bad decision" }));
                return;
            }
        }

        let mut done: u64 = 0;
        let mut tracker = ProgressTracker::new(total_size);
        let mut buf = vec![0u8; FILE_CHUNK_BYTES];

        for (index, (path, meta)) in paths.iter().zip(offered.iter()).enumerate() {
            let start_bytes = serde_json::to_vec(&ControlMessage::FileStart {
                index,
                name: meta.name.clone(),
                size: meta.size,
            })
            .unwrap_or_default();
            if dfile::write_encrypted_frame(&mut stream, &mut cipher, FRAME_CONTROL, &start_bytes)
                .await
                .is_err()
            {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "file header failed" }));
                return;
            }
            let Ok(mut f) = File::open(path).await else {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "cannot open file" }));
                return;
            };
            loop {
                match f.read(&mut buf).await {
                    Ok(0) => break,
                    Ok(n) => {
                        if dfile::write_encrypted_frame(&mut stream, &mut cipher, FRAME_DATA, &buf[..n])
                            .await
                            .is_err()
                        {
                            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "write failed" }));
                            return;
                        }
                        done = done.saturating_add(n as u64);
                        if let Some(snap) = tracker.update(done) {
                            self.emit("send", json!({ "id": job_id, "state": "sending", "done": snap.done, "total": snap.total }));
                        }
                    }
                    Err(e) => {
                        self.emit("send", json!({ "id": job_id, "state": "failed", "reason": e.to_string() }));
                        return;
                    }
                }
            }
            let end_bytes = serde_json::to_vec(&ControlMessage::FileEnd { index }).unwrap_or_default();
            if dfile::write_encrypted_frame(&mut stream, &mut cipher, FRAME_CONTROL, &end_bytes)
                .await
                .is_err()
            {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "file end failed" }));
                return;
            }
        }

        let done_bytes = serde_json::to_vec(&ControlMessage::Done).unwrap_or_default();
        let _ = dfile::write_encrypted_frame(&mut stream, &mut cipher, FRAME_CONTROL, &done_bytes).await;
        self.emit("send", json!({ "id": job_id, "state": "sent" }));
    }
}

fn open_discovery_socket(local_ip: Ipv4Addr) -> std::io::Result<UdpSocket> {
    use socket2::{Domain, Protocol, Socket, Type};
    let sock = Socket::new(Domain::IPV4, Type::DGRAM, Some(Protocol::UDP))?;
    sock.set_reuse_address(true)?;
    sock.set_broadcast(true)?;
    sock.bind(&SocketAddrV4::new(Ipv4Addr::UNSPECIFIED, DEFAULT_DISCOVERY_PORT).into())?;
    let _ = sock.join_multicast_v4(&DISCOVERY_MULTICAST, &local_ip);
    let _ = sock.set_multicast_if_v4(&local_ip);
    sock.set_nonblocking(true)?;
    UdpSocket::from_std(sock.into())
}

pub fn default_save_folder() -> PathBuf {
    std::env::var_os("USERPROFILE")
        .or_else(|| std::env::var_os("HOME"))
        .map(PathBuf::from)
        .unwrap_or_else(|| Path::new(".").to_path_buf())
        .join("Downloads")
        .join("nekodrop")
}
