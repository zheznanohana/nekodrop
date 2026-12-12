// SPDX-License-Identifier: GPL-2.0-only
//! Online plugin & theme store catalog verification and parsing matching
//! `app/NekoDrop.Core/Modules/StoreCatalog.cs`.

use crate::updater;
use nekodrop_contracts::plugin_manifest::PluginManifest;
use nekodrop_contracts::service_protocol::verify_ecdsa_p256;
use regex::Regex;
use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::sync::OnceLock;

pub const OFFICIAL_REPO: &str = "zheznanohana/nekodrop-store";
pub const OFFICIAL_SOURCE: &str = "official";
pub const MAX_PACKAGE_BYTES: u64 = 200 * 1024 * 1024;
pub const MAX_THEME_ZIP_BYTES: u64 = 50 * 1024 * 1024;

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct StoreEntry {
    pub manifest: PluginManifest,
    pub download: String,
    pub sha256: String,
    pub size: u64,
    pub source: String,
    pub reviewed: bool,
    pub repo: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ThemeEntry {
    pub id: String,
    pub name: String,
    pub author: String,
    pub version: String,
    pub preview: String,
    pub download: String,
    pub sha256: String,
    pub size: u64,
    pub source: String,
    pub reviewed: bool,
}

fn repo_regex() -> &'static Regex {
    static RE: OnceLock<Regex> = OnceLock::new();
    RE.get_or_init(|| {
        Regex::new(r"^[A-Za-z0-9](?:[A-Za-z0-9-]{0,38})/[A-Za-z0-9._-]{1,100}$")
            .expect("repo regex")
    })
}

fn theme_id_regex() -> &'static Regex {
    static RE: OnceLock<Regex> = OnceLock::new();
    RE.get_or_init(|| Regex::new(r"^[a-z0-9][a-z0-9_-]{0,47}$").expect("theme id regex"))
}

fn is_sha256_hex(s: &str) -> bool {
    s.len() == 64 && s.bytes().all(|b| matches!(b, b'0'..=b'9' | b'a'..=b'f'))
}

fn is_https_url(s: &str) -> bool {
    s.starts_with("https://") && s.len() > 8 && !s.chars().any(char::is_whitespace)
}

/// Extracts `"owner/repo"` from user input or a GitHub URL, or `None` if invalid.
pub fn normalize_repo(text: &str) -> Option<String> {
    let mut t = text.trim().trim_end_matches('/');
    for prefix in [
        "https://github.com/",
        "http://github.com/",
        "github.com/",
    ] {
        if t.len() >= prefix.len() && t[..prefix.len()].eq_ignore_ascii_case(prefix) {
            t = &t[prefix.len()..];
            break;
        }
    }
    if t.len() >= 4 && t[t.len() - 4..].eq_ignore_ascii_case(".git") {
        t = &t[..t.len() - 4];
    }
    if repo_regex().is_match(t) && !t.contains("..") {
        Some(t.to_string())
    } else {
        None
    }
}

/// Verifies `index.json` bytes against `index.json.sig` (one base64 DER ECDSA P-256
/// signature per line) using the official two-key trust root (or custom `public_keys`).
pub fn verify_index_signature(
    data: &[u8],
    signatures: &str,
    public_keys: Option<&[&str]>,
) -> bool {
    verify_ecdsa_p256(data, signatures, public_keys)
}

/// Parses a store `index.json` `"plugins"` array, skipping invalid entries and recording
/// human-readable reasons in `problems`.
pub fn parse_index(
    json: &str,
    source: &str,
    reviewed: bool,
    problems: &mut Vec<String>,
) -> Result<Vec<StoreEntry>, String> {
    let root: Value = serde_json::from_str(json).map_err(|e| format!("invalid index.json: {e}"))?;
    let obj = root
        .as_object()
        .ok_or_else(|| "index.json must be an object".to_string())?;
    if !obj.get("plugins").is_some_and(Value::is_array)
        && !obj.get("themes").is_some_and(Value::is_array)
    {
        return Err("index.json has no plugins list".into());
    }
    let mut list: Vec<StoreEntry> = Vec::new();
    let Some(plugins) = obj.get("plugins").and_then(Value::as_array) else {
        return Ok(list);
    };
    for node in plugins {
        let Some(entry_obj) = node.as_object() else {
            problems.push("an entry has no manifest".into());
            continue;
        };
        if let Some(kind) = entry_obj.get("type").and_then(Value::as_str) {
            if kind != "plugin" {
                continue;
            }
        }
        let Some(manifest_val) = entry_obj.get("manifest").filter(|v| v.is_object()) else {
            problems.push("an entry has no manifest".into());
            continue;
        };
        let manifest_str = manifest_val.to_string();
        let manifest = match PluginManifest::parse(&manifest_str, false) {
            Ok(m) => m,
            Err(e) => {
                problems.push(e.to_string());
                continue;
            }
        };
        let download = entry_obj
            .get("download")
            .and_then(Value::as_str)
            .unwrap_or("");
        let sha = entry_obj
            .get("sha256")
            .and_then(Value::as_str)
            .unwrap_or("")
            .to_ascii_lowercase();
        let size = entry_obj.get("size").and_then(Value::as_u64).unwrap_or(0);
        let repo = entry_obj
            .get("repo")
            .and_then(Value::as_str)
            .and_then(normalize_repo)
            .unwrap_or_default();
        if !is_https_url(download) {
            problems.push(format!("{}: the download must be an https link", manifest.id));
            continue;
        }
        if !is_sha256_hex(&sha) {
            problems.push(format!("{}: no SHA-256", manifest.id));
            continue;
        }
        if size > MAX_PACKAGE_BYTES {
            problems.push(format!("{}: size", manifest.id));
            continue;
        }
        if list.iter().any(|e| e.manifest.id == manifest.id) {
            continue;
        }
        list.push(StoreEntry {
            manifest,
            download: download.to_string(),
            sha256: sha,
            size,
            source: source.to_string(),
            reviewed,
            repo,
        });
    }
    Ok(list)
}

/// Parses a store `index.json` `"themes"` array, skipping invalid entries and recording
/// reasons in `problems`.
pub fn parse_themes(
    json: &str,
    source: &str,
    reviewed: bool,
    problems: &mut Vec<String>,
) -> Vec<ThemeEntry> {
    let mut list = Vec::new();
    let Ok(root) = serde_json::from_str::<Value>(json) else {
        return list;
    };
    let Some(themes) = root.get("themes").and_then(Value::as_array) else {
        return list;
    };
    for node in themes {
        let Some(o) = node.as_object() else {
            problems.push("a theme entry is not an object".into());
            continue;
        };
        if o.get("type").and_then(Value::as_str).unwrap_or("theme") != "theme" {
            continue;
        }
        let id = o.get("id").and_then(Value::as_str).unwrap_or("");
        if !theme_id_regex().is_match(id) {
            problems.push(format!("theme '{id}': bad id"));
            continue;
        }
        let name = o.get("name").and_then(Value::as_str).unwrap_or("").trim();
        if name.is_empty() || name.len() > 80 {
            problems.push(format!("theme {id}: name"));
            continue;
        }
        let author = o.get("author").and_then(Value::as_str).unwrap_or("").trim();
        let version = o.get("version").and_then(Value::as_str).unwrap_or("").trim();
        let download = o.get("download").and_then(Value::as_str).unwrap_or("");
        let preview = o.get("preview").and_then(Value::as_str).unwrap_or("");
        let sha = o
            .get("sha256")
            .and_then(Value::as_str)
            .unwrap_or("")
            .to_ascii_lowercase();
        let size = o.get("size").and_then(Value::as_u64).unwrap_or(0);
        if !is_https_url(download) {
            problems.push(format!("theme {id}: the download must be an https link"));
            continue;
        }
        if !preview.is_empty() && !is_https_url(preview) {
            problems.push(format!("theme {id}: the preview must be an https link"));
            continue;
        }
        if !is_sha256_hex(&sha) {
            problems.push(format!("theme {id}: no SHA-256"));
            continue;
        }
        if size > MAX_THEME_ZIP_BYTES {
            problems.push(format!("theme {id}: size"));
            continue;
        }
        if list.iter().any(|e: &ThemeEntry| e.id == id) {
            continue;
        }
        list.push(ThemeEntry {
            id: id.to_string(),
            name: name.to_string(),
            author: author.to_string(),
            version: version.to_string(),
            preview: preview.to_string(),
            download: download.to_string(),
            sha256: sha,
            size,
            source: source.to_string(),
            reviewed,
        });
    }
    list
}

/// Parses a single GitHub module repository (`plugin.json` + GitHub `/releases/latest` JSON).
pub fn parse_module_repo(
    repo: &str,
    plugin_json: &str,
    release_json: &str,
) -> Result<StoreEntry, String> {
    let manifest = PluginManifest::parse(plugin_json, false).map_err(|e| e.to_string())?;
    let release: Value =
        serde_json::from_str(release_json).map_err(|_| format!("{repo}: no release"))?;
    let assets = release
        .get("assets")
        .and_then(Value::as_array)
        .ok_or_else(|| format!("{repo}: no release"))?;
    for a in assets {
        let name = a.get("name").and_then(Value::as_str).unwrap_or("");
        if !name.to_ascii_lowercase().ends_with(".nekoplugin") {
            continue;
        }
        let digest = a.get("digest").and_then(Value::as_str).unwrap_or("");
        let sha = digest
            .strip_prefix("sha256:")
            .or_else(|| digest.strip_prefix("SHA256:"))
            .map(str::to_ascii_lowercase)
            .filter(|s| is_sha256_hex(s))
            .ok_or_else(|| format!("{repo}: the release gives no SHA-256 for {name}"))?;
        let url = a
            .get("browser_download_url")
            .and_then(Value::as_str)
            .unwrap_or("");
        if !url.to_ascii_lowercase().starts_with("https://github.com/") {
            return Err(format!("{repo}: download link"));
        }
        let size = a.get("size").and_then(Value::as_u64).unwrap_or(0);
        return Ok(StoreEntry {
            manifest,
            download: url.to_string(),
            sha256: sha,
            size,
            source: repo.to_string(),
            reviewed: false,
            repo: repo.to_string(),
        });
    }
    Err(format!("{repo}: the latest release has no .nekoplugin"))
}

/// Direct + mirror URL candidates for store index / package downloads.
pub fn download_candidates(url: &str) -> Vec<String> {
    updater::download_candidates(url)
}

#[cfg(test)]
mod tests {
    use super::*;
    use base64::Engine as _;
    use p256::ecdsa::{signature::Signer, DerSignature, SigningKey};
    use p256::pkcs8::EncodePublicKey;

    #[test]
    fn normalize_repo_variants() {
        assert_eq!(
            normalize_repo("https://github.com/zheznanohana/nekodrop-store.git/"),
            Some("zheznanohana/nekodrop-store".into())
        );
        assert_eq!(normalize_repo("owner/repo"), Some("owner/repo".into()));
        assert_eq!(normalize_repo("../escape"), None);
    }

    #[test]
    fn verify_and_parse_signed_store_index() {
        let sha = "b".repeat(64);
        let index_json = serde_json::json!({
            "format": 1,
            "plugins": [{
                "manifest": {
                    "api": 2,
                    "id": "org.example.demo",
                    "name": { "en": "Demo" },
                    "description": { "en": "Demo plugin" },
                    "version": "1.0.0",
                    "kind": "transport",
                    "entry": { "type": "python", "script": "bridge.py" },
                    "permissions": ["send-files"]
                },
                "download": "https://github.com/org/demo/releases/download/v1.0.0/demo.nekoplugin",
                "sha256": sha,
                "size": 1024,
                "repo": "org/demo"
            }],
            "themes": [{
                "id": "catppuccin",
                "name": "Catppuccin",
                "author": "nekodrop",
                "version": "1.0.0",
                "download": "https://github.com/org/themes/releases/download/v1/catppuccin.nekotheme",
                "sha256": sha,
                "size": 2048
            }]
        })
        .to_string();

        let signing = SigningKey::from_slice(&[7u8; 32]).unwrap();
        let spki = signing.verifying_key().to_public_key_der().unwrap();
        let pub_b64 = base64::engine::general_purpose::STANDARD.encode(spki.as_bytes());
        let sig: DerSignature = signing.sign(index_json.as_bytes());
        let sig_b64 = base64::engine::general_purpose::STANDARD.encode(sig.as_bytes());

        assert!(verify_index_signature(
            index_json.as_bytes(),
            &sig_b64,
            Some(&[pub_b64.as_str()])
        ));
        assert!(!verify_index_signature(
            b"tampered",
            &sig_b64,
            Some(&[pub_b64.as_str()])
        ));

        let mut problems = Vec::new();
        let plugins = parse_index(&index_json, OFFICIAL_SOURCE, true, &mut problems).unwrap();
        assert_eq!(plugins.len(), 1);
        assert_eq!(plugins[0].manifest.id, "org.example.demo");
        assert!(problems.is_empty());

        let themes = parse_themes(&index_json, OFFICIAL_SOURCE, true, &mut problems);
        assert_eq!(themes.len(), 1);
        assert_eq!(themes[0].id, "catppuccin");
    }
}
