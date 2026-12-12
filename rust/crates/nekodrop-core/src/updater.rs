// SPDX-License-Identifier: GPL-2.0-only
//! Software update metadata parsing, channel selection, proxy resolution, and
//! SHA-256 verification matching `app/NekoDrop.Core/Settings/Updater.cs`.

use regex::Regex;
use serde::{Deserialize, Serialize};
use serde_json::Value;
use sha2::{Digest, Sha256};
use std::cmp::Ordering;
use std::fs::File;
use std::io::{self, Read};
use std::path::Path;
use std::sync::OnceLock;

pub const RELEASES_API: &str =
    "https://api.github.com/repos/zheznanohana/nekodrop/releases?per_page=15";
pub const RELEASES_ATOM: &str = "https://github.com/zheznanohana/nekodrop/releases.atom";
pub const RELEASES_LATEST: &str = "https://github.com/zheznanohana/nekodrop/releases/latest";
pub const TAG_URL_PREFIX: &str = "https://github.com/zheznanohana/nekodrop/releases/tag/";
pub const DOWNLOAD_URL_PREFIX: &str =
    "https://github.com/zheznanohana/nekodrop/releases/download/";
pub const RELEASES_PAGE: &str = "https://github.com/zheznanohana/nekodrop/releases";

/// Public GitHub mirrors offered when github.com cannot deliver the installer bytes.
/// The SHA-256 digest always comes from GitHub's release metadata, never from a mirror.
pub const MIRRORS: &[&str] = &["https://gh-proxy.com/", "https://ghfast.top/"];

/// Numeric version (`major.minor.patch[.rev]`) matching C# `System.Version.TryParse`.
/// Intentionally rejects prerelease suffixes like `-alpha` or `-beta` so test builds
/// are never pushed by the in-app updater.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub struct NumericVersion {
    pub major: u32,
    pub minor: u32,
    pub build: u32,
    pub revision: Option<u32>,
}

impl NumericVersion {
    pub fn parse(raw: &str) -> Option<Self> {
        let s = raw.trim().strip_prefix('v').unwrap_or(raw.trim());
        if s.is_empty() || !s.bytes().all(|b| b.is_ascii_digit() || b == b'.') {
            return None;
        }
        let parts: Vec<&str> = s.split('.').collect();
        if !(2..=4).contains(&parts.len()) {
            return None;
        }
        let major = parts[0].parse().ok()?;
        let minor = parts[1].parse().ok()?;
        let build = if parts.len() >= 3 {
            parts[2].parse().ok()?
        } else {
            0
        };
        let revision = if parts.len() == 4 {
            Some(parts[3].parse().ok()?)
        } else {
            None
        };
        Some(Self {
            major,
            minor,
            build,
            revision,
        })
    }

    fn key(&self) -> (u32, u32, u32, u32) {
        (self.major, self.minor, self.build, self.revision.unwrap_or(0))
    }
}

impl Ord for NumericVersion {
    fn cmp(&self, other: &Self) -> Ordering {
        self.key().cmp(&other.key())
    }
}

impl PartialOrd for NumericVersion {
    fn partial_cmp(&self, other: &Self) -> Option<Ordering> {
        Some(self.cmp(other))
    }
}

impl std::fmt::Display for NumericVersion {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self.revision {
            Some(r) => write!(f, "{}.{}.{}.{}", self.major, self.minor, self.build, r),
            None => write!(f, "{}.{}.{}", self.major, self.minor, self.build),
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum CheckStatus {
    UpToDate,
    Available,
    RateLimited,
    Failed,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Release {
    pub version: NumericVersion,
    pub tag: String,
    pub url: String,
    pub sha256: String,
    pub preview: bool,
    pub page: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct CheckResult {
    pub status: CheckStatus,
    pub release: Option<Release>,
    pub newer_tag: Option<String>,
    pub page_url: Option<String>,
    pub detail: Option<String>,
}

fn is_sha256_hex(s: &str) -> bool {
    s.len() == 64 && s.bytes().all(|b| b.is_ascii_hexdigit())
}

/// Parses GitHub `/releases` JSON and returns the newest eligible installer release
/// strictly newer than `current`. Never returns a release without a `sha256:` digest
/// or a valid `github.com/zheznanohana/nekodrop/releases/download/` asset URL.
pub fn parse_releases(
    json: &str,
    current: NumericVersion,
    include_preview: bool,
) -> Result<Option<Release>, String> {
    let val: Value = serde_json::from_str(json).map_err(|e| format!("invalid releases json: {e}"))?;
    let arr = val
        .as_array()
        .ok_or_else(|| "releases json must be an array".to_string())?;
    let mut best: Option<Release> = None;
    for r in arr {
        if r.get("draft").and_then(|v| v.as_bool()) == Some(true) {
            continue;
        }
        let preview = r.get("prerelease").and_then(|v| v.as_bool()) == Some(true);
        if preview && !include_preview {
            continue;
        }
        let tag = r.get("tag_name").and_then(|v| v.as_str()).unwrap_or("");
        let Some(ver) = NumericVersion::parse(tag) else {
            continue;
        };
        if ver <= current {
            continue;
        }
        let page = r
            .get("html_url")
            .and_then(|v| v.as_str())
            .unwrap_or("")
            .to_string();
        let Some(assets) = r.get("assets").and_then(|v| v.as_array()) else {
            continue;
        };
        for a in assets {
            let name = a.get("name").and_then(|v| v.as_str()).unwrap_or("");
            if !name.starts_with("nekodrop-") || !name.ends_with("-setup.exe") {
                continue;
            }
            let digest = a.get("digest").and_then(|v| v.as_str()).unwrap_or("");
            let Some(hex_part) = digest.strip_prefix("sha256:") else {
                continue;
            };
            let sha = hex_part.to_ascii_lowercase();
            if !is_sha256_hex(&sha) {
                continue;
            }
            let url = a
                .get("browser_download_url")
                .and_then(|v| v.as_str())
                .unwrap_or("");
            if !url.starts_with(DOWNLOAD_URL_PREFIX) {
                continue;
            }
            if best.as_ref().is_none_or(|b| ver > b.version) {
                best = Some(Release {
                    version: ver,
                    tag: tag.to_string(),
                    url: url.to_string(),
                    sha256: sha,
                    preview,
                    page: page.clone(),
                });
            }
        }
    }
    Ok(best)
}

/// Extracts a 64-hex SHA-256 digest from a GitHub release HTML page fallback.
pub fn parse_html_sha256(html: &str) -> Option<String> {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| {
        Regex::new(r"(?i)SHA-256:\s*(?:<code[^>]*>)?([0-9a-f]{64})").expect("sha256 regex")
    });
    re.captures(html)
        .and_then(|c| c.get(1))
        .map(|m| m.as_str().to_ascii_lowercase())
}

/// Parses a Windows `Internet Settings\ProxyServer` registry value into a single proxy URL,
/// preferring `https`, then `http`, then `socks`/`socks5`.
pub fn pick_proxy_endpoint(raw: &str) -> Option<String> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return None;
    }
    if !trimmed.contains('=') {
        return Some(if trimmed.contains("://") {
            trimmed.to_string()
        } else {
            format!("http://{trimmed}")
        });
    }
    let mut https: Option<String> = None;
    let mut http: Option<String> = None;
    let mut socks: Option<String> = None;
    for part in trimmed.split(';').map(str::trim).filter(|s| !s.is_empty()) {
        let Some((scheme_raw, host_raw)) = part.split_once('=') else {
            continue;
        };
        let scheme = scheme_raw.trim().to_ascii_lowercase();
        let host = host_raw.trim();
        if host.is_empty() {
            continue;
        }
        match scheme.as_str() {
            "https" if https.is_none() => {
                https = Some(if host.contains("://") {
                    host.to_string()
                } else {
                    format!("http://{host}")
                });
            }
            "http" if http.is_none() => {
                http = Some(if host.contains("://") {
                    host.to_string()
                } else {
                    format!("http://{host}")
                });
            }
            "socks" | "socks5" if socks.is_none() => {
                socks = Some(if host.contains("://") {
                    host.to_string()
                } else {
                    format!("socks5://{host}")
                });
            }
            _ => {}
        }
    }
    https.or(http).or(socks)
}

/// Builds direct + mirror candidate URLs for a GitHub download URL.
pub fn download_candidates(url: &str) -> Vec<String> {
    let mut out = vec![url.to_string()];
    if url.starts_with("https://github.com/")
        || url.starts_with("https://raw.githubusercontent.com/")
    {
        for m in MIRRORS {
            out.push(format!("{}/{}", m.trim_end_matches('/'), url));
        }
    }
    out
}

/// Computes the lowercase hex SHA-256 digest of a file and compares it against `expected_hex`.
pub fn verify_file_sha256(path: &Path, expected_hex: &str) -> io::Result<bool> {
    let expected = expected_hex.trim().to_ascii_lowercase();
    if !is_sha256_hex(&expected) {
        return Ok(false);
    }
    let mut f = File::open(path)?;
    let mut hasher = Sha256::new();
    let mut buf = [0u8; 64 * 1024];
    loop {
        let n = f.read(&mut buf)?;
        if n == 0 {
            break;
        }
        hasher.update(&buf[..n]);
    }
    let actual = hex::encode(hasher.finalize());
    Ok(actual == expected)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn numeric_version_rejects_alpha_and_compares_correctly() {
        assert!(NumericVersion::parse("v3.0.2-alpha").is_none());
        assert!(NumericVersion::parse("v3.0.1-beta.1").is_none());
        let v1 = NumericVersion::parse("v3.0.1").unwrap();
        let v2 = NumericVersion::parse("3.0.2").unwrap();
        assert!(v2 > v1);
        assert_eq!(v1.to_string(), "3.0.1");
    }

    #[test]
    fn parse_releases_filters_channel_and_requires_digest() {
        let sha = "a".repeat(64);
        let json = serde_json::json!([
            {
                "tag_name": "v3.0.2-alpha",
                "draft": false,
                "prerelease": true,
                "html_url": "https://github.com/zheznanohana/nekodrop/releases/tag/v3.0.2-alpha",
                "assets": [{
                    "name": "nekodrop-3.0.2-alpha-setup.exe",
                    "digest": format!("sha256:{sha}"),
                    "browser_download_url": "https://github.com/zheznanohana/nekodrop/releases/download/v3.0.2-alpha/nekodrop-3.0.2-alpha-setup.exe"
                }]
            },
            {
                "tag_name": "v3.0.3",
                "draft": false,
                "prerelease": true,
                "html_url": "https://github.com/zheznanohana/nekodrop/releases/tag/v3.0.3",
                "assets": [{
                    "name": "nekodrop-3.0.3-setup.exe",
                    "digest": format!("sha256:{sha}"),
                    "browser_download_url": "https://github.com/zheznanohana/nekodrop/releases/download/v3.0.3/nekodrop-3.0.3-setup.exe"
                }]
            },
            {
                "tag_name": "v3.0.2",
                "draft": false,
                "prerelease": false,
                "html_url": "https://github.com/zheznanohana/nekodrop/releases/tag/v3.0.2",
                "assets": [{
                    "name": "nekodrop-3.0.2-setup.exe",
                    "digest": format!("sha256:{sha}"),
                    "browser_download_url": "https://github.com/zheznanohana/nekodrop/releases/download/v3.0.2/nekodrop-3.0.2-setup.exe"
                }]
            }
        ])
        .to_string();

        let cur = NumericVersion::parse("3.0.1").unwrap();
        let stable = parse_releases(&json, cur, false).unwrap().unwrap();
        assert_eq!(stable.tag, "v3.0.2");
        assert!(!stable.preview);

        let preview = parse_releases(&json, cur, true).unwrap().unwrap();
        assert_eq!(preview.tag, "v3.0.3");
        assert!(preview.preview);
    }

    #[test]
    fn proxy_endpoint_and_sha256_verification() {
        assert_eq!(
            pick_proxy_endpoint("http=127.0.0.1:7890;https=127.0.0.1:7891"),
            Some("http://127.0.0.1:7891".into())
        );
        assert_eq!(
            pick_proxy_endpoint("127.0.0.1:7890"),
            Some("http://127.0.0.1:7890".into())
        );
        let dir = tempfile::tempdir().unwrap();
        let p = dir.path().join("pkg.exe");
        std::fs::write(&p, b"nekodrop-installer").unwrap();
        let expected = hex::encode(Sha256::digest(b"nekodrop-installer"));
        assert!(verify_file_sha256(&p, &expected).unwrap());
        assert!(!verify_file_sha256(&p, &"0".repeat(64)).unwrap());
    }
}
