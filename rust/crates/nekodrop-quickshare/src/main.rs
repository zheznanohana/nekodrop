// SPDX-License-Identifier: GPL-2.0-only
//! CLI entrypoint for `nekodrop-quickshare` (NPP-User v3 + legacy bridge CLI).

use nekodrop_plugin_sdk::{dispatch_message, NekoDropPlugin, PluginContext, PluginLaunchOptions};
use nekodrop_quickshare::{selftest, Config, Engine, DEFAULT_PORT};
use serde_json::Value;
use std::io::{self, BufRead};
use std::path::PathBuf;
use std::sync::Arc;
use tokio::net::TcpListener;

struct Plugin {
    engine: Arc<Engine>,
    config: Config,
    jobs: Vec<tokio::task::JoinHandle<()>>,
}

impl NekoDropPlugin for Plugin {
    fn on_config(&mut self, _: &PluginContext, v: &Value) {
        let nonblank = |key: &str| v[key].as_str().map(str::trim).filter(|s| !s.is_empty());
        if let Some(s) = nonblank("deviceName").or_else(|| nonblank("name")) {
            self.config.name = s.into();
        }
        if let Some(s) = nonblank("saveFolder").or_else(|| nonblank("folder")) {
            self.config.folder = s.into();
        }
        if let Some(on) = v["discoverable"].as_bool() {
            self.config.discoverable = on;
        }
        if let Some(on) = v["takeAll"].as_bool() {
            self.config.take_all = on;
        }
        if let (Some(port), Some(token)) = (v["btProxyPort"].as_u64(), v["btProxyToken"].as_str()) {
            self.config.bt_proxy_port = u16::try_from(port).unwrap_or_default();
            self.config.bt_proxy_token = token.to_owned();
        }
        self.engine.configure(self.config.clone());
    }

    fn on_send(&mut self, _: &PluginContext, id: &str, peer: &str, files: &[String]) {
        self.jobs.push(self.engine.send_files(id, peer, files));
    }

    fn on_send_urls(&mut self, _: &PluginContext, id: &str, peer: &str, urls: &[String]) {
        self.jobs.push(self.engine.send_urls(id, peer, urls));
    }

    fn on_answer(&mut self, _: &PluginContext, id: &str, accept: bool) {
        self.engine.answer(id, accept);
    }

    fn on_cancel(&mut self, _: &PluginContext, id: &str) {
        self.engine.cancel(id);
    }

    fn on_look(&mut self, _: &PluginContext, on: bool) {
        self.engine.look(on);
    }
}

#[tokio::main]
async fn main() -> Result<(), Box<dyn std::error::Error>> {
    let raw_args: Vec<String> = std::env::args()
        .skip(1)
        .map(|a| match a.as_str() {
            "--outdir" => "--folder".into(),
            _ if a.starts_with("--outdir=") => a.replacen("--outdir=", "--folder=", 1),
            _ => a,
        })
        .collect();
    let opts = PluginLaunchOptions::parse(&raw_args);
    let mut address = opts.address.clone();
    let mut port = DEFAULT_PORT;
    let mut bt_proxy_port: u16 = 0;
    let mut take_all = false;
    let mut extra = opts.extra_args.iter();
    while let Some(arg) = extra.next() {
        match arg.as_str() {
            "--selftest" => {
                selftest::run().await?;
                println!(r#"{{"quickshare_selftest":"passed"}}"#);
                return Ok(());
            }
            "--address" => {
                if let Some(v) = extra.next() {
                    address = v.clone();
                }
            }
            "--port" => {
                if let Some(v) = extra.next() {
                    port = v.parse()?;
                }
            }
            "--bt-proxy" => {
                if let Some(v) = extra.next() {
                    bt_proxy_port = v.parse()?;
                }
            }
            "--take-all" => take_all = true,
            _ => {
                if let Some(v) = arg.strip_prefix("--address=") {
                    address = v.into();
                } else if let Some(v) = arg.strip_prefix("--port=") {
                    port = v.parse()?;
                } else if let Some(v) = arg.strip_prefix("--bt-proxy=") {
                    bt_proxy_port = v.parse()?;
                }
            }
        }
    }

    let name = if opts.device_name.is_empty() {
        std::env::var("COMPUTERNAME").unwrap_or_else(|_| "nekodrop".into())
    } else {
        opts.device_name
    };
    let folder = if opts.save_folder.is_empty() {
        nekodrop_quickshare::engine::default_save_folder()
    } else {
        PathBuf::from(opts.save_folder)
    };
    std::fs::create_dir_all(&folder)?;

    let mut cfg = Config::new(name, folder);
    cfg.address = address;
    cfg.bt_proxy_port = bt_proxy_port;
    cfg.bt_proxy_token = std::env::var("NEKODROP_QUICKSHARE_BT_TOKEN").unwrap_or_default();
    cfg.take_all = take_all;

    let listener = TcpListener::bind(("0.0.0.0", port)).await?;
    let listen_port = listener.local_addr()?.port();
    let (engine, mut events) = Engine::new(cfg.clone(), listen_port);

    let ctx = PluginContext::new(io::stdout(), io::stderr());
    let out = ctx.clone();
    let writer = tokio::spawn(async move {
        while let Some(ev) = events.recv().await {
            out.send_json(&ev)?;
        }
        Ok::<_, io::Error>(())
    });
    let server = tokio::spawn(engine.clone().serve(listener));
    let bluetooth = TcpListener::bind(("127.0.0.1", 0)).await?;
    let rx_port = bluetooth.local_addr()?.port();
    let bt_server = tokio::spawn(engine.clone().serve_bluetooth(bluetooth));

    let (cmd_tx, mut cmd_rx) = tokio::sync::mpsc::unbounded_channel::<String>();
    std::thread::spawn(move || {
        for line in io::stdin().lock().lines().map_while(Result::ok) {
            if cmd_tx.send(line).is_err() {
                break;
            }
        }
    });

    let mut plugin = Plugin {
        engine: engine.clone(),
        config: cfg,
        jobs: Vec::new(),
    };
    while let Some(line) = cmd_rx.recv().await {
        if let Ok(val) = serde_json::from_str::<Value>(line.trim()) {
            match val.get("do").and_then(|v| v.as_str()) {
                Some("quit") => break,
                Some("ble_peer") => {
                    let eid = val["id"].as_str().unwrap_or("");
                    let pname = val["name"].as_str().unwrap_or("");
                    let mac = val["mac"].as_str().unwrap_or("");
                    let dtype = val["type"].as_u64().unwrap_or(1) as u8;
                    engine.on_ble_peer(eid, pname, mac, dtype);
                }
                _ => {
                    let _ = dispatch_message(&mut plugin, &ctx, &val);
                    if val["do"] == "config" && val["values"]["btProxyPort"].is_number() {
                        ctx.send_json(&serde_json::json!({"event":"bt_ready","port":rx_port}))?;
                    }
                }
            }
        }
    }

    bt_server.abort();
    server.abort();
    for j in plugin.jobs {
        j.abort();
    }
    writer.abort();
    Ok(())
}
