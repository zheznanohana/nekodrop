// SPDX-License-Identifier: GPL-2.0-only
//! CLI entrypoint for `nekodrop-xiaomi` (`NPP-User v3`).

use nekodrop_plugin_sdk::{dispatch_message, NekoDropPlugin, PluginContext, PluginLaunchOptions};
use nekodrop_xiaomi::{selftest, Config, Engine};
use serde_json::Value;
use std::io::{self, BufRead};
use std::net::{IpAddr, Ipv4Addr};
use std::path::PathBuf;
use std::sync::Arc;

struct Plugin {
    engine: Arc<Engine>,
    config: Config,
    jobs: Vec<tokio::task::JoinHandle<()>>,
}

impl NekoDropPlugin for Plugin {
    fn on_config(&mut self, _: &PluginContext, v: &Value) {
        let nonblank = |k: &str| v[k].as_str().map(str::trim).filter(|s| !s.is_empty());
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
        self.engine.configure(self.config.clone());
    }

    fn on_send(&mut self, _: &PluginContext, id: &str, peer: &str, files: &[String]) {
        self.jobs.push(self.engine.send_files(id, peer, files));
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
    let raw_args: Vec<String> = std::env::args().skip(1).collect();
    let opts = PluginLaunchOptions::parse(&raw_args);
    let mut take_all = false;
    for arg in &opts.extra_args {
        match arg.as_str() {
            "--selftest" => {
                selftest::run().await?;
                println!(r#"{{"xiaomi_selftest":"passed"}}"#);
                return Ok(());
            }
            "--take-all" => take_all = true,
            _ => {}
        }
    }

    let name = if opts.device_name.is_empty() {
        std::env::var("COMPUTERNAME").unwrap_or_else(|_| "nekodrop".into())
    } else {
        opts.device_name
    };
    let folder = if opts.save_folder.is_empty() {
        nekodrop_xiaomi::engine::default_save_folder()
    } else {
        PathBuf::from(opts.save_folder)
    };
    std::fs::create_dir_all(&folder)?;

    let mut cfg = Config::new(name, folder);
    cfg.take_all = take_all;
    if !opts.address.is_empty() { cfg.host = opts.address; }

    let listener = Engine::bind_listener(IpAddr::V4(Ipv4Addr::UNSPECIFIED), None).await?;
    let (engine, mut events) = Engine::new(cfg.clone(), listener.local_addr()?.port());
    let ctx = PluginContext::new(io::stdout(), io::stderr());
    let out = ctx.clone();
    let writer = tokio::spawn(async move {
        while let Some(ev) = events.recv().await {
            out.send_json(&ev)?;
        }
        Ok::<_, io::Error>(())
    });
    let server = tokio::spawn(engine.clone().serve(listener));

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
                Some("pair_qr") => {
                    if let Some(uri) = val.get("uri").and_then(Value::as_str) {
                        let _ = engine.pair_from_qr(uri);
                    }
                }
                _ => {
                    let _ = dispatch_message(&mut plugin, &ctx, &val);
                }
            }
        }
    }

    server.abort();
    for j in plugin.jobs {
        j.abort();
    }
    writer.abort();
    Ok(())
}
