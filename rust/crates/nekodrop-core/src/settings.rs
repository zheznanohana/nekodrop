// SPDX-License-Identifier: GPL-2.0-only
//! Per-user settings, mirroring `app/NekoDrop.Core/Settings/Settings.cs`.
//!
//! Keys are PascalCase so an existing C# `settings.json` keeps working. Unknown
//! keys from newer builds are ignored, and missing keys fall back to
//! `Settings::default`.

use crate::persistence::SettingsRepository;
use serde::{Deserialize, Serialize};
use std::io;
use std::path::{Path, PathBuf};

/// The shortcut used when `HotkeyKeys` is missing from the file.
pub const DEFAULT_HOTKEY: &str = "Win+Shift+D";

/// One relay rule as stored in `Settings.RelayRules` ("files from X go on to Y").
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "PascalCase", default)]
pub struct RelayRuleData {
    pub from: String,
    pub to: String,
}

/// Per-user settings, persisted in `%LocalAppData%\nekodrop\settings.json`.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "PascalCase", default)]
pub struct Settings {
    pub device_name: String,
    pub save_folder: String,
    /// Ask before storing what someone sends (false when `AutoAcceptMode` is "everyone").
    pub ask: bool,
    /// Auto-accept incoming transfers: "off", "contacts", or "everyone".
    pub auto_accept_mode: String,
    /// Media format negotiated with senders: "compatible" or "original".
    pub media_format: String,
    pub preserve_timestamps: bool,
    pub auto_convert_heic: bool,
    pub auto_copy_received_text: bool,
    /// Senders accepted without asking.
    pub always_accept: Vec<String>,
    /// The last senders that asked ("name|model", newest first).
    pub recent_senders: Vec<String>,
    pub start_with_windows: bool,
    pub discoverable: bool,
    pub language: String,
    /// The AirDrop receiver's mDNS instance name.
    pub service_id: String,
    pub check_updates: bool,
    pub preview_updates: bool,
    /// The global shortcut opens the send window.
    pub hotkey: bool,
    /// The global shortcut's keys as the user recorded them.
    pub hotkey_keys: String,
    pub finder_look: bool,
    pub apple_id_on: bool,
    /// Who may send to this PC: "everyone" or "contacts".
    pub receive: String,
    pub mta_on: bool,
    pub local_send_on: bool,
    pub quick_share_on: bool,
    pub huawei_share_on: bool,
    pub xiaomi_share_on: bool,
    pub relay_on: bool,
    pub relay_rules: Vec<RelayRuleData>,
    /// Installed third-party plugins the user turned off in the plugin store.
    pub plugins_off: Vec<String>,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            device_name: machine_name(),
            save_folder: default_save_folder(),
            ask: true,
            auto_accept_mode: "off".to_string(),
            media_format: "compatible".to_string(),
            preserve_timestamps: false,
            auto_convert_heic: true,
            auto_copy_received_text: false,
            always_accept: Vec::new(),
            recent_senders: Vec::new(),
            start_with_windows: true,
            discoverable: true,
            language: "auto".to_string(),
            service_id: String::new(),
            check_updates: true,
            preview_updates: true,
            hotkey: true,
            hotkey_keys: DEFAULT_HOTKEY.to_string(),
            finder_look: false,
            apple_id_on: false,
            receive: "everyone".to_string(),
            mta_on: false,
            local_send_on: false,
            quick_share_on: false,
            huawei_share_on: false,
            xiaomi_share_on: false,
            relay_on: false,
            relay_rules: Vec::new(),
            plugins_off: Vec::new(),
        }
    }
}

impl Settings {
    /// Reads settings from `path`, returning defaults when the file is missing
    /// or unreadable/corrupt. Legacy `Ask == false` is migrated to
    /// `AutoAcceptMode == "everyone"`, as the C# implementation does.
    pub fn load(path: &Path) -> Self {
        SettingsRepository(path.to_owned())
            .load()
            .unwrap_or_default()
    }

    /// Writes settings atomically via a temporary file in the same directory.
    pub fn save(&self, path: &Path) -> io::Result<()> {
        let mut normalized = self.clone();
        normalized.apply_legacy_rules();
        SettingsRepository(path.to_owned()).update(&serde_json::to_value(normalized)?)
    }

    pub(crate) fn apply_legacy_rules(&mut self) {
        if !self.ask && self.auto_accept_mode == "off" {
            self.auto_accept_mode = "everyone".to_string();
        }
        self.ask = self.auto_accept_mode != "everyone";
    }
}

fn machine_name() -> String {
    std::env::var("COMPUTERNAME")
        .or_else(|_| std::env::var("HOSTNAME"))
        .ok()
        .filter(|name| !name.is_empty())
        .unwrap_or_else(|| "nekodrop".to_string())
}

fn default_save_folder() -> String {
    std::env::var_os("USERPROFILE")
        .or_else(|| std::env::var_os("HOME"))
        .map(|base| {
            PathBuf::from(base)
                .join("Downloads")
                .join("nekodrop")
                .to_string_lossy()
                .into_owned()
        })
        .unwrap_or_default()
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    fn test_dir(name: &str) -> PathBuf {
        let dir = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
            .join("../../target/test-tmp")
            .join(format!("settings-{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).expect("create settings test directory");
        dir
    }

    // A payload written by the C# app, including keys this crate does not model.
    const CSHARP_SETTINGS: &str = r#"{
  "DeviceName": "Kitchen PC",
  "SaveFolder": "D:\\Drop",
  "Ask": false,
  "AutoAcceptMode": "everyone",
  "MediaFormat": "original",
  "AutoConvertHeic": true,
  "AutoCopyReceivedText": false,
  "PreserveTimestamps": true,
  "AlwaysAccept": ["iPhone|15 Pro"],
  "RecentSenders": ["iPad|Air", "Mac|Studio"],
  "StartWithWindows": true,
  "Discoverable": false,
  "Language": "zh",
  "ServiceId": "abc123",
  "CheckUpdates": false,
  "PreviewUpdates": true,
  "Hotkey": false,
  "HotkeyKeys": "Ctrl+Alt+K",
  "FinderLook": true,
  "AppleIdOn": true,
  "Receive": "contacts",
  "MtaOn": true,
  "LocalSendOn": true,
  "QuickShareOn": true,
  "HuaweiShareOn": true,
  "XiaomiShareOn": true,
  "RelayOn": true,
  "RelayRules": [
    { "From": "iphone", "To": "pixel" }
  ],
  "PluginsOff": ["com.example.plugin"],
  "CustomSaveFolder": "D:\\Drop",
  "DefaultDevices": ["living-room"],
  "TrayIcon": "mono"
}"#;

    #[test]
    fn deserializes_a_csharp_settings_payload() {
        let dir = test_dir("csharp-payload");
        let path = dir.join("settings.json");
        fs::write(&path, CSHARP_SETTINGS).unwrap();

        let settings = Settings::load(&path);
        assert_eq!(settings.device_name, "Kitchen PC");
        assert_eq!(settings.save_folder, "D:\\Drop");
        assert!(!settings.ask);
        assert_eq!(settings.auto_accept_mode, "everyone");
        assert_eq!(settings.media_format, "original");
        assert!(settings.auto_convert_heic);
        assert!(!settings.auto_copy_received_text);
        assert_eq!(settings.always_accept, vec!["iPhone|15 Pro"]);
        assert_eq!(settings.recent_senders, vec!["iPad|Air", "Mac|Studio"]);
        assert!(settings.start_with_windows);
        assert!(!settings.discoverable);
        assert_eq!(settings.language, "zh");
        assert_eq!(settings.service_id, "abc123");
        assert!(!settings.check_updates);
        assert!(settings.preview_updates);
        assert!(!settings.hotkey);
        assert_eq!(settings.hotkey_keys, "Ctrl+Alt+K");
        assert!(settings.finder_look);
        assert!(settings.apple_id_on);
        assert_eq!(settings.receive, "contacts");
        assert!(settings.mta_on);
        assert!(settings.local_send_on);
        assert!(settings.quick_share_on);
        assert!(settings.huawei_share_on);
        assert!(settings.xiaomi_share_on);
        assert!(settings.relay_on);
        assert_eq!(
            settings.relay_rules,
            vec![RelayRuleData {
                from: "iphone".to_string(),
                to: "pixel".to_string(),
            }]
        );
        assert_eq!(settings.plugins_off, vec!["com.example.plugin"]);
    }

    #[test]
    fn missing_fields_use_the_documented_defaults() {
        let settings: Settings =
            serde_json::from_str(r#"{"DeviceName":"Bare"}"#).expect("deserialize minimal settings");
        assert_eq!(settings.device_name, "Bare");
        assert_eq!(settings.hotkey_keys, DEFAULT_HOTKEY);
        assert!(settings.ask);
        assert_eq!(settings.auto_accept_mode, "off");
        assert_eq!(settings.media_format, "compatible");
        assert_eq!(settings.language, "auto");
        assert_eq!(settings.receive, "everyone");
        assert!(settings.start_with_windows);
        assert!(settings.discoverable);
        assert!(settings.check_updates);
        assert!(settings.preview_updates);
        assert!(!settings.relay_on);
        assert!(settings.relay_rules.is_empty());
    }

    #[test]
    fn load_migrates_legacy_ask_flag() {
        let dir = test_dir("legacy-ask");
        let path = dir.join("settings.json");
        fs::write(
            &path,
            r#"{"Ask": false, "AutoAcceptMode": "off", "DeviceName": "Old PC"}"#,
        )
        .unwrap();

        let settings = Settings::load(&path);
        assert_eq!(settings.auto_accept_mode, "everyone");
        assert!(!settings.ask);
    }

    #[test]
    fn round_trip_save_and_load() {
        let dir = test_dir("round-trip");
        let path = dir.join("settings.json");

        let mut original = Settings {
            device_name: "Round Trip".to_string(),
            language: "en".to_string(),
            always_accept: vec!["peer|model".to_string()],
            ..Settings::default()
        };
        original.relay_rules = vec![RelayRuleData {
            from: "a".to_string(),
            to: "b".to_string(),
        }];
        original.plugins_off = vec!["plugin.one".to_string()];

        original.save(&path).unwrap();
        assert_eq!(fs::read_dir(&dir).unwrap().count(), 1);

        let raw = fs::read_to_string(&path).unwrap();
        assert!(raw.contains("\"DeviceName\""));
        assert!(raw.contains("\"HotkeyKeys\""));
        assert!(raw.contains("\"RelayRules\""));

        let loaded = Settings::load(&path);
        assert_eq!(loaded, original);

        // Saving over an existing file must replace it, not fail.
        let mut second = original.clone();
        second.device_name = "Round Trip 2".to_string();
        second.save(&path).unwrap();
        assert_eq!(Settings::load(&path).device_name, "Round Trip 2");
    }

    #[test]
    fn corrupt_or_missing_files_fall_back_to_defaults() {
        let dir = test_dir("fallback");
        let missing = Settings::load(&dir.join("does-not-exist.json"));
        assert_eq!(missing.hotkey_keys, DEFAULT_HOTKEY);

        let path = dir.join("broken.json");
        fs::write(&path, "{ not json").unwrap();
        let broken = Settings::load(&path);
        assert_eq!(broken.hotkey_keys, DEFAULT_HOTKEY);
        assert_eq!(broken.auto_accept_mode, "off");
    }
}
