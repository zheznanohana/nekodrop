// SPDX-License-Identifier: GPL-2.0-only
//! Async Quick Share engine: UKEY2 P-256 encrypted LAN & BT-proxy transfers,
//! bounded file/text receive via `nekodrop-transfer`, and JSON-Lines event emission.

use crate::bt_proxy;
use crate::mdns::{PeerEntry, ShareTargetType};
use crate::proto::{FileMetadata, IntroductionFrame, PayloadChunk, QuickShareFrame, TextMetadata};
use crate::ukey2;
use nekodrop_transfer::{atomic::AtomicTempFile as AtomicFile, disk, names, progress::ProgressTracker, store};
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

pub const MAX_FILES: usize = 64;
pub const MAX_TOTAL_BYTES: u64 = 128 * 1024 * 1024 * 1024;
pub const MAX_TEXT_BYTES: u64 = 64 * 1024;
pub const LAN_CHUNK_SIZE: usize = 64 * 1024;
const APPROVE_TIMEOUT: Duration = Duration::from_secs(60);
const DISK_RESERVE_BYTES: u64 = 1024 * 1024 * 1024;

#[derive(Debug, Clone)]
pub struct Config {
    pub name: String,
    pub folder: PathBuf,
    pub address: String,
    pub bt_proxy_port: u16,
    pub bt_proxy_token: String,
    pub take_all: bool,
    pub discoverable: bool,
}

impl Config {
    pub fn new(name: impl Into<String>, folder: impl Into<PathBuf>) -> Self {
        Self {
            name: name.into(),
            folder: folder.into(),
            address: String::new(),
            bt_proxy_port: 0,
            bt_proxy_token: String::new(),
            take_all: false,
            discoverable: true,
        }
    }
}

struct State {
    config: Config,
    looking: bool,
    peers: HashMap<String, PeerEntry>,
    shown: HashMap<String, String>,
    decisions: HashMap<String, oneshot::Sender<bool>>,
    active_cancels: HashMap<String, oneshot::Sender<()>>,
}

pub struct Engine {
    pub endpoint_id: String,
    listen_port: u16,
    state: Mutex<State>,
    events: mpsc::UnboundedSender<Value>,
}

impl Engine {
    pub fn new(config: Config, listen_port: u16) -> (Arc<Self>, mpsc::UnboundedReceiver<Value>) {
        let (tx, rx) = mpsc::unbounded_channel();
        let endpoint_id = Uuid::new_v4().simple().to_string()[..4].to_ascii_uppercase();
        let engine = Arc::new(Self {
            endpoint_id,
            listen_port,
            state: Mutex::new(State {
                config,
                looking: false,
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
            obj.insert("protocol".into(), Value::String("quickshare".into()));
        }
        let _ = self.events.send(body);
    }

    pub fn configure(&self, cfg: Config) {
        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
        st.config = cfg;
    }

    pub fn look(&self, on: bool) {
        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
        st.looking = on;
        self.publish_peers_locked(&mut st);
    }

    pub fn answer(&self, id: &str, accept: bool) {
        let key = id.strip_prefix("qr:").unwrap_or(id);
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

    /// Injects a BLE-discovered peer reported by `QuickShareBluetooth.cs`.
    pub fn on_ble_peer(&self, endpoint_id: &str, name: &str, bt_mac: &str, device_type: u8) {
        if endpoint_id.is_empty() || bt_mac.is_empty() {
            return;
        }
        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
        let key = format!("qs:{endpoint_id}");
        let entry = st
            .peers
            .entry(key)
            .or_insert_with(|| PeerEntry::new(endpoint_id));
        entry.update_identity(name, ShareTargetType::from_u8(device_type));
        entry.bt_mac = bt_mac.to_string();
        entry.bt_seen = Some(Instant::now());
        self.publish_peers_locked(&mut st);
    }

    pub fn register_lan_peer(
        &self,
        endpoint_id: &str,
        name: &str,
        kind: ShareTargetType,
        host: &str,
        port: u16,
    ) -> String {
        let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
        let key = format!("qs:{endpoint_id}");
        let entry = st
            .peers
            .entry(key.clone())
            .or_insert_with(|| PeerEntry::new(endpoint_id));
        entry.update_identity(name, kind);
        entry.lan_address = host.to_string();
        entry.lan_port = port;
        entry.lan_seen = Some(Instant::now());
        self.publish_peers_locked(&mut st);
        key
    }

    fn publish_peers_locked(&self, st: &mut State) {
        let now = Instant::now();
        st.peers.retain(|_, p| p.is_alive(now));
        let mut visible: HashMap<String, PeerEntry> = HashMap::new();
        if st.looking {
            for (k, p) in &st.peers {
                visible.insert(k.clone(), p.clone());
            }
        }
        for (key, p) in &visible {
            if st.shown.get(key).map(String::as_str) != Some(p.device_name.as_str()) {
                self.emit(
                    "peer",
                    json!({
                        "id": key,
                        "name": p.device_name,
                        "model": p.device_type.model_label(),
                    }),
                );
            }
        }
        let gone: Vec<String> = st
            .shown
            .keys()
            .filter(|k| !visible.contains_key(*k))
            .cloned()
            .collect();
        for key in gone {
            self.emit("peer_gone", json!({ "id": key }));
        }
        st.shown = visible
            .into_iter()
            .map(|(k, p)| (k, p.device_name))
            .collect();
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

    /// Accept the authenticated loopback handoff from QuickShareBluetooth.
    pub async fn serve_bluetooth(self: Arc<Self>, listener: TcpListener) {
        while let Ok((mut stream, _)) = listener.accept().await {
            let engine = self.clone();
            tokio::spawn(async move {
                let token = engine.state.lock().unwrap_or_else(|e| e.into_inner()).config.bt_proxy_token.clone();
                if let Ok(true) = tokio::time::timeout(
                    std::time::Duration::from_secs(5),
                    bt_proxy::accepts(&mut stream, &token),
                ).await {
                    engine.handle_incoming(stream).await;
                }
            });
        }
    }

    async fn handle_incoming(self: Arc<Self>, mut stream: TcpStream) {
        let session_id = Uuid::new_v4().simple().to_string();
        let req_id = format!("qr:{session_id}");

        let Ok(mut chan) = ukey2::server_handshake(&mut stream).await else {
            return;
        };

        let Ok(intro_raw) = chan.read_frame(&mut stream).await else {
            return;
        };
        let intro = match QuickShareFrame::decode(&intro_raw) {
            Ok(QuickShareFrame::Introduction(i)) => i,
            _ => return,
        };
        if intro.files.len() + intro.texts.len() == 0 || intro.files.len() > MAX_FILES {
            return;
        }
        let total_size: u64 = intro
            .files
            .iter()
            .map(|f| f.size)
            .chain(intro.texts.iter().map(|t| t.size))
            .fold(0u64, |acc, s| acc.saturating_add(s));
        if total_size > MAX_TOTAL_BYTES {
            return;
        }

        let (dest_folder, take_all) = {
            let st = self.state.lock().unwrap_or_else(|e| e.into_inner());
            (st.config.folder.clone(), st.config.take_all)
        };

        let accepted = if take_all {
            true
        } else {
            let (tx, rx) = oneshot::channel();
            {
                let mut st = self.state.lock().unwrap_or_else(|e| e.into_inner());
                st.decisions.insert(session_id.clone(), tx);
            }
            let file_list: Vec<Value> = intro
                .files
                .iter()
                .map(|f| json!({ "name": names::safe_name(&f.name, "file"), "size": f.size, "type": f.mime_type }))
                .chain(intro.texts.iter().map(|t| {
                    let fname = if t.is_url { "Quick Share link.txt" } else { "Quick Share text.txt" };
                    json!({ "name": fname, "size": t.size, "type": "text/plain" })
                }))
                .collect();
            self.emit(
                "asked",
                json!({
                    "id": req_id,
                    "sender": "Quick Share",
                    "model": "Quick Share",
                    "pin": chan.auth_pin,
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

        let resp = QuickShareFrame::ConnectionResponse { accepted }.encode();
        if chan.write_frame(&mut stream, &resp).await.is_err() {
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

        let mut meta_by_id: HashMap<i64, (String, u64)> = HashMap::new();
        for f in &intro.files {
            meta_by_id.insert(f.payload_id, (names::safe_name(&f.name, "file"), f.size));
        }
        for t in &intro.texts {
            let fname = if t.is_url {
                "Quick Share link.txt".to_string()
            } else {
                "Quick Share text.txt".to_string()
            };
            meta_by_id.insert(t.payload_id, (fname, t.size.min(MAX_TEXT_BYTES)));
        }

        let mut open_files: HashMap<i64, (String, AtomicFile)> = HashMap::new();
        let mut stored_names: Vec<String> = Vec::new();
        let mut remaining = meta_by_id.len();
        let mut done_bytes = 0u64;
        let mut tracker = ProgressTracker::new(total_size);
        let mut failed_reason: Option<String> = None;

        while remaining > 0 {
            let raw = tokio::select! {
                _ = &mut cancel_rx => {
                    failed_reason = Some("cancelled".into());
                    break;
                }
                r = chan.read_frame(&mut stream) => r,
            };
            let bytes = match raw {
                Ok(b) => b,
                Err(e) => {
                    failed_reason = Some(e.to_string());
                    break;
                }
            };
            let chunk = match PayloadChunk::decode(&bytes) {
                Ok(c) => c,
                Err(e) => {
                    failed_reason = Some(e.to_string());
                    break;
                }
            };
            let Some((target_name, expected_size)) = meta_by_id.get(&chunk.payload_id).cloned() else {
                failed_reason = Some("unexpected payload id".into());
                break;
            };
            if let std::collections::hash_map::Entry::Vacant(e) = open_files.entry(chunk.payload_id) {
                match AtomicFile::new(&dest_folder, expected_size.max(1), false) {
                    Ok(af) => {
                        e.insert((target_name.clone(), af));
                    }
                    Err(e) => {
                        failed_reason = Some(e.to_string());
                        break;
                    }
                }
            }
            if !chunk.body.is_empty() {
                if let Some((_, af)) = open_files.get_mut(&chunk.payload_id) {
                    if let Err(e) = af.write_all(&chunk.body) {
                        failed_reason = Some(e.to_string());
                        break;
                    }
                }
                done_bytes = done_bytes.saturating_add(chunk.body.len() as u64);
                if let Some(snap) = tracker.update(done_bytes) {
                    self.emit(
                        "incoming",
                        json!({ "id": req_id, "done": snap.done, "total": snap.total }),
                    );
                }
            }
            if chunk.is_last {
                if let Some((name, af)) = open_files.remove(&chunk.payload_id) {
                    match af.commit(&name) {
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
                remaining = remaining.saturating_sub(1);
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
            me.run_send(job_id, peer_key, paths, Vec::new()).await;
        })
    }

    pub fn send_urls(
        self: &Arc<Self>,
        job_id: &str,
        peer_key: &str,
        urls: &[String],
    ) -> tokio::task::JoinHandle<()> {
        let me = self.clone();
        let job_id = job_id.to_string();
        let peer_key = peer_key.to_string();
        let urls = urls.to_vec();
        tokio::spawn(async move {
            me.run_send(job_id, peer_key, Vec::new(), urls).await;
        })
    }

    async fn run_send(
        self: Arc<Self>,
        job_id: String,
        peer_key: String,
        paths: Vec<PathBuf>,
        urls: Vec<String>,
    ) {
        let (peer, bt_port, bt_token) = {
            let st = self.state.lock().unwrap_or_else(|e| e.into_inner());
            (
                st.peers.get(&peer_key).cloned(),
                st.config.bt_proxy_port,
                st.config.bt_proxy_token.clone(),
            )
        };
        let Some(peer) = peer else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "peer not found" }));
            return;
        };
        if (paths.is_empty() && urls.is_empty()) || paths.len() > MAX_FILES {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "invalid payload list" }));
            return;
        }

        let now = Instant::now();
        let mut stream = if peer.has_fresh_lan(now) {
            match TcpStream::connect(format!("{}:{}", peer.lan_address, peer.lan_port)).await {
                Ok(s) => s,
                Err(e) => {
                    self.emit("send", json!({ "id": job_id, "state": "failed", "reason": e.to_string() }));
                    return;
                }
            }
        } else if peer.has_fresh_bt(now) && bt_port > 0 {
            match bt_proxy::connect_rfcomm(bt_port, &bt_token, &peer.bt_mac).await {
                Ok(s) => s,
                Err(e) => {
                    self.emit("send", json!({ "id": job_id, "state": "failed", "reason": e.to_string() }));
                    return;
                }
            }
        } else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "peer unreachable" }));
            return;
        };

        let mut chan = match ukey2::client_handshake(&mut stream).await {
            Ok(c) => c,
            Err(e) => {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": e.to_string() }));
                return;
            }
        };

        let mut files_meta = Vec::new();
        let mut texts_meta = Vec::new();
        let mut next_pid: i64 = 1;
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
            files_meta.push(FileMetadata {
                name,
                size: meta.len(),
                payload_id: next_pid,
                mime_type: "application/octet-stream".into(),
            });
            total_size = total_size.saturating_add(meta.len());
            next_pid += 1;
        }
        for u in &urls {
            texts_meta.push(TextMetadata {
                title: u.clone(),
                is_url: true,
                size: u.len() as u64,
                payload_id: next_pid,
            });
            total_size = total_size.saturating_add(u.len() as u64);
            next_pid += 1;
        }

        let intro = QuickShareFrame::Introduction(IntroductionFrame {
            files: files_meta.clone(),
            texts: texts_meta.clone(),
        })
        .encode();
        self.emit(
            "send",
            json!({ "id": job_id, "state": "sending", "done": 0, "total": total_size, "pin": chan.auth_pin }),
        );
        if chan.write_frame(&mut stream, &intro).await.is_err() {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "intro write failed" }));
            return;
        }
        let Ok(resp_raw) = chan.read_frame(&mut stream).await else {
            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "response read failed" }));
            return;
        };
        match QuickShareFrame::decode(&resp_raw) {
            Ok(QuickShareFrame::ConnectionResponse { accepted: true }) => {}
            Ok(QuickShareFrame::ConnectionResponse { accepted: false }) => {
                self.emit("send", json!({ "id": job_id, "state": "declined" }));
                return;
            }
            _ => {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "invalid response" }));
                return;
            }
        }

        let mut done = 0u64;
        let mut tracker = ProgressTracker::new(total_size);
        let mut buf = vec![0u8; LAN_CHUNK_SIZE];

        for (path, meta) in paths.iter().zip(files_meta.iter()) {
            let Ok(mut f) = File::open(path).await else {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "cannot open file" }));
                return;
            };
            let mut offset = 0u64;
            loop {
                match f.read(&mut buf).await {
                    Ok(0) => {
                        let last = PayloadChunk {
                            payload_id: meta.payload_id,
                            is_file: true,
                            total_size: meta.size,
                            offset,
                            is_last: true,
                            body: Vec::new(),
                        }
                        .encode();
                        if chan.write_frame(&mut stream, &last).await.is_err() {
                            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "eof chunk failed" }));
                            return;
                        }
                        break;
                    }
                    Ok(n) => {
                        let is_last = offset + (n as u64) >= meta.size;
                        let chunk = PayloadChunk {
                            payload_id: meta.payload_id,
                            is_file: true,
                            total_size: meta.size,
                            offset,
                            is_last,
                            body: buf[..n].to_vec(),
                        }
                        .encode();
                        if chan.write_frame(&mut stream, &chunk).await.is_err() {
                            self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "chunk write failed" }));
                            return;
                        }
                        offset += n as u64;
                        done = done.saturating_add(n as u64);
                        if let Some(snap) = tracker.update(done) {
                            self.emit("send", json!({ "id": job_id, "state": "sending", "done": snap.done, "total": snap.total }));
                        }
                        if is_last {
                            break;
                        }
                    }
                    Err(e) => {
                        self.emit("send", json!({ "id": job_id, "state": "failed", "reason": e.to_string() }));
                        return;
                    }
                }
            }
        }

        for (url, meta) in urls.iter().zip(texts_meta.iter()) {
            let chunk = PayloadChunk {
                payload_id: meta.payload_id,
                is_file: false,
                total_size: meta.size,
                offset: 0,
                is_last: true,
                body: url.as_bytes().to_vec(),
            }
            .encode();
            if chan.write_frame(&mut stream, &chunk).await.is_err() {
                self.emit("send", json!({ "id": job_id, "state": "failed", "reason": "text write failed" }));
                return;
            }
        }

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
