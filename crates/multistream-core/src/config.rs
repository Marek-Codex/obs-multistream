use crate::url::Protocol;
use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::collections::HashSet;
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};
use std::time::{SystemTime, UNIX_EPOCH};

pub const CONFIG_SCHEMA_VERSION: u32 = 1;
/// `audio_track == 0` means "follow OBS's currently configured Twitch VOD track".
pub const AUDIO_TRACK_FOLLOW_VOD: i32 = 0;

static UUID_COUNTER: AtomicU64 = AtomicU64::new(1);

fn xorshift64(state: &mut u64) -> u64 {
    let mut x = *state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *state = x;
    x.wrapping_mul(0x2545_F491_4F6C_DD1D)
}

pub fn generate_uuid_v4() -> String {
    let nanos = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_nanos() as u64;
    let seq = UUID_COUNTER.fetch_add(1, Ordering::Relaxed);
    let mut s = nanos ^ seq.wrapping_mul(0x9E37_79B9_7F4A_7C15) ^ 0xD1B5_4A32_D192_ED03;
    if s == 0 {
        s = 1;
    }
    let a = xorshift64(&mut s);
    let b = xorshift64(&mut s);
    let mut bytes = [0u8; 16];
    bytes[..8].copy_from_slice(&a.to_le_bytes());
    bytes[8..].copy_from_slice(&b.to_le_bytes());
    // RFC 4122 version 4 + variant 10
    bytes[6] = (bytes[6] & 0x0F) | 0x40;
    bytes[8] = (bytes[8] & 0x3F) | 0x80;
    format!(
        "{:02x}{:02x}{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}",
        bytes[0], bytes[1], bytes[2], bytes[3],
        bytes[4], bytes[5],
        bytes[6], bytes[7],
        bytes[8], bytes[9],
        bytes[10], bytes[11], bytes[12], bytes[13], bytes[14], bytes[15]
    )
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize, Default)]
pub enum VideoEncodingMode {
    /// Zero-copy piggyback on OBS main stream encoder (with automatic platform compatibility checks).
    #[default]
    ShareMainStream,
    /// Borrow OBS's active recording video encoder instead of the streaming encoder.
    ShareRecording,
    /// Use the platform's suggested bitrate (dedicated encoder).
    PlatformSuggested,
    /// Use a custom CBR bitrate with OBS's encoder ID (dedicated encoder).
    CustomBitrate,
    /// Use an explicit OBS encoder ID + optional custom properties JSON.
    CustomEncoder,
}

fn default_true() -> bool {
    true
}
fn default_fps_div() -> u32 {
    1
}
fn default_bitrate() -> u32 {
    6000
}
fn default_track() -> i32 {
    1
}
fn default_schema() -> u32 {
    CONFIG_SCHEMA_VERSION
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct DestinationConfig {
    pub id: String,
    pub platform_id: String,
    pub display_name: String,
    pub protocol: Protocol,
    pub ingest_url: String,
    pub stream_key: String,
    pub auth_username: String,
    pub auth_password: String,
    #[serde(default = "default_true")]
    pub enabled: bool,
    #[serde(default = "default_true")]
    pub auto_start: bool,
    #[serde(default = "default_true")]
    pub sync_stop: bool,
    /// Optional delay in seconds (`0..=60`) before starting this destination with OBS main stream.
    #[serde(default)]
    pub start_delay_sec: u32,
    /// `0` = Follow OBS VOD Track, `1..=6` = explicit OBS mixer track.
    #[serde(default = "default_track")]
    pub audio_track: i32,
    /// `0` = match OBS audio bitrate (free borrow on RTMP), else kbps (`32..=512`).
    pub audio_bitrate_kbps: u32,
    /// Optional scene name to render into a private `obs_view_t` mix (empty = OBS program).
    pub scene_name: String,
    pub video_mode: VideoEncodingMode,
    #[serde(default = "default_bitrate")]
    pub custom_bitrate_kbps: u32,
    pub scaled_width: u32,
    pub scaled_height: u32,
    #[serde(default = "default_fps_div")]
    pub fps_divisor: u32,
    pub encoder_id: String,
    pub encoder_settings_json: String,
}

impl Default for DestinationConfig {
    fn default() -> Self {
        Self {
            id: generate_uuid_v4(),
            platform_id: "twitch".to_string(),
            display_name: "Twitch".to_string(),
            protocol: Protocol::Rtmp,
            ingest_url: String::new(),
            stream_key: String::new(),
            auth_username: String::new(),
            auth_password: String::new(),
            enabled: true,
            auto_start: true,
            sync_stop: true,
            start_delay_sec: 0,
            audio_track: 1,
            audio_bitrate_kbps: 0,
            scene_name: String::new(),
            video_mode: VideoEncodingMode::ShareMainStream,
            custom_bitrate_kbps: 6000,
            scaled_width: 0,
            scaled_height: 0,
            fps_divisor: 1,
            encoder_id: String::new(),
            encoder_settings_json: String::new(),
        }
    }
}

impl DestinationConfig {
    pub fn sanitized(mut self) -> Self {
        if self.id.trim().is_empty() {
            self.id = generate_uuid_v4();
        }
        self.platform_id = self.platform_id.trim().to_ascii_lowercase();
        if self.platform_id.is_empty() {
            self.platform_id = "custom".to_string();
        }
        self.display_name = self.display_name.trim().to_string();
        if self.display_name.is_empty() {
            self.display_name = self.platform_id.clone();
        }
        self.ingest_url = self.ingest_url.trim().to_string();
        self.stream_key = self.stream_key.trim().to_string();
        self.scene_name = self.scene_name.trim().to_string();
        self.start_delay_sec = self.start_delay_sec.clamp(0, 60);
        self.audio_track = if (AUDIO_TRACK_FOLLOW_VOD..=6).contains(&self.audio_track) {
            self.audio_track
        } else {
            1
        };
        if self.audio_bitrate_kbps != 0 && !(32..=512).contains(&self.audio_bitrate_kbps) {
            self.audio_bitrate_kbps = 0;
        }
        self.custom_bitrate_kbps = self.custom_bitrate_kbps.clamp(500, 51_000);
        self.fps_divisor = self.fps_divisor.clamp(1, 8);
        if self.scaled_width == 0 || self.scaled_height == 0 {
            self.scaled_width = 0;
            self.scaled_height = 0;
        } else {
            self.scaled_width = self.scaled_width.clamp(160, 7680) & !1;
            self.scaled_height = self.scaled_height.clamp(120, 4320) & !1;
        }
        if self.video_mode != VideoEncodingMode::CustomEncoder {
            self.encoder_id.clear();
            self.encoder_settings_json.clear();
        }
        self
    }

    pub fn overrides_video_geometry(&self) -> bool {
        (self.scaled_width > 0 && self.scaled_height > 0) || self.fps_divisor > 1
    }

    pub fn requires_stream_key(&self) -> bool {
        self.protocol == Protocol::Rtmp && !crate::url::url_carries_embedded_key(&self.ingest_url)
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct MultistreamConfig {
    #[serde(default = "default_schema")]
    pub schema_version: u32,
    #[serde(default)]
    pub destinations: Vec<DestinationConfig>,
}

impl Default for MultistreamConfig {
    fn default() -> Self {
        Self {
            schema_version: CONFIG_SCHEMA_VERSION,
            destinations: Vec::new(),
        }
    }
}

impl MultistreamConfig {
    pub fn sanitized(mut self) -> Self {
        self.schema_version = CONFIG_SCHEMA_VERSION;
        let mut seen = HashSet::new();
        self.destinations = self
            .destinations
            .into_iter()
            .map(|mut d| {
                d = d.sanitized();
                while seen.contains(&d.id) {
                    d.id = generate_uuid_v4();
                }
                seen.insert(d.id.clone());
                d
            })
            .collect();
        self
    }

    /// Parses native v1 `{ "destinations": [...] }` JSON or legacy `{ "platforms": [...] }` exports.
    pub fn from_json_auto(raw: &str) -> Result<Self, String> {
        let val: Value = serde_json::from_str(raw).map_err(|e| format!("Invalid JSON: {e}"))?;
        if val.get("destinations").is_some() {
            let cfg: MultistreamConfig =
                serde_json::from_value(val).map_err(|e| format!("Invalid config schema: {e}"))?;
            return Ok(cfg.sanitized());
        }
        let Some(arr) = val.get("platforms").and_then(Value::as_array) else {
            return Err("JSON must contain a 'destinations' (or legacy 'platforms') array.".into());
        };
        let mut out = Vec::with_capacity(arr.len());
        for item in arr {
            let mut d = DestinationConfig::default();
            if let Some(v) = item.get("uuid").and_then(Value::as_str) {
                d.id = v.to_string();
            }
            if let Some(v) = item.get("platform_id").and_then(Value::as_str) {
                d.platform_id = v.to_string();
            }
            if let Some(v) = item.get("display_name").and_then(Value::as_str) {
                d.display_name = v.to_string();
            }
            if let Some(v) = item.get("protocol").and_then(Value::as_str) {
                d.protocol = Protocol::parse_loose(v);
            }
            if let Some(v) = item.get("custom_rtmp_url").and_then(Value::as_str) {
                d.ingest_url = v.to_string();
                if d.protocol == Protocol::Srt
                    && crate::url::infer_protocol(&d.ingest_url) == Some(Protocol::Rist)
                {
                    d.protocol = Protocol::Rist;
                }
            }
            if let Some(v) = item.get("stream_key").and_then(Value::as_str) {
                d.stream_key = v.to_string();
            }
            if let Some(v) = item.get("auth_username").and_then(Value::as_str) {
                d.auth_username = v.to_string();
            }
            if let Some(v) = item.get("auth_password").and_then(Value::as_str) {
                d.auth_password = v.to_string();
            }
            if let Some(v) = item.get("enabled").and_then(Value::as_bool) {
                d.enabled = v;
            }
            if let Some(v) = item.get("auto_start").and_then(Value::as_bool) {
                d.auto_start = v;
            }
            if let Some(v) = item.get("sync_stop").and_then(Value::as_bool) {
                d.sync_stop = v;
            }
            if let Some(v) = item.get("audio_track").and_then(Value::as_i64) {
                d.audio_track = v as i32;
            }
            if let Some(v) = item.get("scene_name").and_then(Value::as_str) {
                d.scene_name = v.to_string();
            }
            if let Some(enc) = item.get("encoder") {
                let use_defaults = enc
                    .get("use_obs_defaults")
                    .and_then(Value::as_bool)
                    .unwrap_or(true);
                let qmode = enc.get("quality_mode").and_then(Value::as_i64).unwrap_or(0);
                d.video_mode = if !use_defaults {
                    VideoEncodingMode::CustomEncoder
                } else if qmode == 1 {
                    VideoEncodingMode::PlatformSuggested
                } else if qmode == 2 {
                    VideoEncodingMode::CustomBitrate
                } else {
                    VideoEncodingMode::ShareMainStream
                };
                if let Some(v) = enc.get("custom_bitrate").and_then(Value::as_u64) {
                    d.custom_bitrate_kbps = v as u32;
                } else if let Some(v) = enc.get("bitrate").and_then(Value::as_u64) {
                    d.custom_bitrate_kbps = v as u32;
                }
                if let Some(v) = enc.get("scaled_width").and_then(Value::as_u64) {
                    d.scaled_width = v as u32;
                }
                if let Some(v) = enc.get("scaled_height").and_then(Value::as_u64) {
                    d.scaled_height = v as u32;
                }
                if let Some(v) = enc.get("fps_divisor").and_then(Value::as_u64) {
                    d.fps_divisor = v as u32;
                }
                if let Some(v) = enc.get("audio_bitrate").and_then(Value::as_u64) {
                    d.audio_bitrate_kbps = v as u32;
                }
                if let Some(v) = enc.get("encoder").and_then(Value::as_str) {
                    d.encoder_id = v.to_string();
                }
                if let Some(v) = enc.get("settings_json").and_then(Value::as_str) {
                    d.encoder_settings_json = v.to_string();
                }
            }
            out.push(d);
        }
        Ok(MultistreamConfig {
            schema_version: CONFIG_SCHEMA_VERSION,
            destinations: out,
        }
        .sanitized())
    }
}

/// Safe atomic JSON store with `.bak` recovery and corruption write-lock guard.
#[derive(Debug, Default)]
pub struct ConfigStore {
    path: Option<PathBuf>,
    config: MultistreamConfig,
    writable: bool,
    recovered_from_backup: bool,
    last_error: String,
}

impl ConfigStore {
    pub fn new() -> Self {
        Self {
            path: None,
            config: MultistreamConfig::default(),
            writable: true,
            recovered_from_backup: false,
            last_error: String::new(),
        }
    }

    pub fn config(&self) -> &MultistreamConfig {
        &self.config
    }

    pub fn is_writable(&self) -> bool {
        self.writable
    }

    pub fn recovered_from_backup(&self) -> bool {
        self.recovered_from_backup
    }

    pub fn last_error(&self) -> &str {
        &self.last_error
    }

    pub fn load_from(&mut self, path: &Path) -> Result<(), String> {
        self.path = Some(path.to_path_buf());
        let bak = backup_path(path);

        if path.exists() {
            if let Ok(raw) = fs::read_to_string(path) {
                if let Ok(cfg) = MultistreamConfig::from_json_auto(&raw) {
                    self.config = cfg;
                    self.writable = true;
                    self.recovered_from_backup = false;
                    self.last_error.clear();
                    return Ok(());
                }
            }
        }

        if bak.exists() {
            if let Ok(raw) = fs::read_to_string(&bak) {
                if let Ok(cfg) = MultistreamConfig::from_json_auto(&raw) {
                    self.config = cfg;
                    self.writable = true;
                    self.recovered_from_backup = true;
                    self.last_error = "Recovered destinations from backup config.".to_string();
                    return Ok(());
                }
            }
        }

        if path.exists() || bak.exists() {
            // Preserve unreadable files on disk instead of wiping them on exit.
            self.writable = false;
            self.last_error =
                "Saved config could not be read; writes disabled to preserve existing files."
                    .to_string();
            return Err(self.last_error.clone());
        }

        self.config = MultistreamConfig::default();
        self.writable = true;
        self.recovered_from_backup = false;
        self.last_error.clear();
        Ok(())
    }

    pub fn save(&mut self) -> Result<(), String> {
        if !self.writable {
            return Err(if self.last_error.is_empty() {
                "Config store is locked read-only to preserve unreadable files.".to_string()
            } else {
                self.last_error.clone()
            });
        }
        let Some(path) = self.path.clone() else {
            return Err("Config file path is not initialized.".to_string());
        };
        if let Some(parent) = path.parent() {
            if !parent.as_os_str().is_empty() {
                fs::create_dir_all(parent).map_err(|e| format!("mkdir failed: {e}"))?;
            }
        }
        self.config = std::mem::take(&mut self.config).sanitized();
        let json = serde_json::to_string_pretty(&self.config)
            .map_err(|e| format!("serialize failed: {e}"))?;

        let tmp = path.with_extension("json.tmp");
        let bak = backup_path(&path);
        fs::write(&tmp, json.as_bytes()).map_err(|e| format!("write tmp failed: {e}"))?;

        if path.exists() && !self.recovered_from_backup {
            let _ = fs::copy(&path, &bak);
        }
        if path.exists() {
            let _ = fs::remove_file(&path);
        }
        fs::rename(&tmp, &path).map_err(|e| format!("atomic rename failed: {e}"))?;
        self.recovered_from_backup = false;
        Ok(())
    }

    pub fn upsert(&mut self, dest: DestinationConfig) -> Result<String, String> {
        let dest = dest.sanitized();
        let id = dest.id.clone();
        if let Some(slot) = self.config.destinations.iter_mut().find(|d| d.id == id) {
            *slot = dest;
        } else {
            self.config.destinations.push(dest);
        }
        self.save()?;
        Ok(id)
    }

    pub fn remove(&mut self, id: &str) -> Result<bool, String> {
        let before = self.config.destinations.len();
        self.config.destinations.retain(|d| d.id != id);
        let removed = self.config.destinations.len() != before;
        if removed {
            self.save()?;
        }
        Ok(removed)
    }

    pub fn move_item(&mut self, id: &str, delta: i32) -> Result<bool, String> {
        let Some(pos) = self.config.destinations.iter().position(|d| d.id == id) else {
            return Ok(false);
        };
        let target = if delta < 0 {
            if pos == 0 {
                return Ok(false);
            }
            pos - 1
        } else if pos + 1 < self.config.destinations.len() {
            pos + 1
        } else {
            return Ok(false);
        };
        self.config.destinations.swap(pos, target);
        self.save()?;
        Ok(true)
    }

    pub fn duplicate(&mut self, id: &str) -> Result<Option<String>, String> {
        let Some(pos) = self.config.destinations.iter().position(|d| d.id == id) else {
            return Ok(None);
        };
        let mut copy = self.config.destinations[pos].clone();
        copy.id = generate_uuid_v4();
        let suffix = " (Copy)";
        let max_base = 64 - suffix.len();
        let mut base = copy.display_name.trim().to_string();
        if base.chars().count() > max_base {
            base = base.chars().take(max_base).collect();
        }
        copy.display_name = format!("{base}{suffix}");
        let new_id = copy.id.clone();
        self.config.destinations.insert(pos + 1, copy);
        self.save()?;
        Ok(Some(new_id))
    }

    pub fn export_json(&self) -> String {
        serde_json::to_string_pretty(&self.config).unwrap_or_else(|_| "{}".to_string())
    }

    pub fn export_json_sanitized(&self) -> String {
        let mut sanitized = self.config.clone();
        for d in &mut sanitized.destinations {
            d.stream_key.clear();
            d.auth_password.clear();
            d.ingest_url = crate::url::strip_srt_passphrase(&d.ingest_url);
        }
        serde_json::to_string_pretty(&sanitized).unwrap_or_else(|_| "{}".to_string())
    }

    pub fn import_json(&mut self, raw: &str) -> Result<usize, String> {
        let parsed = MultistreamConfig::from_json_auto(raw)?;
        let count = parsed.destinations.len();
        self.config = parsed;
        self.writable = true;
        self.save()?;
        Ok(count)
    }
}

fn backup_path(path: &Path) -> PathBuf {
    let mut os = path.as_os_str().to_os_string();
    os.push(".bak");
    PathBuf::from(os)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp_dir(tag: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!(
            "obs_multistream_test_{tag}_{}",
            SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap_or_default()
                .as_nanos()
        ));
        fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    fn saves_recovers_backup_and_locks_on_corruption() {
        let dir = temp_dir("recovery");
        let path = dir.join("config.json");
        let bak = backup_path(&path);

        let mut store = ConfigStore::new();
        store.load_from(&path).unwrap();
        let d = DestinationConfig {
            platform_id: "youtube".into(),
            display_name: "YouTube Main".into(),
            ingest_url: "rtmps://a.rtmps.youtube.com:443/live2/".into(),
            stream_key: "secret".into(),
            ..Default::default()
        };
        store.upsert(d).unwrap();
        // Second save creates .bak
        store.save().unwrap();
        assert!(bak.exists());

        // Corrupt primary; store must recover from .bak
        fs::write(&path, "{broken json").unwrap();
        let mut recovered = ConfigStore::new();
        recovered.load_from(&path).unwrap();
        assert!(recovered.recovered_from_backup());
        assert_eq!(recovered.config().destinations.len(), 1);

        // Corrupt both; store must lock read-only rather than wiping files
        fs::write(&bak, "also broken").unwrap();
        let mut locked = ConfigStore::new();
        assert!(locked.load_from(&path).is_err());
        assert!(!locked.is_writable());
        assert!(locked.save().is_err());

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn imports_legacy_platforms_json_format() {
        let legacy = r#"{
            "schema_version": 1,
            "platforms": [{
                "uuid": "abc-123",
                "platform_id": "velora",
                "display_name": "Velora",
                "protocol": "WHIP",
                "custom_rtmp_url": "https://publish.velora.tv/live/token?direction=whip",
                "audio_track": 0,
                "encoder": { "use_obs_defaults": true, "quality_mode": 0, "scaled_width": 1280, "scaled_height": 720, "fps_divisor": 2 }
            }]
        }"#;
        let cfg = MultistreamConfig::from_json_auto(legacy).unwrap();
        assert_eq!(cfg.destinations.len(), 1);
        let d = &cfg.destinations[0];
        assert_eq!(d.protocol, Protocol::Whip);
        assert_eq!(d.audio_track, 0);
        assert_eq!(d.scaled_width, 1280);
        assert_eq!(d.scaled_height, 720);
        assert_eq!(d.fps_divisor, 2);
    }

    #[test]
    fn duplicate_sanitized_export_and_delay_clamp() {
        let dir = temp_dir("dup_export");
        let path = dir.join("config.json");
        let mut store = ConfigStore::new();
        store.load_from(&path).unwrap();

        let id1 = store
            .upsert(DestinationConfig {
                platform_id: "twitch".into(),
                display_name: "My Main Twitch Channel With A Fairly Long Name That Exceeds Limit"
                    .into(),
                ingest_url: "rtmp://live.twitch.tv/app/".into(),
                stream_key: "live_secret_123".into(),
                auth_password: "rtmp_password".into(),
                start_delay_sec: 120,
                ..Default::default()
            })
            .unwrap();
        assert_eq!(store.config().destinations[0].start_delay_sec, 60);

        store
            .upsert(DestinationConfig {
                platform_id: "custom".into(),
                display_name: "SRT Feed".into(),
                protocol: Protocol::Srt,
                ingest_url: "srt://ingest.example.com:9000?streamid=pub&passphrase=topsecret123&latency=150000".into(),
                ..Default::default()
            })
            .unwrap();

        let dup_id = store.duplicate(&id1).unwrap().expect("should duplicate");
        assert_eq!(store.config().destinations.len(), 3);
        assert_eq!(store.config().destinations[1].id, dup_id);
        assert!(store.config().destinations[1]
            .display_name
            .ends_with(" (Copy)"));
        assert!(store.config().destinations[1].display_name.chars().count() <= 64);

        let clean_json = store.export_json_sanitized();
        assert!(!clean_json.contains("live_secret_123"));
        assert!(!clean_json.contains("rtmp_password"));
        assert!(!clean_json.contains("topsecret123"));
        assert!(clean_json.contains("streamid=pub"));
        assert!(clean_json.contains("latency=150000"));

        let _ = fs::remove_dir_all(&dir);
    }
}
