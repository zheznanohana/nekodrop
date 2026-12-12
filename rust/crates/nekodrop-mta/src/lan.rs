// SPDX-License-Identifier: GPL-2.0-only
use super::*;
use nekodrop_transfer::{atomic::AtomicTempFile, media::MediaTypes};
use rustls::{
    client::danger::{HandshakeSignatureValid, ServerCertVerified, ServerCertVerifier},
    crypto::{ring, verify_tls12_signature, verify_tls13_signature},
    pki_types::{CertificateDer, PrivatePkcs8KeyDer, ServerName, UnixTime},
    ClientConfig, ClientConnection, DigitallySignedStruct, ServerConfig, ServerConnection,
    SignatureScheme, StreamOwned,
};
use std::io::Seek;
use tungstenite::{Message, WebSocket};
use zip::{write::SimpleFileOptions, CompressionMethod, ZipArchive, ZipWriter};

// Phones use a fresh self-signed certificate. Bind the HTTPS download to
// the same certificate seen on the WSS connection, and verify signatures.
#[derive(Debug, Default)]
struct PeerCert(std::sync::OnceLock<Vec<u8>>);
#[allow(deprecated)] // Same TLS backend as LocalSend.
fn provider() -> rustls::crypto::CryptoProvider {
    ring::default_provider()
}
impl ServerCertVerifier for PeerCert {
    fn verify_server_cert(
        &self,
        cert: &CertificateDer<'_>,
        _: &[CertificateDer<'_>],
        _: &ServerName<'_>,
        _: &[u8],
        _: UnixTime,
    ) -> std::result::Result<ServerCertVerified, rustls::Error> {
        if self.0.get_or_init(|| cert.as_ref().to_vec()).as_slice() != cert.as_ref() {
            return Err(rustls::Error::General("MTA certificate changed".into()));
        }
        Ok(ServerCertVerified::assertion())
    }
    fn verify_tls12_signature(
        &self,
        m: &[u8],
        c: &CertificateDer<'_>,
        s: &DigitallySignedStruct,
    ) -> std::result::Result<HandshakeSignatureValid, rustls::Error> {
        verify_tls12_signature(m, c, s, &provider().signature_verification_algorithms)
    }
    fn verify_tls13_signature(
        &self,
        m: &[u8],
        c: &CertificateDer<'_>,
        s: &DigitallySignedStruct,
    ) -> std::result::Result<HandshakeSignatureValid, rustls::Error> {
        verify_tls13_signature(m, c, s, &provider().signature_verification_algorithms)
    }
    fn supported_verify_schemes(&self) -> Vec<SignatureScheme> {
        provider()
            .signature_verification_algorithms
            .supported_schemes()
    }
}

pub fn mime(paths: &[PathBuf]) -> &'static str {
    if paths.iter().all(MediaTypes::is_image) {
        if paths.len() == 1
            && paths[0]
                .extension()
                .is_some_and(|x| x.eq_ignore_ascii_case("png"))
        {
            "image/png"
        } else {
            "image/jpeg"
        }
    } else if paths.iter().all(MediaTypes::is_motion) {
        "video/mp4"
    } else {
        "*/*"
    }
}

fn send<S: Read + Write>(ws: &mut WebSocket<S>, s: impl Into<String>) -> Result<()> {
    ws.send(Message::Text(s.into().into()))?;
    Ok(())
}
fn read<S: Read + Write>(ws: &mut WebSocket<S>) -> Result<(String, u32, String, Value)> {
    loop {
        let msg = ws.read()?;
        if msg.is_close() {
            return Err("closed".into());
        }
        if !msg.is_text() {
            continue;
        }
        let text = msg.to_text()?;
        if text.len() > 65536 {
            return Err("control message too large".into());
        }
        let (head, body) = text.split_once('?').unwrap_or((text, ""));
        let mut fields = head.splitn(3, ':');
        let kind = fields.next().ok_or("no command")?;
        let idx = fields.next().ok_or("no index")?.parse()?;
        let act = fields.next().ok_or("no action")?;
        return Ok((
            kind.into(),
            idx,
            act.into(),
            if body.is_empty() {
                Value::Null
            } else {
                serde_json::from_str(body)?
            },
        ));
    }
}

fn copy(
    job: &Job,
    mut src: impl Read,
    mut dst: impl Write,
    limit: u64,
    mut progress: impl FnMut(u64),
) -> Result<()> {
    let mut buf = vec![0u8; 128 * 1024];
    let mut done = 0;
    while done < limit {
        job.check()?;
        let len = (limit - done).min(buf.len() as u64) as usize;
        let n = src.read(&mut buf[..len])?;
        if n == 0 {
            return Err("truncated payload".into());
        }
        dst.write_all(&buf[..n])?;
        done += n as u64;
        progress(done)
    }
    Ok(())
}

fn archive(job: &Job, files: &[PathBuf]) -> Result<fs::File> {
    let mut zip = ZipWriter::new(tempfile::tempfile()?);
    let mut names = std::collections::HashSet::new();
    for path in files {
        let name = path
            .file_name()
            .ok_or("missing file name")?
            .to_string_lossy();
        let mut unique = name.to_string();
        let mut i = 1;
        while !names.insert(unique.to_lowercase()) {
            unique = format!("{i}-{name}");
            i += 1;
        }
        let mut f = fs::File::open(path)?;
        let meta = f.metadata()?;
        if !meta.is_file() {
            return Err("not a file".into());
        }
        zip.start_file(
            unique,
            SimpleFileOptions::default()
                .compression_method(CompressionMethod::Stored)
                .large_file(meta.len() >= u32::MAX as u64),
        )?;
        copy(job, &mut f, &mut zip, meta.len(), |_| {})?;
    }
    let mut f = zip.finish()?;
    f.rewind()?;
    Ok(f)
}
fn unpack(job: &Job, f: fs::File, folder: &Path, count: usize, size: u64) -> Result<Vec<String>> {
    let mut zip = ZipArchive::new(f)?;
    if zip.len() > 20000 {
        return Err("too many ZIP entries".into());
    }
    fs::create_dir_all(folder)?;
    let mut staged = Vec::new();
    let mut remaining = size;
    for i in 0..zip.len() {
        job.check()?;
        let mut entry = zip.by_index(i)?;
        if entry.is_dir() {
            continue;
        }
        if entry.is_symlink() || staged.len() >= count {
            return Err("unexpected ZIP entry".into());
        }
        let path = entry.enclosed_name().ok_or("invalid ZIP path")?;
        let name = path
            .file_name()
            .ok_or("invalid ZIP name")?
            .to_string_lossy()
            .into_owned();
        let len = entry.size();
        remaining = remaining.checked_sub(len).ok_or("unexpected ZIP size")?;
        let mut temp = AtomicTempFile::new(folder, len, false)?;
        copy(job, &mut entry, &mut temp, len, |_| {})?;
        // Read to EOF to force the ZIP CRC check, including for empty entries.
        if entry.read(&mut [0u8; 1])? != 0 {
            return Err("unexpected ZIP data".into());
        }
        staged.push((temp, name));
    }
    if staged.len() != count || remaining != 0 {
        return Err("ZIP manifest mismatch".into());
    }
    job.check()?;
    staged
        .into_iter()
        .map(|(temp, name)| {
            Ok(temp
                .commit(&name)?
                .file_name()
                .unwrap()
                .to_string_lossy()
                .into_owned())
        })
        .collect()
}

fn accept(
    listener: &TcpListener,
    job: &Job,
    tls: Arc<ServerConfig>,
    peer: Option<std::net::IpAddr>,
) -> Result<StreamOwned<ServerConnection, TcpStream>> {
    let until = Instant::now() + Duration::from_secs(75);
    loop {
        job.check()?;
        if Instant::now() > until {
            return Err("connection timeout".into());
        }
        match listener.accept() {
            Ok((s, addr)) => {
                if peer.is_some_and(|p| p != addr.ip()) {
                    continue;
                }
                s.set_nonblocking(false)?;
                return Ok(StreamOwned::new(
                    ServerConnection::new(tls)?,
                    job.socket(s)?,
                ));
            }
            Err(e) if e.kind() == io::ErrorKind::WouldBlock => {
                thread::sleep(Duration::from_millis(25))
            }
            Err(e) => return Err(e.into()),
        }
    }
}
fn headers(stream: &mut impl Read) -> Result<Vec<String>> {
    let mut bytes = Vec::new();
    while bytes.len() < 16384 {
        let mut b = [0u8; 1];
        stream.read_exact(&mut b)?;
        bytes.push(b[0]);
        if bytes.ends_with(b"\r\n\r\n") {
            return Ok(String::from_utf8(bytes)?
                .lines()
                .map(String::from)
                .collect());
        }
    }
    Err("HTTP header too large".into())
}
pub fn serve(
    listener: TcpListener,
    job: &Job,
    name: &str,
    files: &[PathBuf],
    connected: &AtomicBool,
) -> Result<&'static str> {
    if files.is_empty() || files.len() > 10000 {
        return Err("invalid file count".into());
    }
    listener.set_nonblocking(true)?;
    let c = rcgen::generate_simple_self_signed(vec!["nekodrop.local".into()])?;
    let tls = Arc::new(
        ServerConfig::builder_with_provider(Arc::new(provider()))
            .with_safe_default_protocol_versions()?
            .with_no_client_auth()
            .with_single_cert(
                vec![c.cert.der().clone()],
                PrivatePkcs8KeyDer::from(c.key_pair.serialize_der()).into(),
            )?,
    );
    let task = uuid::Uuid::new_v4().simple().to_string();
    let mut size = 0u64;
    for f in files {
        size = size
            .checked_add(f.metadata()?.len())
            .ok_or("size overflow")?;
    }
    let req = json!({"id":task,"senderId":&task[..12],"senderName":name,"fileName":files[0].file_name().ok_or("no file")?.to_string_lossy(),"fileCount":files.len(),"number":files.len().to_string(),"totalSize":size,"mimeType":mime(files),"wlan":true});
    let stream = accept(&listener, job, tls.clone(), None)?;
    let ip = stream.sock.peer_addr()?.ip();
    let mut ws = tungstenite::accept_hdr(
        stream,
        |req: &tungstenite::handshake::server::Request, res| {
            if req.uri().path() == "/websocket" {
                Ok(res)
            } else {
                Err(tungstenite::http::Response::builder()
                    .status(404)
                    .body(None)
                    .unwrap())
            }
        },
    )
    .map_err(|_| "invalid websocket upgrade")?;
    connected.store(true, Ordering::Release);
    send(&mut ws, "action:0:wlanBandwidth?{}")?;
    let mut state = 0;
    for _ in 0..32 {
        let (kind, i, act, body) = read(&mut ws)?;
        match (kind.as_str(), act.as_str()) {
            ("ack", "wlanBandwidth") if state == 0 => {
                send(
                    &mut ws,
                    r#"action:1:versionNegotiation?{"versions":[1],"version":1}"#,
                )?;
                state = 1;
            }
            ("ack", "versionNegotiation") if state == 1 => {
                send(&mut ws, format!("action:2:sendRequest?{req}"))?;
                state = 2;
            }
            ("ack", "sendRequest") if state == 2 => {
                let mut http = accept(&listener, job, tls.clone(), Some(ip))?;
                let h = headers(&mut http)?;
                if h[0] != format!("GET /download?taskId={task} HTTP/1.1") {
                    http.write_all(b"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n")?;
                    return Err("wrong download task".into());
                }
                let file = archive(job, files)?;
                let len = file.metadata()?.len();
                write!(http,"HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nContent-Length: {len}\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n")?;
                copy(job, file, &mut http, len, |done| {
                    job.event(json!({"event":"send","state":"sending","done":done,"total":len}))
                })?;
                http.flush()?;
                http.conn.send_close_notify();
                let _ = http.flush();
                state = 3;
            }
            ("action", "status") => {
                if body["taskId"].as_str().is_some_and(|v| v != task) {
                    return Err("wrong status task".into());
                }
                send(&mut ws, format!("ack:{i}:status?{body}"))?;
                return match body["type"].as_i64() {
                    Some(1) if state == 3 => Ok("sent"),
                    Some(3) => Ok("declined"),
                    _ => Err("transfer failed".into()),
                };
            }
            ("action", "cancel") => return Ok("cancelled"),
            _ => {}
        }
    }
    Err("incomplete negotiation".into())
}
pub fn receive(addr: SocketAddrV4, job: &Job, sender: &str, folder: &Path) -> Result<bool> {
    let cfg = Arc::new(
        ClientConfig::builder_with_provider(Arc::new(provider()))
            .with_safe_default_protocol_versions()?
            .dangerous()
            .with_custom_certificate_verifier(Arc::new(PeerCert::default()))
            .with_no_client_auth(),
    );
    let connect = || -> Result<_> {
        let tcp = TcpStream::connect_timeout(&addr.into(), Duration::from_secs(5))?;
        Ok(StreamOwned::new(
            ClientConnection::new(cfg.clone(), ServerName::IpAddress((*addr.ip()).into()))?,
            job.socket(tcp)?,
        ))
    };
    let (mut ws, _) = tungstenite::client(format!("wss://{addr}/websocket"), connect()?)
        .map_err(|_| "websocket unavailable")?;
    send(&mut ws, r#"ack:0:wlanBandwidth?{"speed":"0.00"}"#)?;
    for _ in 0..32 {
        let (kind, idx, act, body) = read(&mut ws)?;
        if kind != "action" {
            continue;
        }
        let ack = format!("ack:{idx}:{act}");
        match act.as_str() {
            "wlanBandwidth" => send(&mut ws, format!(r#"{ack}?{{"speed":"0.00"}}"#))?,
            "versionNegotiation" => {
                send(&mut ws, format!(r#"{ack}?{{"version":1,"threadLimit":1}}"#))?
            }
            "cancel" => return Err("cancelled".into()),
            "sendRequest" => {
                let task = body["id"]
                    .as_str()
                    .or_else(|| body["taskId"].as_str())
                    .filter(|s| {
                        !s.is_empty()
                            && s.len() <= 256
                            && s.bytes()
                                .all(|b| b.is_ascii_alphanumeric() || b"-_.".contains(&b))
                    })
                    .ok_or("invalid task")?;
                let count = body["fileCount"]
                    .as_u64()
                    .filter(|v| (1..=10000).contains(v))
                    .ok_or("bad file count")? as usize;
                let size = body["totalSize"].as_u64().ok_or("missing size")?;
                let files:Vec<_>=(0..count).map(|i|json!({"name":if i==0{body["fileName"].as_str().unwrap_or("file").to_owned()}else{format!("file_{i}")},"type":body["mimeType"].as_str().unwrap_or("*/*")})).collect();
                job.event(json!({"event":"asked","sender":sender,"model":"Android","files":files,"total":size,"waits":true,"contact":false}));
                let until = Instant::now() + Duration::from_secs(45);
                while job.answer.lock().unwrap().is_none() && Instant::now() < until {
                    job.check()?;
                    thread::sleep(Duration::from_millis(40))
                }
                if *job.answer.lock().unwrap() != Some(true) {
                    let response = json!({"taskId":task,"id":task,"type":3,"reason":"user refuse"});
                    send(&mut ws, format!("action:101:status?{response}"))?;
                    return Ok(false);
                }
                send(&mut ws, ack)?;
                let mut http = connect()?;
                write!(http,"GET /download?taskId={task} HTTP/1.1\r\nHost: {addr}\r\nConnection: close\r\n\r\n")?;
                http.flush()?;
                let h = headers(&mut http)?;
                if h[0].split_whitespace().nth(1) != Some("200") {
                    return Err("download refused".into());
                }
                let len = h
                    .iter()
                    .filter_map(|s| s.split_once(':'))
                    .find(|(k, _)| k.eq_ignore_ascii_case("content-length"))
                    .ok_or("missing archive size")?
                    .1
                    .trim()
                    .parse::<u64>()?;
                if len > size.saturating_add(1048576 + count as u64 * 65536) {
                    return Err("oversized archive".into());
                }
                let mut tmp = tempfile::tempfile()?;
                copy(job, &mut http, &mut tmp, len, |done| {
                    job.event(json!({"event":"incoming","done":done,"total":len}))
                })?;
                tmp.rewind()?;
                let names = unpack(job, tmp, folder, count, size)?;
                job.event(json!({"event":"stored","folder":folder,"names":names}));
                let response = json!({"id":task,"taskId":task,"type":1,"reason":"ok"});
                let _ = send(&mut ws, format!("action:100:status?{response}"));
                return Ok(true);
            }
            _ => send(&mut ws, ack)?,
        }
    }
    Err("no transfer request".into())
}
