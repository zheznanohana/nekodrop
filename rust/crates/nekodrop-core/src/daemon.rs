// SPDX-License-Identifier: GPL-2.0-only
//! Resident middle-layer JSON-Lines daemon dispatcher (`nekodrop-cli daemon`).
//!
//! Allows the thin WPF UI shell (`RustCoreBridge.cs`) to drive `nekodrop-core`
//! over a single long-lived `stdin`/`stdout` JSON-Lines session without FFI
//! lifetime hazards.

use crate::history::TransferHistory;
use crate::plugin_host::PluginHost;
use crate::plugin_runtime;
use crate::sandbox;
use crate::settings::Settings;
use crate::store;
use crate::system::{self, QuickMode};
use crate::updater::{self, NumericVersion};
use serde_json::{json, Value};
use std::path::PathBuf;

pub struct DaemonState {
    pub settings: Settings,
    pub history_path: PathBuf,
    pub plugins_dir: PathBuf,
}

impl Default for DaemonState {
    fn default() -> Self {
        Self {
            settings: Settings::default(),
            history_path: PathBuf::from("history.json"),
            plugins_dir: PathBuf::from("plugins"),
        }
    }
}

impl DaemonState {
    /// Handles one JSON-Lines RPC request `{"id": ..., "method": "...", "params": {...}}`
    /// and returns a JSON response `{"id": ..., "ok": true/false, "result": ... | "error": ...}`.
    pub fn handle_request(&mut self, req: &Value) -> Value {
        let id = req.get("id").cloned().unwrap_or(Value::Null);
        let method = req.get("method").and_then(Value::as_str).unwrap_or("");
        let params = req.get("params").cloned().unwrap_or_else(|| json!({}));

        match self.dispatch(method, &params) {
            Ok(result) => json!({ "id": id, "ok": true, "result": result }),
            Err(err) => json!({ "id": id, "ok": false, "error": err }),
        }
    }

    fn dispatch(&mut self, method: &str, params: &Value) -> Result<Value, String> {
        match method {
            "ping" => Ok(json!({ "pong": true, "version": env!("CARGO_PKG_VERSION") })),
            "settings.get" => serde_json::to_value(&self.settings).map_err(|e| e.to_string()),
            "settings.set" => {
                let next: Settings =
                    serde_json::from_value(params.clone()).map_err(|e| e.to_string())?;
                self.settings = next;
                Ok(json!({ "saved": true }))
            }
            "history.list" => {
                let items = TransferHistory::load(&self.history_path);
                serde_json::to_value(items).map_err(|e| e.to_string())
            }
            "sandbox.info" => {
                let module_id = params
                    .get("moduleId")
                    .and_then(Value::as_str)
                    .filter(|s| !s.trim().is_empty())
                    .ok_or_else(|| "moduleId is required".to_string())?;
                let fw = plugin_runtime::lan_firewall_spec(module_id);
                Ok(json!({
                    "moduleId": module_id,
                    "containerName": sandbox::container_name(module_id),
                    "containerSid": sandbox::derive_container_sid(module_id).ok(),
                    "firewallRule": fw,
                }))
            }
            "plugins.list" => {
                let dir = params
                    .get("dir")
                    .and_then(Value::as_str)
                    .map(PathBuf::from)
                    .unwrap_or_else(|| self.plugins_dir.clone());
                let host = PluginHost::load(&dir);
                let items: Vec<Value> = host
                    .engines
                    .iter()
                    .map(|e| {
                        json!({
                            "id": e.manifest.id,
                            "version": e.manifest.version,
                            "api": e.manifest.api,
                            "kind": e.manifest.kind,
                        })
                    })
                    .collect();
                Ok(json!({ "plugins": items, "broken": host.broken }))
            }
            "updater.parse" => {
                let current_raw = params
                    .get("currentVersion")
                    .and_then(Value::as_str)
                    .unwrap_or("0.0.0");
                let cur = NumericVersion::parse(current_raw)
                    .ok_or_else(|| format!("invalid currentVersion: {current_raw}"))?;
                let releases_json = params
                    .get("releasesJson")
                    .and_then(Value::as_str)
                    .ok_or_else(|| "releasesJson is required".to_string())?;
                let include_preview = params
                    .get("includePreview")
                    .and_then(Value::as_bool)
                    .unwrap_or(false);
                let rel = updater::parse_releases(releases_json, cur, include_preview)?;
                Ok(json!({ "release": rel }))
            }
            "store.verify" => {
                let index_json = params
                    .get("indexJson")
                    .and_then(Value::as_str)
                    .ok_or_else(|| "indexJson is required".to_string())?;
                let sig = params
                    .get("signature")
                    .and_then(Value::as_str)
                    .unwrap_or("");
                let verified = store::verify_index_signature(index_json.as_bytes(), sig, None);
                let mut problems = Vec::new();
                let plugins = store::parse_index(
                    index_json,
                    store::OFFICIAL_SOURCE,
                    verified,
                    &mut problems,
                )
                .unwrap_or_default();
                let themes =
                    store::parse_themes(index_json, store::OFFICIAL_SOURCE, verified, &mut problems);
                Ok(json!({
                    "verified": verified,
                    "pluginCount": plugins.len(),
                    "themeCount": themes.len(),
                    "problems": problems,
                }))
            }
            "mode.select" => {
                let req_str = params
                    .get("requested")
                    .and_then(Value::as_str)
                    .unwrap_or("concurrent");
                let req = match req_str {
                    "ondemand" => QuickMode::OnDemand,
                    "off" => QuickMode::Off,
                    _ => QuickMode::Concurrent,
                };
                let supports_concurrent = params
                    .get("supportsConcurrent")
                    .and_then(Value::as_bool)
                    .unwrap_or(false);
                let has_fallback = params
                    .get("hasFallback")
                    .and_then(Value::as_bool)
                    .unwrap_or(false);
                let chosen = system::select_quick_mode(req, supports_concurrent, has_fallback);
                Ok(json!({ "mode": chosen.as_wire_str() }))
            }
            other => Err(format!("unknown method: {other}")),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn daemon_rpc_ping_sandbox_and_mode() {
        let mut d = DaemonState::default();
        let pong = d.handle_request(&json!({"id": 1, "method": "ping"}));
        assert_eq!(pong["ok"], true);
        assert_eq!(pong["result"]["pong"], true);

        let sb = d.handle_request(&json!({
            "id": 2,
            "method": "sandbox.info",
            "params": { "moduleId": "org.example.demo" }
        }));
        assert_eq!(sb["ok"], true);
        assert_eq!(sb["result"]["containerName"], "nekodrop.module.org.example.demo");

        let mode = d.handle_request(&json!({
            "id": 3,
            "method": "mode.select",
            "params": { "requested": "concurrent", "supportsConcurrent": false }
        }));
        assert_eq!(mode["result"]["mode"], "ondemand");
    }
}
