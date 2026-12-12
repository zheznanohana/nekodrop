// SPDX-License-Identifier: GPL-2.0-only
use super::*;
use express::*;
use nekodrop_transfer::atomic::{AsyncAtomicTempFile, AtomicTempFile};
use std::collections::{BTreeMap, HashMap};
use tokio::{fs::File, net::TcpSocket, task::JoinSet};
use uuid::Uuid;

const IDLE: Duration = Duration::from_secs(120);
pub struct Job {
    pub id: String,
    pub local: Ipv4Addr,
    pub peer: Ipv4Addr,
    pub name: String,
    pub folder: PathBuf,
}
fn length(files: &[WireFileInfo]) -> Result<u64> {
    ensure(
        !files.is_empty() && files.len() <= 10000,
        "invalid file count",
    )?;
    Ok(files
        .iter()
        .try_fold(0u64, |n, f| n.checked_add(f.size()))
        .ok_or("size overflow")?)
}
fn envelope(tag: i32, msg: impl Message) -> FileSendEnvelope {
    msg!(FileSendEnvelope,tag:tag,version:1,body:msg.encode_to_vec())
}
async fn describe(p: &Path) -> Result<WireFileInfo> {
    let meta = tokio::fs::metadata(p).await?;
    ensure(meta.is_file(), "only files supported")?;
    let name = p
        .file_name()
        .and_then(|s| s.to_str())
        .ok_or("invalid name")?;
    let mut f = File::open(p).await?;
    let mut buf = vec![0; 256 * 1024];
    let mut hash = Sha256::new();
    loop {
        let n = f.read(&mut buf).await?;
        if n == 0 {
            break;
        }
        hash.update(&buf[..n])
    }
    Ok(
        msg!(WireFileInfo,name:name.into(),size:meta.len(),id:Uuid::new_v4().to_string(),hash:hex::encode(hash.finalize()),mime_type:"application/octet-stream".into()),
    )
}
impl Job {
    fn progress(&self, rx: bool, n: u64, total: u64) {
        emit(if rx {
            json!({"event":"incoming","id":self.id,"done":n,"total":total,"peer":self.peer,"address":self.peer})
        } else {
            json!({"event":"send","state":"sending","id":self.id,"done":n,"total":total})
        })
    }
    pub async fn send(&self, mut m: Media, paths: Vec<PathBuf>) -> Result<&'static str> {
        let h = m.recv(1).await?;
        let port = h.num(3)?.try_into()?;
        let key = h.get(4)?;
        let count = h.num(5)?;
        ensure(
            (1..=16).contains(&count) && port != 0 && key.len() == 16,
            "invalid MiExpress handshake",
        )?;
        let mut lanes = vec![];
        for _ in 0..count {
            let s = TcpSocket::new_v4()?;
            s.bind(SocketAddrV4::new(self.local, 0).into())?;
            lanes.push(
                timeout(
                    Duration::from_secs(10),
                    s.connect(SocketAddrV4::new(self.peer, port).into()),
                )
                .await??,
            )
        }
        let id = random_id() as i32;
        let mut request = msg!(FileSendRequestBody,request_id:id,device_name:self.name.clone(),job_id:Uuid::new_v4().to_string());
        for p in &paths {
            request.files.push(describe(p).await?)
        }
        let total = length(&request.files)?;
        m.envelope(envelope(1, request.clone())).await?;
        let reply = FileSendRequestResponseBody::decode(&m.body(2).await?[..])?;
        ensure(
            reply.request_id() == 0 || reply.request_id() == id,
            "wrong file request",
        )?;
        if reply.reject_reason() != 0 {
            return Ok("declined");
        }
        let mut done = 0;
        let mut last = Instant::now();
        for (i, (p, f)) in paths.iter().zip(&request.files).enumerate() {
            let stream = (i + 1) as u32;
            m.send(
                3,
                &[
                    int(1, stream),
                    long(2, f.size()),
                    bytes(3, &[]),
                    bytes(4, f.name().as_bytes()),
                    bytes(5, f.id().as_bytes()),
                ],
            )
            .await?;
            let begin = m.recv(4).await?;
            let mode = begin.num(2)?;
            ensure(
                begin.num(1)? == stream && matches!(mode, 1 | 2),
                "invalid stream begin",
            )?;
            let mut file = File::open(p).await?;
            let mut buf = vec![0; 65536];
            let mut offset = 0;
            let mut lane = 0;
            let mut digest = Sha256::new();
            loop {
                let n = file.read(&mut buf).await?;
                if n == 0 {
                    ensure(
                        offset == f.size() && hex::encode(digest.finalize()) == f.hash(),
                        "file changed while sending",
                    )?;
                    chunk(&mut lanes[lane], key, stream, offset, &[]).await?;
                    break;
                }
                ensure(offset + n as u64 <= f.size(), "file grew while sending")?;
                digest.update(&buf[..n]);
                chunk(&mut lanes[lane], key, stream, offset, &buf[..n]).await?;
                if mode == 2 {
                    lane = (lane + 1) % lanes.len()
                }
                offset += n as u64;
                done += n as u64;
                if last.elapsed().as_millis() >= 120 || done == total {
                    self.progress(false, done, total);
                    last = Instant::now()
                }
            }
            let end = m.recv(5).await?;
            ensure(
                end.num(1)? == stream && end.num(2)? == 1,
                "file not acknowledged",
            )?;
        }
        m.envelope(msg!(FileSendEnvelope,tag:7)).await?;
        let reply = FileSendCompleteResponseBody::decode(&m.body(8).await?[..])?;
        ensure(
            reply.request_id() == 0 || reply.request_id() == id,
            "wrong completion",
        )?;
        Ok("sent")
    }
    pub async fn receive(
        &self,
        mut m: Media,
        mut answer: watch::Receiver<Option<bool>>,
    ) -> Result<Vec<String>> {
        let listener = TcpListener::bind((self.local, 0)).await?;
        let key = rand::random::<[u8; 16]>();
        const LANES: u8 = 8;
        m.send(
            1,
            &[
                int(1, 1),
                int(2, 0),
                int(3, listener.local_addr()?.port() as u32),
                bytes(4, &key),
                tlv(1, 5, &[LANES]),
                tlv(1, 6, &[0]),
            ],
        )
        .await?;
        let offer = FileSendRequestBody::decode(&m.body(1).await?[..])?;
        let total = length(&offer.files)?;
        let mut files = HashMap::new();
        let mut list = vec![];
        for file in &offer.files {
            ensure(
                !file.id().is_empty()
                    && !file.name().is_empty()
                    && file.name().len() <= 4096
                    && files.insert(file.id(), file).is_none(),
                "invalid file offer",
            )?;
            list.push(json!({"name":file.name(),"size":file.size(),"type":file.mime_type()}))
        }
        emit(
            json!({"event":"asked","id":self.id,"sender":self.name,"model":"Xiaomi HyperOS","address":self.peer,"peer":self.peer,"waits":true,"files":list,"total":total}),
        );
        let accept = matches!(timeout(IDLE,answer.wait_for(|a|a.is_some())).await,Ok(Ok(v)) if *v==Some(true));
        m.envelope(envelope(2,msg!(FileSendRequestResponseBody,request_id:offer.request_id(),reject_reason:u64::from(!accept)))).await?;
        ensure(accept, "declined")?;
        let (tx, mut rx) = mpsc::channel(64);
        let mut readers = JoinSet::new();
        timeout(Duration::from_secs(30), async {
            while readers.len() < LANES as usize {
                let (mut s, addr) = listener.accept().await?;
                if addr.ip() != self.peer {
                    continue;
                }
                let tx = tx.clone();
                readers.spawn(async move {
                    loop {
                        let c = read_chunk(&mut s, &key).await;
                        let stop = c.is_err();
                        if tx.send(c).await.is_err() || stop {
                            break;
                        }
                    }
                });
            }
            Ok::<_, std::io::Error>(())
        })
        .await??;
        drop(tx);
        drop(listener);
        tokio::fs::create_dir_all(&self.folder).await?;
        let mut staged = vec![];
        let mut done = 0;
        while !files.is_empty() {
            let f = m.recv(3).await?;
            let stream = f.num(1)?;
            let file = files
                .remove(std::str::from_utf8(f.get(5)?)?)
                .ok_or("unoffered stream")?;
            ensure(f.size(2)? == file.size(), "file size changed")?;
            m.send(4, &[int(1, stream), int(2, 2)]).await?;
            let mut last = Instant::now();
            let temp = stage(&self.folder, &mut rx, stream, file, |n| {
                if last.elapsed().as_millis() > 120 || n == file.size() {
                    self.progress(true, done + n, total);
                    last = Instant::now()
                }
            })
            .await?;
            done += file.size();
            staged.push((temp, file.name()));
            m.send(5, &[int(1, stream), int(2, 1)]).await?;
        }
        m.body(7).await?;
        let mut saved = vec![];
        for (t, name) in staged {
            saved.push(
                t.commit(name)?
                    .file_name()
                    .ok_or("no file name")?
                    .to_string_lossy()
                    .into_owned(),
            )
        }
        m.envelope(envelope(
            8,
            msg!(FileSendCompleteResponseBody,request_id:offer.request_id()),
        ))
        .await?;
        Ok(saved)
    }
}
async fn stage(
    folder: &Path,
    rx: &mut mpsc::Receiver<Result<Chunk>>,
    id: u32,
    f: &WireFileInfo,
    mut progress: impl FnMut(u64),
) -> Result<AtomicTempFile> {
    let size = f.size();
    let mut eof = false;
    let mut pending = BTreeMap::<u64, Vec<u8>>::new();
    let mut buffered = 0;
    let mut tmp = AsyncAtomicTempFile::new(folder, size, true).await?;
    while !eof || tmp.bytes_written() < size {
        let c = timeout(IDLE, rx.recv()).await?.ok_or("lanes closed")??;
        let offset = c.offset;
        let end = offset
            .checked_add(c.data.len() as u64)
            .ok_or("offset overflow")?;
        ensure(
            c.id == id && offset >= tmp.bytes_written() && end <= size,
            "invalid stream range",
        )?;
        if c.data.is_empty() {
            ensure(!eof && offset == size, "premature EOF")?;
            eof = true;
            continue;
        }
        ensure(
            !pending
                .range(..end)
                .next_back()
                .is_some_and(|(&o, b)| o + b.len() as u64 > offset),
            "overlap",
        )?;
        buffered += c.data.len();
        ensure(
            buffered <= 64 * 1024 * 1024 && pending.len() < 8192,
            "too many out of order chunks",
        )?;
        pending.insert(offset, c.data);
        while let Some(b) = pending.remove(&tmp.bytes_written()) {
            buffered -= b.len();
            tmp.write_all(&b).await?;
            progress(tmp.bytes_written())
        }
    }
    let temp = tmp.finish().await?;
    ensure(
        f.hash().is_empty()
            || temp
                .sha256()
                .is_some_and(|h| h.eq_ignore_ascii_case(f.hash())),
        "Xiaomi hash mismatch",
    )?;
    Ok(temp)
}

#[tokio::test]
async fn loopback() -> Result<()> {
    let ip = Ipv4Addr::LOCALHOST;
    let socket = UdpSocket::bind((ip, 0)).await?;
    let addr = SocketAddrV4::new(ip, socket.local_addr()?.port());
    let dir = tempfile::tempdir()?;
    let src = dir.path().join("payload.bin");
    let empty = dir.path().join("zero.bin");
    let data = (0..1300001)
        .map(|n| ((n * 7) % 251) as u8)
        .collect::<Vec<_>>();
    std::fs::write(&src, &data)?;
    std::fs::write(&empty, [])?;
    let job = Job {
        id: "test".into(),
        name: "fixture".into(),
        local: ip,
        peer: ip,
        folder: dir.path().join("received"),
    };
    let (_, rx) = watch::channel(Some(true));
    let send = async {
        let m = Media::client(Link::connect(ip, addr).await?, [3; 32], 7).await?;
        ensure(job.send(m, vec![src, empty]).await? == "sent", "not sent")
    };
    let recv = async {
        let m = Media::server(Link::accept(socket, ip).await?, [3; 32], 7).await?;
        let names = job.receive(m, rx).await?;
        ensure(names.len() == 2, "wrong count")
    };
    timeout(Duration::from_secs(60), async {
        tokio::try_join!(send, recv)
    })
    .await??;
    assert_eq!(std::fs::read(job.folder.join("payload.bin"))?, data);
    assert_eq!(std::fs::metadata(job.folder.join("zero.bin"))?.len(), 0);
    Ok(())
}
