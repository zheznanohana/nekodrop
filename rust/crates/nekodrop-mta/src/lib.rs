// SPDX-License-Identifier: GPL-2.0-only
//! MTA v2: WinRT GATT discovery and negotiation, HTTPS ZIP payloads and WSS control.
use serde_json::{json, Value};
use std::{
    fs,
    io::{self, Read, Write},
    net::{Ipv4Addr, SocketAddrV4, TcpListener, TcpStream},
    path::{Path, PathBuf},
    sync::{
        atomic::{AtomicBool, Ordering},
        Arc, Mutex,
    },
    thread,
    time::{Duration, Instant},
};
type Result<T> = std::result::Result<T, Box<dyn std::error::Error + Send + Sync>>;
#[cfg(windows)]
mod bluetooth;
mod lan;
mod protocol;
pub mod selftest;

#[derive(Default)]
struct Job {
    id: String,
    stop: AtomicBool,
    answer: Mutex<Option<bool>>,
    sockets: Mutex<Vec<TcpStream>>,
    quiet: bool,
}
impl Job {
    fn event(&self, mut v: Value) {
        if !self.quiet {
            v["id"] = json!(self.id);
            println!("{v}")
        }
    }
    fn check(&self) -> Result<()> {
        if self.stop.load(Ordering::Acquire) {
            Err("cancelled".into())
        } else {
            Ok(())
        }
    }
    fn cancel(&self) {
        self.stop.store(true, Ordering::Release);
        for socket in self.sockets.lock().unwrap().iter() {
            let _ = socket.shutdown(std::net::Shutdown::Both);
        }
    }
    fn socket(&self, s: TcpStream) -> Result<TcpStream> {
        s.set_read_timeout(Some(Duration::from_secs(65)))?;
        s.set_write_timeout(Some(Duration::from_secs(30)))?;
        s.set_nodelay(true)?;
        self.sockets.lock().unwrap().push(s.try_clone()?);
        self.check()?;
        Ok(s)
    }
}
pub fn run() -> Result<()> {
    #[cfg(windows)]
    {
        bluetooth::run()
    }
    #[cfg(not(windows))]
    {
        Err("MTA needs WinRT".into())
    }
}
