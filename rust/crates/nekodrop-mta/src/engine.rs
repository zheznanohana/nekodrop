// SPDX-License-Identifier: GPL-2.0-only
//! Async MTA (互传联盟) engine with peer discovery table, encrypted TCP sessions,
//! and atomic file reception via `nekodrop-transfer`.

use crate::protocol::{
    self, brand_name, clean_device_name, ControlFrame, EphemeralKey, FileDesc, HelloFrame,
    CHUNK_BYTES, FRAME_CTRL, FRAME_DATA, FRAME_HELLO, MAX_FILES,
};
use base64::Engine as _;
use nekodrop_transfer::{atomic::AtomicTempFile, disk, names, progress::ProgressTracker, store};
use serde_json::{json, Value};
use std::collections::HashMap;
use std::io::Write;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use tokio::fs::File;
use tokio::io::AsyncReadExt;
use tokio::net::{TcpListener, TcpStream};
use tokio::sync::{mpsc, oneshot};
use uuid::Uuid;

const PEER_TTL: Duration = Duration::from_secs(20);
const APPROVE_TIMEOUT: Duration = Duration::from_secs(45);
const DISK_RESERVE_BYTES: u64 = 1024 * 1024 * 1024;

#[derive(Debug, Clone)]
pub struct Config {
    pub name: String,
    pub folder: PathBuf,
    pub take_all: bool,
    pub discoverable: bool,
}

impl Config {
    pub fn new(name: impl Into<String>, folder: impl Into<PathBuf>) -> Self {
        Self {
            name: name.into(),
            folder: folder.into(),
            take_all: false,
            discoverable: true,
        }
    }
}

#[derive(Debug, Clone)]
struct Peer {
    name: String,
    vendor: u8,
    host: String,
    port: u16,
    seen: Instant,
}

struct State {
    config: Config,
    looking: bool,
    peers: HashMap<String, Peer>,
    shown: HashMap<String, String>,
    decisions: HashMap<String, oneshot::Sender<bool>>,
    cancels: HashMap<String, oneshot::Sender<()>>,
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
                looking: false,
                peers: HashMap::new(),
                shown: HashMap::new(),
                decisions: HashMap::new(),
                cancels: HashMap::new(),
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
            obj.insert("protocol".into(), Value::String("mta".into()));
        }
        let _ = self.events.send(body);
    }

    pub fn configure(&self, cfg: Config) {
        self.state.lock().unwrap_or_else(|e| e.into_inner()).config = cfg;
    }

    pub fn look(&self, on: bool) {
        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
        st.looking = on;
        self.publish_peers_locked(&mut st);
    }

    pub fn answer(&self, id: &str, accept: bool) {
        let key = id.strip_prefix("mr:").unwrap_or(id);
        let tx = self
            .state
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .decisions
            .remove(key);
        if let Some(tx) = tx {
            let _ = tx.send(accept);
        }
    }

    pub fn cancel(&self, id: &str) {
        let tx = self
            .state
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .cancels
            .remove(id);
        if let Some(tx) = tx {
            let _ = tx.send(());
        }
    }

    pub fn register_peer(&self, id: &str, name: &str, vendor: u8, host: &str, port: u16) -> String {
        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
        let key = format!("mta:{id}");
        st.peers.insert(
            key.clone(),
            Peer {
                name: clean_device_name(name),
                vendor,
                host: host.into(),
                port,
                seen: Instant::now(),
            },
        );
        self.publish_peers_locked(&mut st);
        key
    }

    fn publish_peers_locked(&self, st: &mut State) {
        let now = Instant::now();
        st.peers
            .retain(|_, p| now.saturating_duration_since(p.seen) <= PEER_TTL);
        let mut current: HashMap<String, Peer> = HashMap::new();
        if st.looking {
            for (k, p) in &st.peers {
                current.insert(k.clone(), p.clone());
            }
        }
        for (key, p) in &current {
            if st.shown.get(key).map(String::as_str) != Some(p.name.as_str()) {
                self.emit(
                    "peer",
                    json!({ "id": key, "name": p.name, "model": brand_name(p.vendor) }),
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

    pub async fn serve(self: Arc<Self>, listener: TcpListener) {
        loop {
            let Ok((stream, _)) = listener.accept().await else {
                break;
            };
            let me = self.clone();
            tokio::spawn(async move {
                me.handle_incoming(stream).await;
            });
        }
    }

    async fn handle_incoming(self: Arc<Self>, mut stream: TcpStream) {
        let sid = Uuid::new_v4().simple().to_string();
        let req_id = format!("mr:{sid}");

        let Ok((FRAME_HELLO, raw_hello)) = protocol::read_raw(&mut stream).await else {
            return;
        };
        let Ok(peer_hello) = serde_json::from_slice::<HelloFrame>(&raw_hello) else {
            return;
        };
        let Ok(peer_pub) = base64::engine::general_purpose::STANDARD.decode(&peer_hello.pubkey_b64) else {
            return;
        };
        let Ok(salt) = base64::engine::general_purpose::STANDARD.decode(&peer_hello.salt_b64) else {
            return;
        };
        let Ok(kp) = EphemeralKey::generate() else {
            return;
        };
        let (our_name, dest_folder, take_all) = {
            let st = self.state.lock().unwrap_or_else(|e| e.into_inner());
            (st.config.name.clone(), st.config.folder.clone(), st.config.take_all)
        };
        let our_hello = HelloFrame {
            id: self.device_id.clone(),
            name: our_name,
            vendor: 0,
            pubkey_b64: base64::engine::general_purpose::STANDARD.encode(&kp.public_bytes),
            salt_b64: peer_hello.salt_b64.clone(),
        };
        let Ok(our_hello_bytes) = serde_json::to_vec(&our_hello) else {
            return;
        };
        if protocol::write_raw(&mut stream, FRAME_HELLO, &our_hello_bytes)
            .await
            .is_err()
        {
            return;
        }
        let Ok(mut cipher) = kp.agree(&peer_pub, &salt, false) else {
            return;
        };

        let Ok((FRAME_CTRL, offer_bytes)) = protocol::read_enc(&mut stream, &mut cipher).await else {
            return;
        };
        let (files, total) = match serde_json::from_slice::<ControlFrame>(&offer_bytes) {
            Ok(ControlFrame::Offer { files, total }) if !files.is_empty() && files.len() <= MAX_FILES => {
                (files, total)
            }
            _ => return,
        };

        let accepted = if take_all {
            true
        } else {
            let (tx, rx) = oneshot::channel();
            self.state
                .lock()
                .unwrap_or_else(|e| e.into_inner())
                .decisions
                .insert(sid.clone(), tx);
            let file_list: Vec<Value> = files
                .iter()
                .map(|f| json!({ "name": names::safe_name(&f.name, "file"), "size": f.size, "type": "" }))
                .collect();
            self.emit(
                "asked",
                json!({
                    "id": req_id,
                    "sender": clean_device_name(&peer_hello.name),
                    "model": brand_name(peer_hello.vendor),
                    "waits": true,
                    "total": total,
                    "files": file_list,
                }),
            );
            let ok = tokio::time::timeout(APPROVE_TIMEOUT, rx)
                .await
                .ok()
                .and_then(|r| r.ok())
                .unwrap_or(false);
            self.state
                .lock()
                .unwrap_or_else(|e| e.into_inner())
                .decisions
                .remove(&sid);
            ok
        };

        let ans = serde_json::to_vec(&ControlFrame::Answer { accept: accepted }).unwrap_or_default();
        if protocol::write_enc(&mut stream, &mut cipher, FRAME_CTRL, &ans)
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
        if !disk::has_free_space(&dest_folder, total, DISK_RESERVE_BYTES).unwrap_or(true) {
            self.emit("lost", json!({ "id": req_id, "reason": "not enough free disk space" }));
            return;
        }

        let (cancel_tx, mut cancel_rx) = oneshot::channel();
        self.state
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .cancels
            .insert(req_id.clone(), cancel_tx);

        let mut stored = Vec::new();
        let mut active: Option<(String, AtomicTempFile)> = None;
        let mut done = 0u64;
        let mut tracker = ProgressTracker::new(total);
        let mut failed: Option<String> = None;

        loop {
            let next = tokio::select! {
                _ = &mut cancel_rx => { failed = Some("cancelled".into()); break; }
                r = protocol::read_enc(&mut stream, &mut cipher) => r,
            };
            let (kind, payload) = match next {
                Ok(v) => v,
                Err(e) => {
                    failed = Some(e.to_string());
                    break;
                }
            };
            match kind {
                FRAME_CTRL => match serde_json::from_slice::<ControlFrame>(&payload) {
                    Ok(ControlFrame::FileStart { name, size, .. }) => {
                        let safe = names::safe_name(&name, "file");
                        match AtomicTempFile::new(&dest_folder, size.max(1), false) {
                            Ok(af) => active = Some((safe, af)),
                            Err(e) => {
                                failed = Some(e.to_string());
                                break;
                            }
                        }
                    }
                    Ok(ControlFrame::FileEnd { .. }) => {
                        if let Some((safe, af)) = active.take() {
                            match af.commit(&safe) {
                                Ok(p) => {
                                    store::mark_as_downloaded(&p);
                                    if let Some(n) = p.file_name().and_then(|s| s.to_str()) {
                                        stored.push(n.to_string());
                                    }
                                }
                                Err(e) => {
                                    failed = Some(e.to_string());
                                    break;
                                }
                            }
                        }
                    }
                    Ok(ControlFrame::Done) => break,
                    Ok(ControlFrame::Cancel { reason }) => {
                        failed = Some(if reason.is_empty() { "cancelled".into() } else { reason });
                        break;
                    }
                    _ => {
                        failed = Some("bad MTA control frame".into());
                        break;
                    }
                },
                FRAME_DATA => {
                    if let Some((_, ref mut af)) = active {
                        if let Err(e) = af.write_all(&payload) {
                            failed = Some(e.to_string());
                            break;
                        }
                        done = done.saturating_add(payload.len() as u64);
                        if let Some(snap) = tracker.update(done) {
                            self.emit("incoming", json!({ "id": req_id, "done": snap.done, "total": snap.total }));
                        }
                    }
                }
                _ => {
                    failed = Some("unknown MTA frame".into());
                    break;
                }
            }
        }

        self.state
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .cancels
            .remove(&req_id);
        if let Some(reason) = failed {
            self.emit("lost", json!({ "id": req_id, "reason": reason }));
        } else {
            self.emit(
                "stored",
                json!({ "id": req_id, "folder": dest_folder.to_string_lossy(), "names": stored }),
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
        let peer = self
            .state
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .peers
            .get(&peer_key)
            .cloned();
        let Some(peer) = peer else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "peer not found" }));
            return;
        };
        if paths.is_empty() || paths.len() > MAX_FILES {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "invalid file list" }));
            return;
        }
        let mut offered = Vec::with_capacity(paths.len());
        let mut total = 0u64;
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
            offered.push(FileDesc { name, size: meta.len() });
            total = total.saturating_add(meta.len());
        }

        let mut stream = match TcpStream::connect(format!("{}:{}", peer.host, peer.port)).await {
            Ok(s) => s,
            Err(e) => {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": e.to_string() }));
                return;
            }
        };
        let Ok(kp) = EphemeralKey::generate() else {
            return;
        };
        let Ok(salt) = protocol::random_salt() else {
            return;
        };
        let our_name = self
            .state
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .config
            .name
            .clone();
        let hello = HelloFrame {
            id: self.device_id.clone(),
            name: our_name,
            vendor: 0,
            pubkey_b64: base64::engine::general_purpose::STANDARD.encode(&kp.public_bytes),
            salt_b64: base64::engine::general_purpose::STANDARD.encode(salt),
        };
        let Ok(hello_bytes) = serde_json::to_vec(&hello) else {
            return;
        };
        if protocol::write_raw(&mut stream, FRAME_HELLO, &hello_bytes)
            .await
            .is_err()
        {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "hello write failed" }));
            return;
        }
        let Ok((FRAME_HELLO, peer_raw)) = protocol::read_raw(&mut stream).await else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "hello read failed" }));
            return;
        };
        let Ok(peer_hello) = serde_json::from_slice::<HelloFrame>(&peer_raw) else {
            return;
        };
        let Ok(peer_pub) = base64::engine::general_purpose::STANDARD.decode(&peer_hello.pubkey_b64) else {
            return;
        };
        let Ok(mut cipher) = kp.agree(&peer_pub, &salt, true) else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "ECDH failed" }));
            return;
        };

        self.emit("send", json!({ "id": job_id, "state": "sending", "done": 0, "total": total }));
        let offer = serde_json::to_vec(&ControlFrame::Offer {
            files: offered.clone(),
            total,
        })
        .unwrap_or_default();
        if protocol::write_enc(&mut stream, &mut cipher, FRAME_CTRL, &offer)
            .await
            .is_err()
        {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "offer failed" }));
            return;
        }
        let Ok((FRAME_CTRL, ans_raw)) = protocol::read_enc(&mut stream, &mut cipher).await else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "answer read failed" }));
            return;
        };
        match serde_json::from_slice::<ControlFrame>(&ans_raw) {
            Ok(ControlFrame::Answer { accept: true }) => {}
            Ok(ControlFrame::Answer { accept: false }) => {
                self.emit("send", json!({ "id": job_id, "state": "declined" }));
                return;
            }
            _ => {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "bad answer" }));
                return;
            }
        }

        let mut done = 0u64;
        let mut tracker = ProgressTracker::new(total);
        let mut buf = vec![0u8; CHUNK_BYTES];
        for (index, (path, desc)) in paths.iter().zip(offered.iter()).enumerate() {
            let start = serde_json::to_vec(&ControlFrame::FileStart {
                index,
                name: desc.name.clone(),
                size: desc.size,
            })
            .unwrap_or_default();
            if protocol::write_enc(&mut stream, &mut cipher, FRAME_CTRL, &start)
                .await
                .is_err()
            {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "start failed" }));
                return;
            }
            let Ok(mut f) = File::open(path).await else {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "open failed" }));
                return;
            };
            loop {
                match f.read(&mut buf).await {
                    Ok(0) => break,
                    Ok(n) => {
                        if protocol::write_enc(&mut stream, &mut cipher, FRAME_DATA, &buf[..n])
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
            let end = serde_json::to_vec(&ControlFrame::FileEnd { index }).unwrap_or_default();
            if protocol::write_enc(&mut stream, &mut cipher, FRAME_CTRL, &end)
                .await
                .is_err()
            {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "end failed" }));
                return;
            }
        }
        let finish = serde_json::to_vec(&ControlFrame::Done).unwrap_or_default();
        let _ = protocol::write_enc(&mut stream, &mut cipher, FRAME_CTRL, &finish).await;
        self.emit("send", json!({ "id": job_id, "state": "sent" }));
    }
}

pub fn default_save_folder() -> PathBuf {
    std::env::var_os("USERPROFILE")
        .or_else(|| std::env::var_os("HOME"))
        .map(PathBuf::from)
        .unwrap_or_else(|| Path::new(".").to_path_buf())
        .join("Downloads")
        .join("nekodrop")
}
