// SPDX-License-Identifier: GPL-2.0-only
//! One per-user runtime per daemon. RPC framing and process I/O stay outside.
use crate::{
    history::{TransferHistory, TransferRecord},
    persistence::{AppPaths, SettingsRepository},
    plugin_host::{sanitize_service_state, PluginHost},
    protocols::{ProtocolHost, ProtocolSpec},
    service_link::ServiceLink,
    settings::Settings,
    transport::{Launch, Tasks},
};
use serde_json::{json, Value};
use std::{
    collections::HashMap,
    io,
    path::Path,
    sync::{Arc, Mutex},
};
use tokio::{
    sync::{broadcast, watch},
    task::JoinHandle,
};

struct Hosts {
    protocols: ProtocolHost,
    gates: HashMap<String, Arc<tokio::sync::Mutex<()>>>,
    plugins: PluginHost,
    applied: Option<Settings>,
    service_state: Option<Value>,
}

impl Hosts {
    fn apply(&mut self, settings: Settings) {
        if self.applied.as_ref() != Some(&settings) {
            self.protocols.apply(&settings);
            self.applied = Some(settings);
        }
    }

    fn service_changed(&mut self, state: Option<Value>) {
        self.protocols
            .notify_service_state(state.clone().unwrap_or_default());
        for plugin in &self.plugins.engines {
            plugin.notify_service_state(state.as_ref().unwrap_or(&Value::Null));
        }
        self.service_state = state;
    }

    fn detach_plugins(&self) {
        for engine in &self.plugins.engines {
            engine.detach_worker();
        }
    }
}

pub struct CoreRuntime {
    paths: AppPaths,
    settings: SettingsRepository,
    hosts: Arc<Mutex<Hosts>>,
    events: broadcast::Sender<Value>,
    tasks: Tasks,
    service: Option<ServiceLink>,
    listener: Option<JoinHandle<()>>,
}

impl CoreRuntime {
    /// Production startup runs inside Tokio. Offline initialization needs no service.
    pub fn open() -> io::Result<Self> {
        let mut runtime = Self::new(AppPaths::discover()?, Vec::new());
        let service = ServiceLink::observe_default();
        runtime.listen(service.subscribe_state());
        runtime.service = Some(service);
        Ok(runtime)
    }

    pub fn new(paths: AppPaths, specs: Vec<ProtocolSpec>) -> Self {
        let settings = SettingsRepository(paths.settings.clone());
        let mut hosts = Hosts {
            protocols: ProtocolHost::new(specs),
            gates: HashMap::new(),
            plugins: PluginHost::load(&paths.plugins),
            applied: None,
            service_state: None,
        };
        // Keep diagnostics available on corrupt settings, without starting engines on defaults.
        if let Ok(initial) = settings.load() {
            hosts.apply(initial);
        }
        Self {
            paths,
            settings,
            hosts: Arc::new(Mutex::new(hosts)),
            // Room for bursts of worker log lines: a lagging client has to resync.
            events: broadcast::channel(4096).0,
            tasks: Tasks::default(),
            service: None,
            listener: None,
        }
    }

    fn listen(&mut self, mut states: watch::Receiver<Option<Value>>) {
        let hosts = self.hosts.clone();
        let events = self.events.clone();
        self.listener = Some(tokio::spawn(async move {
            loop {
                {
                    let state = states
                        .borrow_and_update()
                        .as_ref()
                        .map(sanitize_service_state);
                    let mut hosts = hosts.lock().unwrap();
                    if hosts.service_state != state {
                        hosts.service_changed(state);
                        let _ = events
                            .send(json!({"event":"service.changed","data":hosts.service_state}));
                    }
                }
                if states.changed().await.is_err() {
                    break;
                }
            }
        }));
    }

    pub fn subscribe(&self) -> broadcast::Receiver<Value> {
        self.events.subscribe()
    }

    pub fn status(&self) -> Value {
        let hosts = self.hosts.lock().unwrap();
        let mut names = hosts.protocols.live_names();
        names.retain(|name| hosts.protocols.get(name).is_some_and(|e| e.online()));
        names.sort_unstable();
        json!({
            "settingsLoaded":hosts.applied.is_some(),
            "protocols":names,
            "plugins":hosts.plugins.engines.len(),
            "brokenPlugins":hosts.plugins.broken.len(),
            "serviceConnected":self.service.as_ref().is_some_and(ServiceLink::is_connected),
            "serviceState":hosts.service_state,
        })
    }

    pub fn settings(&self) -> io::Result<Settings> {
        let mut hosts = self.hosts.lock().unwrap();
        let settings = self.settings.load()?;
        hosts.apply(settings.clone());
        Ok(settings)
    }

    pub fn update_settings(&self, patch: &Value) -> io::Result<()> {
        let mut hosts = self.hosts.lock().unwrap();
        let saved = self.settings.update_and_load(patch)?;
        hosts.apply(saved);
        let _ = self
            .events
            .send(json!({"event":"settings.changed","data":{}}));
        Ok(())
    }

    pub fn protocol(&self, method: &str, params: &Value) -> Result<Value, String> {
        let name = params["protocol"].as_str().ok_or("protocol required")?;
        let mut hosts = self.hosts.lock().unwrap();
        if method == "protocol.stop" {
            hosts.protocols.remove(name);
            return Ok(json!({"stopping":true}));
        }
        if method == "protocol.start" {
            tokio::runtime::Handle::try_current().map_err(|_| "async runtime required")?;
            let mut settings = self.settings.load().map_err(|e| e.to_string())?;
            let plugin = hosts
                .plugins
                .engines
                .iter()
                .find(|p| p.protocol_name() == name)
                .cloned();
            if plugin.is_none()
                && !matches!(
                    name,
                    "airdrop"
                        | "localsend"
                        | "quickshare"
                        | "huaweishare"
                        | "mta"
                        | "xiaomi"
                        | "xiaomi-lyra"
                )
            {
                return Err("unknown protocol".into());
            }
            let launch = Launch {
                name: name.into(),
                app: self
                    .paths
                    .plugins
                    .parent()
                    .ok_or("missing application path")?
                    .into(),
                plugin,
                events: self.events.clone(),
                tasks: self.tasks.clone(),
                gate: hosts.gates.entry(name.into()).or_default().clone(),
            };
            // Explicitly requested from the QR dialog before settings are saved.
            // This copy is scoped to the live worker and never persisted.
            if name == "xiaomi" && params["qrPreview"] == true {
                settings.xiaomi_share_on = true;
            }
            if !launch.enabled(&settings) {
                return Err("protocol disabled".into());
            }
            if !launch.program().is_file() {
                return Err("protocol executable unavailable".into());
            }
            if name == "airdrop"
                && crate::airdrop_engine::ensure_service_id(&mut settings.service_id)
            {
                settings = self
                    .settings
                    .update_and_load(&json!({"ServiceId":settings.service_id}))
                    .map_err(|e| e.to_string())?;
                let _ = self
                    .events
                    .send(json!({"event":"settings.changed","data":{}}));
            }
            if let Some(folder) = params["folder"].as_str().filter(|s| !s.is_empty()) {
                settings.save_folder = folder.into();
            }
            if !hosts.protocols.contains(name) {
                hosts.protocols.add(launch.spec())?;
            }
            hosts.protocols.apply(&settings);
            hosts.applied = Some(settings);
            return Ok(json!({"requested":true}));
        }
        let engine = hosts.protocols.get(name).ok_or("protocol is not active")?;
        if method == "quickshare.proxy" && name == "quickshare" {
            let port = params["port"]
                .as_u64()
                .filter(|p| (1..=65535).contains(p))
                .ok_or("invalid proxy port")?;
            let token = params["token"]
                .as_str()
                .filter(|s| s.len() == 32 && s.bytes().all(|b| b.is_ascii_hexdigit()))
                .ok_or("invalid proxy token")?;
            engine.submit(
                &json!({"do":"config","values":{"btProxyPort":port,"btProxyToken":token}}),
            )?;
            return Ok(json!({"queued":true}));
        }
        if method == "quickshare.nudge" && name == "quickshare" {
            engine.submit(&json!({"do":"nudge"}))?;
            return Ok(json!({"queued":true}));
        }
        if method == "protocol.yield" {
            engine.set_radio_yield(params["on"].as_bool().ok_or("on required")?);
            return Ok(json!({"requested":true}));
        }
        if method == "protocol.look" {
            engine.look(params["on"].as_bool().ok_or("on required")?);
            return Ok(json!({"requested":true}));
        }
        let id = params["id"]
            .as_str()
            .filter(|id| !id.is_empty())
            .ok_or("id required")?;
        let cmd = match method {
            "quickshare.peer" if name == "quickshare" => json!({"do":"ble_peer","id":id,
                "name":params["name"],"type":params["type"],"mac":params["mac"]}),
            "plugin.reply" => {
                json!({"do":"reply","id":id,"ok":params["ok"].as_bool().ok_or("ok required")?,
                "error":params["error"].as_str(),"text":params["text"].as_str(),"button":params["button"].as_i64()})
            }
            "transfer.answer" => {
                json!({"do":"answer","id":id,"accept":params["accept"].as_bool().ok_or("accept required")?})
            }
            "transfer.cancel" => json!({"do":"cancel","id":id}),
            "transfer.send" => {
                let peer = params["peer"]
                    .as_str()
                    .filter(|p| !p.is_empty())
                    .ok_or("peer required")?;
                let urls = params.get("urls").is_some();
                if urls && params.get("files").is_some() {
                    return Err("choose files or urls".into());
                }
                let key = if urls { "urls" } else { "files" };
                let items = params[key]
                    .as_array()
                    .filter(|a| !a.is_empty())
                    .ok_or("empty payload")?;
                if !items.iter().all(|v| {
                    v.as_str().is_some_and(|s| {
                        if urls {
                            TransferHistory::is_web_url(s)
                        } else {
                            Path::new(s).is_absolute() && Path::new(s).is_file()
                        }
                    })
                }) {
                    return Err("invalid payload".into());
                }
                if urls && !hosts.protocols.supports_urls(name) {
                    return Err("URL sending unsupported".into());
                }
                let op = if urls && name != "airdrop" {
                    "send_urls"
                } else {
                    "send"
                };
                {
                    let mut command = json!({"do":op,"peer":peer,"id":id,(key):items});
                    if name == "airdrop" && !urls {
                        if let Some(icon) = params["icon"].as_str().filter(|s| s.len() <= 131072) {
                            command["icon"] = json!(icon);
                        }
                    }
                    command
                }
            }
            _ => return Err("unknown transfer operation".into()),
        };
        engine.submit(&cmd)?;
        Ok(json!({"queued":true}))
    }

    pub fn desktop_settings(&self) -> io::Result<Value> {
        Ok(Value::Object(self.settings.document()?))
    }

    pub fn save_desktop(&self, params: &Value) -> io::Result<()> {
        let mut hosts = self.hosts.lock().unwrap();
        let mut settings = self.settings.save_desktop(&params["settings"])?;
        if let Some(folder) = params["folder"].as_str() {
            settings.save_folder = folder.into();
        }
        hosts.apply(settings);
        let _ = self
            .events
            .send(json!({"event":"settings.changed","data":{}}));
        Ok(())
    }

    pub fn save_history(&self, items: &[TransferRecord]) -> io::Result<()> {
        TransferHistory::save(&self.paths.history, items)
    }

    pub async fn wait_stopped(&self, name: &str) {
        let gate = self.hosts.lock().unwrap().gates.get(name).cloned();
        if let Some(gate) = gate {
            drop(gate.lock().await);
        }
    }

    pub fn history(&self) -> Vec<TransferRecord> {
        TransferHistory::load(&self.paths.history)
    }

    pub fn plugins(&self, dir: Option<&Path>) -> Value {
        // A diagnostic scan must never replace the running plugin host.
        if let Some(dir) = dir {
            return catalog(&PluginHost::load(dir));
        }
        catalog(&self.hosts.lock().unwrap().plugins)
    }

    pub fn reload_plugins(&self) -> Value {
        let next = PluginHost::load(&self.paths.plugins);
        let mut hosts = self.hosts.lock().unwrap();
        let active: Vec<_> = hosts
            .plugins
            .engines
            .iter()
            .map(|p| p.protocol_name())
            .filter(|name| hosts.protocols.contains(name))
            .collect();
        for name in &active {
            hosts.protocols.remove(name);
        }
        hosts.detach_plugins();
        if let Some(state) = &hosts.service_state {
            for engine in &next.engines {
                engine.notify_service_state(state);
            }
        }
        hosts.plugins = next;
        let _ = self
            .events
            .send(json!({"event":"plugins.changed","data":{}}));
        let result = catalog(&hosts.plugins);
        drop(hosts);
        for name in active {
            if let Err(reason) = self.protocol("protocol.start", &json!({"protocol":name})) {
                let _ = self.events.send(
                    json!({"event":"protocol.failed","protocol":name,"data":{"reason":reason}}),
                );
            }
        }
        result
    }

    /// Consume the runtime so no commands can race shutdown.
    pub async fn shutdown(mut self) {
        if let Some(listener) = self.listener.take() {
            listener.abort();
            let _ = listener.await;
        }
        self.hosts.lock().unwrap().protocols.shutdown();
        let tasks = std::mem::take(&mut *self.tasks.lock().unwrap());
        for task in tasks {
            let _ = task.await;
        }
        if let Some(mut service) = self.service.take() {
            service.shutdown().await;
        }
    }
}

impl Drop for CoreRuntime {
    fn drop(&mut self) {
        if let Some(listener) = &self.listener {
            listener.abort();
        }
        let mut hosts = self.hosts.lock().unwrap_or_else(|e| e.into_inner());
        hosts.protocols.shutdown();
        hosts.detach_plugins();
    }
}

fn catalog(host: &PluginHost) -> Value {
    let items: Vec<Value> = host.engines.iter().map(|engine| {
        let manifest = &engine.manifest;
        json!({"id":manifest.id,"version":manifest.version,"api":manifest.api,"kind":manifest.kind})
    }).collect();
    json!({"plugins":items,"broken":host.broken})
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::protocols::{Readiness, ShareProtocol};
    use std::fs;
    use tokio::time::{timeout, Duration};

    #[derive(Default)]
    struct Probe(Mutex<Vec<String>>);
    impl ShareProtocol for Probe {
        fn apply(&self, s: &Settings) {
            self.0.lock().unwrap().push(s.language.clone());
        }
        fn stop(&self) {
            self.0.lock().unwrap().push("stop".into());
        }
        fn look(&self, _: bool) {}
        fn cancel(&self, _: &str) {}
        fn answer(&self, _: &str, _: bool) {}
        fn send_files(&self, _: &str, _: &str, _: &[String]) {}
        fn notify_service_state(&self, state: &Value) {
            self.0.lock().unwrap().push(state.to_string());
        }
    }

    fn spec(probe: Arc<Probe>) -> ProtocolSpec {
        ProtocolSpec {
            name: "probe".into(),
            enabled: Box::new(|s| s.local_send_on),
            owns_peer: Box::new(|_| false),
            owns_request: Box::new(|_| false),
            detect: Box::new(Readiness::yes),
            create: Box::new(move || probe.clone()),
            sends_urls: false,
            untrusted_names: false,
            resident: false,
        }
    }

    #[tokio::test]
    async fn applies_committed_changes_and_stops_each_instance_once() {
        let tmp = tempfile::tempdir().unwrap();
        let paths = AppPaths::new(tmp.path(), tmp.path());
        fs::write(&paths.settings, r#"{"Language":"en","LocalSendOn":true}"#).unwrap();
        let probe = Arc::new(Probe::default());
        let rt = CoreRuntime::new(paths, vec![spec(probe.clone())]);
        let mut events = rt.subscribe();
        assert_eq!(rt.status()["protocols"], json!(["probe"]));
        rt.settings().unwrap();
        assert!(rt.update_settings(&json!({"Language":42})).is_err());
        assert!(events.try_recv().is_err());
        rt.update_settings(&json!({"Language":"zh"})).unwrap();
        assert_eq!(events.try_recv().unwrap()["event"], "settings.changed");
        rt.update_settings(&json!({"LocalSendOn":false})).unwrap();
        assert_eq!(rt.status()["protocols"], json!([]));
        rt.update_settings(&json!({"LocalSendOn":true})).unwrap();
        rt.shutdown().await;
        assert_eq!(
            *probe.0.lock().unwrap(),
            ["en", "zh", "zh", "stop", "zh", "stop"]
        );
    }

    #[tokio::test]
    async fn observes_only_allowed_fields_and_clears_disconnected_state() {
        let tmp = tempfile::tempdir().unwrap();
        let paths = AppPaths::new(tmp.path(), tmp.path());
        fs::write(&paths.settings, r#"{"LocalSendOn":true}"#).unwrap();
        let probe = Arc::new(Probe::default());
        let mut rt = CoreRuntime::new(paths, vec![spec(probe.clone())]);
        let mut events = rt.subscribe();
        let (tx, rx) = watch::channel(None);
        rt.listen(rx);
        tx.send(Some(
            json!({"radio":"on","ssid":"private","password":"secret"}),
        ))
        .unwrap();
        let frame = timeout(Duration::from_secs(2), events.recv())
            .await
            .unwrap()
            .unwrap();
        assert_eq!(
            frame,
            json!({"event":"service.changed","data":{"do":"service_state","radio":"on"}})
        );
        assert_eq!(rt.status()["serviceState"], frame["data"]);
        assert_eq!(
            probe.0.lock().unwrap().last().unwrap(),
            &frame["data"].to_string()
        );
        tx.send(None).unwrap();
        assert_eq!(
            timeout(Duration::from_secs(2), events.recv())
                .await
                .unwrap()
                .unwrap()["data"],
            Value::Null
        );
        assert!(rt.status()["serviceState"].is_null());
        rt.shutdown().await;
        assert!(tx.is_closed());
        assert!(matches!(
            events.recv().await,
            Err(broadcast::error::RecvError::Closed)
        ));
    }

    #[tokio::test]
    async fn diagnostic_scans_are_isolated_until_reload() {
        let tmp = tempfile::tempdir().unwrap();
        let paths = AppPaths::new(tmp.path(), tmp.path());
        let plugins = paths.plugins.clone();
        fs::write(&paths.settings, "invalid").unwrap();
        let rt = CoreRuntime::new(paths, vec![]);
        assert_eq!(rt.status()["settingsLoaded"], false);
        fs::create_dir_all(plugins.join("broken")).unwrap();
        assert_eq!(
            rt.plugins(Some(&plugins))["broken"]
                .as_array()
                .unwrap()
                .len(),
            1
        );
        assert_eq!(rt.status()["brokenPlugins"], 0);
        let mut events = rt.subscribe();
        rt.reload_plugins();
        assert_eq!(events.try_recv().unwrap()["event"], "plugins.changed");
        assert_eq!(rt.status()["brokenPlugins"], 1);
        rt.shutdown().await;
    }
}
