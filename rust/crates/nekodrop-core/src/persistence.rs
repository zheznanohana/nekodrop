// SPDX-License-Identifier: GPL-2.0-only
//! Paths shared with the desktop client and atomic per-user JSON storage.
use crate::settings::Settings;
use serde::Serialize;
use serde_json::{Map, Value};
use std::{
    env, fs, io,
    path::{Path, PathBuf},
};

pub struct AppPaths {
    pub settings: PathBuf,
    pub history: PathBuf,
    pub plugins: PathBuf,
}

impl AppPaths {
    pub fn new(data: &Path, app: &Path) -> Self {
        Self {
            settings: data.join("settings.json"),
            history: data.join("history.json"),
            plugins: app.join("plugins"),
        }
    }

    pub fn discover() -> io::Result<Self> {
        let local = env::var_os("LOCALAPPDATA")
            .map(PathBuf::from)
            .or_else(|| env::var_os("HOME").map(|home| PathBuf::from(home).join(".local/share")))
            .filter(|path| path.is_absolute())
            .ok_or_else(|| {
                io::Error::new(io::ErrorKind::NotFound, "missing user data directory")
            })?;
        let exe = env::current_exe()?;
        let app = exe
            .parent()
            .ok_or_else(|| io::Error::other("missing executable directory"))?;
        Ok(Self::new(&local.join("nekodrop"), app))
    }
}

pub(crate) fn save_json(path: &Path, value: &(impl Serialize + ?Sized)) -> io::Result<()> {
    let dir = path
        .parent()
        .filter(|p| !p.as_os_str().is_empty())
        .unwrap_or(Path::new("."));
    fs::create_dir_all(dir)?;
    let mut tmp = tempfile::NamedTempFile::new_in(dir)?;
    let bytes = serde_json::to_vec_pretty(value)?;
    use std::io::Write;
    tmp.write_all(&bytes)?;
    tmp.as_file().sync_all()?;
    tmp.persist(path).map_err(|e| e.error)?;
    Ok(())
}

pub struct SettingsRepository(pub PathBuf);

impl SettingsRepository {
    // Keep C#-only and future fields intact. Never overwrite an unreadable document.
    pub(crate) fn document(&self) -> io::Result<Map<String, Value>> {
        match fs::read(&self.0) {
            Ok(bytes) => Ok(serde_json::from_slice(&bytes)?),
            Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(Map::new()),
            Err(e) => Err(e),
        }
    }

    fn decode(doc: &Map<String, Value>) -> io::Result<Settings> {
        let mut settings: Settings = serde_json::from_value(Value::Object(doc.clone()))?;
        if let Some(folder) = doc.get("CustomSaveFolder").and_then(Value::as_str) {
            settings.save_folder = folder.to_owned();
        }
        settings.apply_legacy_rules();
        Ok(settings)
    }

    pub fn load(&self) -> io::Result<Settings> {
        Self::decode(&self.document()?)
    }

    // WPF owns additional preferences (theme, shortcuts, etc.). Preserve unknown
    // keys, but clear legacy and optional keys that it omits when resetting them.
    pub(crate) fn save_desktop(&self, value: &Value) -> io::Result<Settings> {
        let fields = value
            .as_object()
            .filter(|v| v.contains_key("DeviceName"))
            .ok_or_else(|| {
                io::Error::new(io::ErrorKind::InvalidInput, "expected desktop settings")
            })?;
        let mut doc = self.document()?;
        for key in ["SaveFolder", "CustomSaveFolder", "PluginSettings"] {
            doc.remove(key);
        }
        doc.extend(fields.clone());
        let settings = Self::decode(&doc)?;
        save_json(&self.0, &doc)?;
        Ok(settings)
    }

    pub fn update(&self, patch: &Value) -> io::Result<()> {
        self.update_and_load(patch).map(|_| ())
    }

    pub(crate) fn update_and_load(&self, patch: &Value) -> io::Result<Settings> {
        let invalid = |msg| io::Error::new(io::ErrorKind::InvalidInput, msg);
        let fields = patch
            .as_object()
            .ok_or_else(|| invalid("expected settings object"))?;
        let known = serde_json::to_value(Settings::default())?;
        let mut doc = self.document()?;
        for (key, value) in fields {
            if known.get(key).is_none() {
                return Err(invalid("unknown setting"));
            }
            doc.insert(key.clone(), value.clone());
        }
        if let Some(folder) = fields.get("SaveFolder") {
            doc.insert("CustomSaveFolder".into(), folder.clone());
        }
        // An explicit mode takes precedence over the legacy Ask flag.
        if let Some(mode) = fields.get("AutoAcceptMode") {
            if !matches!(mode.as_str(), Some("off" | "contacts" | "everyone")) {
                return Err(invalid("invalid AutoAcceptMode"));
            }
            doc.insert("Ask".into(), Value::Bool(mode != "everyone"));
        } else if let Some(ask) = fields.get("Ask").and_then(Value::as_bool) {
            doc.insert(
                "AutoAcceptMode".into(),
                Value::from(if ask { "off" } else { "everyone" }),
            );
        }
        let settings = Self::decode(&doc)?;
        save_json(&self.0, &doc)?;
        Ok(settings)
    }
}
