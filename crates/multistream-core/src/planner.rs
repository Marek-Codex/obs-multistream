use crate::config::{DestinationConfig, VideoEncodingMode, AUDIO_TRACK_FOLLOW_VOD};
use crate::url::Protocol;
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct EncoderInfo {
    pub id: String,
    pub codec: String,
    pub bitrate_kbps: u32,
    pub rate_control: String,
    pub keyint_sec: u32,
    pub width: u32,
    pub height: u32,
    pub fps_num: u32,
    pub fps_den: u32,
    pub is_hdr: bool,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct AudioEncoderInfo {
    pub slot: u32,
    pub mixer_index: u32,
    pub id: String,
    pub codec: String,
    pub bitrate_kbps: u32,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct VodTrackStatus {
    pub available: bool,
    pub track: i32,
    pub reason: String,
}

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct ObsRuntimeSnapshot {
    pub main_stream_active: bool,
    pub main_video: Option<EncoderInfo>,
    pub main_audio: Vec<AudioEncoderInfo>,
    pub recording_active: bool,
    pub recording_video: Option<EncoderInfo>,
    pub audio_channels: u32,
    pub audio_sample_rate: u32,
    pub vod_track: VodTrackStatus,
    pub output_supported_video_codecs: Vec<String>,
    #[serde(default)]
    pub fallback_h264_encoder_id: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(tag = "kind", rename_all = "snake_case")]
pub enum VideoPlan {
    BorrowMainVideo,
    BorrowRecordingVideo,
    DedicatedVideo {
        encoder_id: String,
        inherit_from_main: bool,
        bitrate_kbps: u32,
        force_cbr: bool,
        force_keyint_sec: u32,
        scaled_width: u32,
        scaled_height: u32,
        fps_divisor: u32,
        apply_service_settings: bool,
        custom_settings_json: String,
        share_key: String,
        note: String,
    },
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(tag = "kind", rename_all = "snake_case")]
pub enum AudioPlan {
    BorrowMainAudio {
        slot: u32,
        resolved_track: i32,
    },
    DedicatedAudio {
        encoder_id: String,
        resolved_track: i32,
        bitrate_kbps: u32,
        is_opus: bool,
        apply_service_settings: bool,
        share_key: String,
    },
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct LaunchPlan {
    pub output_id: String,
    pub service_id: String,
    pub resolved_audio_track: i32,
    pub video: VideoPlan,
    pub audio: AudioPlan,
    pub summary: String,
}

/// Platform-specific codec compatibility policy.
pub fn platform_allows_video_codec(platform_id: &str, protocol: Protocol, codec: &str) -> bool {
    if protocol == Protocol::Whip {
        if matches!(platform_id, "velora" | "restream") {
            return codec == "h264";
        }
        return matches!(codec, "h264" | "av1" | "hevc");
    }
    match platform_id {
        "youtube" | "cloudflare" => matches!(codec, "h264" | "hevc" | "av1"),
        "bilibili" | "chzzk" => matches!(codec, "h264" | "hevc"),
        "vimeo" if protocol.is_mpegts() => matches!(codec, "h264" | "hevc"),
        "twitch" | "kick" | "rumble" | "steam" | "facebook" | "linkedin" | "x" | "picarto"
        | "piczel" | "vimeo" | "razo" | "parti" | "soop" | "dlive" | "vk" | "odysee"
        | "mixcloud" | "telegram" | "mux" | "ivs" | "niconico" | "nimo" | "vaughn"
        | "angelthump" => codec == "h264",
        _ => true,
    }
}

fn pick_fallback_h264(snap: &ObsRuntimeSnapshot) -> (String, bool) {
    let raw = snap.fallback_h264_encoder_id.trim();
    let id = if raw.is_empty() {
        "obs_x264".to_string()
    } else {
        raw.to_string()
    };
    let lower = id.to_ascii_lowercase();
    let is_hw = lower.contains("nvenc")
        || lower.contains("qsv")
        || lower.contains("amf")
        || lower.contains("vt");
    (id, is_hw)
}

/// Suggested starting bitrate (kbps) for a platform, resolution, FPS, and codec.
pub fn suggested_video_bitrate_kbps(platform_id: &str, height: u32, fps: f64, codec: &str) -> u32 {
    match platform_id {
        "youtube" => {
            let eff = codec == "av1" || codec == "hevc";
            let hi_fps = fps > 30.5;
            if height > 1440 {
                if eff {
                    if hi_fps {
                        35_000
                    } else {
                        30_000
                    }
                } else if hi_fps {
                    50_000
                } else {
                    42_000
                }
            } else if height > 1080 {
                if eff {
                    if hi_fps {
                        24_000
                    } else {
                        15_000
                    }
                } else if hi_fps {
                    34_000
                } else {
                    21_000
                }
            } else if height > 720 {
                if eff {
                    if hi_fps {
                        12_000
                    } else {
                        10_000
                    }
                } else if hi_fps {
                    17_000
                } else {
                    14_000
                }
            } else if height > 480 {
                if eff {
                    6_000
                } else {
                    8_000
                }
            } else if eff {
                3_000
            } else {
                4_000
            }
        }
        "kick" | "rumble" | "chzzk" | "soop" | "vk" => 8_000,
        "ivs" => 8_500,
        "x" => 9_000,
        "steam" => 7_000,
        "twitch" | "facebook" | "linkedin" | "razo" | "parti" | "dlive" | "odysee" | "mixcloud"
        | "telegram" | "mux" => 6_000,
        _ => 0,
    }
}

fn canonical_share_key(parts: &[(&str, String)]) -> String {
    parts
        .iter()
        .map(|(k, v)| format!("{k}={v}"))
        .collect::<Vec<_>>()
        .join("|")
}

fn normalize_json_for_key(raw: &str) -> String {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return "{}".to_string();
    }
    match serde_json::from_str::<serde_json::Value>(trimmed) {
        Ok(val) => serde_json::to_string(&val).unwrap_or_else(|_| trimmed.to_string()),
        Err(_) => trimmed.to_string(),
    }
}

/// Summary of encoder reuse and estimated total upload bitrate across enabled destinations.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct PreflightSummary {
    pub destination_count: usize,
    pub dedicated_video_encoders: usize,
    pub borrowed_destinations: usize,
    pub estimated_upload_kbps: u32,
}

/// Plans all enabled destinations and reports how many distinct video encoders and how much
/// aggregate upload bitrate the current multistream configuration will consume.
pub fn summarize_preflight(
    configs: &[DestinationConfig],
    snap: &ObsRuntimeSnapshot,
) -> PreflightSummary {
    use std::collections::BTreeMap;

    let mut dedicated_br: BTreeMap<String, u32> = BTreeMap::new();
    let mut borrowed_destinations = 0usize;
    let mut destination_count = 0usize;
    let mut upload_kbps = 0u32;

    for cfg in configs.iter().filter(|c| c.enabled) {
        let Ok(plan) = plan_launch(cfg, snap) else {
            continue;
        };
        destination_count += 1;
        match plan.video {
            VideoPlan::BorrowMainVideo => {
                borrowed_destinations += 1;
                if let Some(ref mv) = snap.main_video {
                    upload_kbps = upload_kbps.saturating_add(mv.bitrate_kbps);
                }
            }
            VideoPlan::BorrowRecordingVideo => {
                borrowed_destinations += 1;
                if let Some(ref rv) = snap.recording_video {
                    upload_kbps = upload_kbps.saturating_add(rv.bitrate_kbps);
                }
            }
            VideoPlan::DedicatedVideo {
                share_key,
                bitrate_kbps,
                ..
            } => {
                dedicated_br.entry(share_key).or_insert(bitrate_kbps);
                upload_kbps = upload_kbps.saturating_add(bitrate_kbps);
            }
        }
        match plan.audio {
            AudioPlan::BorrowMainAudio { .. } => {
                if let Some(ma) = snap.main_audio.first() {
                    upload_kbps = upload_kbps.saturating_add(ma.bitrate_kbps);
                }
            }
            AudioPlan::DedicatedAudio { bitrate_kbps, .. } => {
                upload_kbps = upload_kbps.saturating_add(bitrate_kbps);
            }
        }
    }

    PreflightSummary {
        destination_count,
        dedicated_video_encoders: dedicated_br.len(),
        borrowed_destinations,
        estimated_upload_kbps: upload_kbps,
    }
}

/// Validates a destination against current OBS runtime state and produces an
/// encoder-sharing launch plan without mutating OBS's live encoders.
pub fn plan_launch(
    cfg: &DestinationConfig,
    snap: &ObsRuntimeSnapshot,
) -> Result<LaunchPlan, String> {
    if !cfg.enabled {
        return Err("Destination is disabled.".to_string());
    }
    crate::url::validate_ingest_url(&cfg.ingest_url, cfg.protocol)?;

    if cfg.platform_id == "velora" && cfg.protocol == Protocol::Whip && !cfg.stream_key.is_empty() {
        return Err(
            "Velora puts the key inside its WHIP URL — leave Bearer token empty.".to_string(),
        );
    }
    if cfg.requires_stream_key() && cfg.stream_key.is_empty() {
        return Err("Missing stream key.".to_string());
    }

    // 1. Resolve audio track safely (NEVER silently fall back from VOD to Track 1!).
    let resolved_track = if cfg.audio_track == AUDIO_TRACK_FOLLOW_VOD {
        if !snap.vod_track.available {
            return Err(if snap.vod_track.reason.is_empty() {
                "OBS VOD track is unavailable.".to_string()
            } else {
                snap.vod_track.reason.clone()
            });
        }
        snap.vod_track.track.clamp(1, 6)
    } else {
        cfg.audio_track.clamp(1, 6)
    };
    let mix_idx = (resolved_track - 1) as u32;

    // Kick requires stereo <= 48 kHz.
    if cfg.platform_id == "kick"
        && ((snap.audio_channels > 0 && snap.audio_channels != 2)
            || snap.audio_sample_rate > 48_000)
    {
        return Err(
            "Kick requires stereo audio at 48 kHz or lower. Check OBS Settings → Audio."
                .to_string(),
        );
    }

    // 2. Video plan
    let main_vid = snap.main_video.as_ref();
    let rec_vid = snap.recording_video.as_ref();
    let video_plan = match cfg.video_mode {
        VideoEncodingMode::ShareRecording => {
            let Some(rv) = rec_vid else {
                return Err(
                    "Start recording first (or switch Video Encoding to Share Main Stream)."
                        .to_string(),
                );
            };
            if cfg.protocol == Protocol::Rtmp
                && cfg.scene_name.is_empty()
                && !cfg.overrides_video_geometry()
                && platform_allows_video_codec(&cfg.platform_id, cfg.protocol, &rv.codec)
                && (snap.output_supported_video_codecs.is_empty()
                    || snap.output_supported_video_codecs.contains(&rv.codec))
            {
                VideoPlan::BorrowRecordingVideo
            } else {
                let target_codec_ok =
                    platform_allows_video_codec(&cfg.platform_id, cfg.protocol, &rv.codec);
                let (enc_id, _) = if target_codec_ok {
                    (rv.id.clone(), false)
                } else {
                    pick_fallback_h264(snap)
                };
                let (sw, sh) = (cfg.scaled_width, cfg.scaled_height);
                let div = cfg.fps_divisor.max(1);
                let key = canonical_share_key(&[
                    ("proto", cfg.protocol.as_str().into()),
                    ("enc", enc_id.clone()),
                    ("br", rv.bitrate_kbps.to_string()),
                    ("rc", "CBR".into()),
                    ("ki", "2".into()),
                    ("w", sw.to_string()),
                    ("h", sh.to_string()),
                    ("div", div.to_string()),
                    ("scene", cfg.scene_name.clone()),
                ]);
                VideoPlan::DedicatedVideo {
                    encoder_id: enc_id,
                    inherit_from_main: target_codec_ok,
                    bitrate_kbps: rv.bitrate_kbps.clamp(500, 51_000),
                    force_cbr: true,
                    force_keyint_sec: 2,
                    scaled_width: sw,
                    scaled_height: sh,
                    fps_divisor: div,
                    apply_service_settings: cfg.protocol != Protocol::Rtmp,
                    custom_settings_json: String::new(),
                    share_key: key,
                    note: "From recording preset".to_string(),
                }
            }
        }
        VideoEncodingMode::ShareMainStream => {
            let Some(mv) = main_vid else {
                return Err("Start OBS's main stream first (or pick a dedicated encoder under Output Overrides).".to_string());
            };
            plan_share_main_video(cfg, mv, snap)?
        }
        VideoEncodingMode::PlatformSuggested => {
            let mv = main_vid.ok_or_else(|| {
                "Start OBS's main stream first so encoder defaults can be inherited.".to_string()
            })?;
            let eff_h = if cfg.scaled_height > 0 {
                cfg.scaled_height
            } else {
                mv.height
            };
            let fps = if mv.fps_den > 0 {
                (mv.fps_num as f64 / mv.fps_den as f64) / cfg.fps_divisor.max(1) as f64
            } else {
                30.0
            };
            let codec_ok = platform_allows_video_codec(&cfg.platform_id, cfg.protocol, &mv.codec);
            let (enc_id, _) = if codec_ok {
                (mv.id.clone(), false)
            } else {
                pick_fallback_h264(snap)
            };
            let target_codec = if codec_ok { mv.codec.as_str() } else { "h264" };
            let suggested =
                suggested_video_bitrate_kbps(&cfg.platform_id, eff_h, fps, target_codec);
            if suggested == 0 {
                return Err("No suggested bitrate preset for this platform — choose Custom Bitrate or Share Main Stream.".to_string());
            }
            let key = canonical_share_key(&[
                ("proto", cfg.protocol.as_str().into()),
                ("enc", enc_id.clone()),
                ("br", suggested.to_string()),
                ("rc", "CBR".into()),
                ("ki", "2".into()),
                ("w", cfg.scaled_width.to_string()),
                ("h", cfg.scaled_height.to_string()),
                ("div", cfg.fps_divisor.max(1).to_string()),
                ("scene", cfg.scene_name.clone()),
            ]);
            VideoPlan::DedicatedVideo {
                encoder_id: enc_id,
                inherit_from_main: codec_ok,
                bitrate_kbps: suggested,
                force_cbr: true,
                force_keyint_sec: 2,
                scaled_width: cfg.scaled_width,
                scaled_height: cfg.scaled_height,
                fps_divisor: cfg.fps_divisor.max(1),
                apply_service_settings: cfg.protocol != Protocol::Rtmp,
                custom_settings_json: String::new(),
                share_key: key,
                note: format!("Suggested {suggested} Kbps"),
            }
        }
        VideoEncodingMode::CustomBitrate => {
            let mv = main_vid.ok_or_else(|| {
                "Start OBS's main stream first (or pick Custom Encoder).".to_string()
            })?;
            let codec_ok = platform_allows_video_codec(&cfg.platform_id, cfg.protocol, &mv.codec);
            let (enc_id, _) = if codec_ok {
                (mv.id.clone(), false)
            } else {
                pick_fallback_h264(snap)
            };
            let br = cfg.custom_bitrate_kbps.clamp(500, 51_000);
            let key = canonical_share_key(&[
                ("proto", cfg.protocol.as_str().into()),
                ("enc", enc_id.clone()),
                ("br", br.to_string()),
                ("rc", "CBR".into()),
                ("ki", "2".into()),
                ("w", cfg.scaled_width.to_string()),
                ("h", cfg.scaled_height.to_string()),
                ("div", cfg.fps_divisor.max(1).to_string()),
                ("scene", cfg.scene_name.clone()),
            ]);
            VideoPlan::DedicatedVideo {
                encoder_id: enc_id,
                inherit_from_main: codec_ok,
                bitrate_kbps: br,
                force_cbr: true,
                force_keyint_sec: 2,
                scaled_width: cfg.scaled_width,
                scaled_height: cfg.scaled_height,
                fps_divisor: cfg.fps_divisor.max(1),
                apply_service_settings: cfg.protocol != Protocol::Rtmp,
                custom_settings_json: String::new(),
                share_key: key,
                note: format!("Custom {br} Kbps"),
            }
        }
        VideoEncodingMode::CustomEncoder => {
            let enc_id = if cfg.encoder_id.trim().is_empty() {
                main_vid
                    .map(|m| m.id.clone())
                    .ok_or_else(|| "Pick a video encoder under Output Overrides.".to_string())?
            } else {
                cfg.encoder_id.trim().to_string()
            };
            let br = cfg.custom_bitrate_kbps.clamp(500, 51_000);
            let apply_svc = cfg.protocol != Protocol::Rtmp;
            let norm_json = normalize_json_for_key(&cfg.encoder_settings_json);
            let key = canonical_share_key(&[
                ("proto", cfg.protocol.as_str().into()),
                ("enc", enc_id.clone()),
                ("br", br.to_string()),
                ("svc", apply_svc.to_string()),
                ("json", norm_json),
                ("w", cfg.scaled_width.to_string()),
                ("h", cfg.scaled_height.to_string()),
                ("div", cfg.fps_divisor.max(1).to_string()),
                ("scene", cfg.scene_name.clone()),
            ]);
            VideoPlan::DedicatedVideo {
                encoder_id: enc_id,
                inherit_from_main: false,
                bitrate_kbps: br,
                force_cbr: false,
                force_keyint_sec: 0,
                scaled_width: cfg.scaled_width,
                scaled_height: cfg.scaled_height,
                fps_divisor: cfg.fps_divisor.max(1),
                apply_service_settings: apply_svc,
                custom_settings_json: cfg.encoder_settings_json.clone(),
                share_key: key,
                note: "Custom encoder".to_string(),
            }
        }
    };

    // 3. Audio plan (resolved independently of video!)
    let audio_plan = if cfg.protocol == Protocol::Whip {
        let br = if cfg.audio_bitrate_kbps > 0 {
            cfg.audio_bitrate_kbps
        } else {
            snap.main_audio
                .first()
                .map(|a| a.bitrate_kbps)
                .filter(|&b| b >= 32)
                .unwrap_or(160)
        };
        let key = canonical_share_key(&[
            ("codec", "opus".into()),
            ("track", resolved_track.to_string()),
            ("br", br.to_string()),
        ]);
        AudioPlan::DedicatedAudio {
            encoder_id: "ffmpeg_opus".to_string(),
            resolved_track,
            bitrate_kbps: br,
            is_opus: true,
            apply_service_settings: true,
            share_key: key,
        }
    } else if cfg.protocol == Protocol::Rtmp && cfg.audio_bitrate_kbps == 0 {
        if let Some(a) = snap
            .main_audio
            .iter()
            .find(|a| a.mixer_index == mix_idx && a.codec == "aac")
        {
            AudioPlan::BorrowMainAudio {
                slot: a.slot,
                resolved_track,
            }
        } else {
            let enc_id = snap
                .main_audio
                .iter()
                .find(|a| a.codec == "aac")
                .map(|a| a.id.clone())
                .unwrap_or_else(|| "ffmpeg_aac".to_string());
            let br = snap
                .main_audio
                .first()
                .map(|a| a.bitrate_kbps)
                .filter(|&b| b >= 32)
                .unwrap_or(160);
            let key = canonical_share_key(&[
                ("proto", cfg.protocol.as_str().into()),
                ("codec", "aac".into()),
                ("track", resolved_track.to_string()),
                ("br", br.to_string()),
            ]);
            AudioPlan::DedicatedAudio {
                encoder_id: enc_id,
                resolved_track,
                bitrate_kbps: br,
                is_opus: false,
                apply_service_settings: false,
                share_key: key,
            }
        }
    } else {
        // SRT/RIST requires ADTS framing via obs_service_apply_encoder_settings,
        // or user requested an explicit audio bitrate.
        let enc_id = snap
            .main_audio
            .iter()
            .find(|a| a.codec == "aac")
            .map(|a| a.id.clone())
            .unwrap_or_else(|| "ffmpeg_aac".to_string());
        let br = if cfg.audio_bitrate_kbps > 0 {
            cfg.audio_bitrate_kbps
        } else {
            snap.main_audio
                .first()
                .map(|a| a.bitrate_kbps)
                .filter(|&b| b >= 32)
                .unwrap_or(160)
        };
        let key = canonical_share_key(&[
            ("proto", cfg.protocol.as_str().into()),
            ("codec", "aac".into()),
            ("track", resolved_track.to_string()),
            ("br", br.to_string()),
        ]);
        AudioPlan::DedicatedAudio {
            encoder_id: enc_id,
            resolved_track,
            bitrate_kbps: br,
            is_opus: false,
            apply_service_settings: cfg.protocol.is_mpegts(),
            share_key: key,
        }
    };

    let track_tag = if cfg.audio_track == AUDIO_TRACK_FOLLOW_VOD {
        format!("VOD T{resolved_track}")
    } else {
        format!("Track {resolved_track}")
    };
    let summary = match (&video_plan, &audio_plan) {
        (VideoPlan::BorrowMainVideo, AudioPlan::BorrowMainAudio { .. }) => {
            format!("Zero-copy (OBS video + audio) · {track_tag}")
        }
        (VideoPlan::BorrowMainVideo, AudioPlan::DedicatedAudio { is_opus: true, .. }) => {
            format!("Zero-copy video · Opus audio · {track_tag}")
        }
        (VideoPlan::BorrowMainVideo, AudioPlan::DedicatedAudio { .. }) => {
            format!("Zero-copy video · Separate audio · {track_tag}")
        }
        (VideoPlan::BorrowRecordingVideo, AudioPlan::BorrowMainAudio { .. }) => {
            format!("Recording video · OBS audio · {track_tag}")
        }
        (VideoPlan::BorrowRecordingVideo, AudioPlan::DedicatedAudio { .. }) => {
            format!("Recording video · Separate audio · {track_tag}")
        }
        (VideoPlan::DedicatedVideo { note, .. }, AudioPlan::BorrowMainAudio { .. }) => {
            format!("{note} · OBS audio · {track_tag}")
        }
        (
            VideoPlan::DedicatedVideo { note, .. },
            AudioPlan::DedicatedAudio { is_opus: true, .. },
        ) => {
            format!("{note} · Opus · {track_tag}")
        }
        (VideoPlan::DedicatedVideo { note, .. }, AudioPlan::DedicatedAudio { .. }) => {
            format!("{note} · {track_tag}")
        }
    };

    Ok(LaunchPlan {
        output_id: cfg.protocol.obs_output_id().to_string(),
        service_id: cfg.protocol.obs_service_id().to_string(),
        resolved_audio_track: resolved_track,
        video: video_plan,
        audio: audio_plan,
        summary,
    })
}

fn plan_share_main_video(
    cfg: &DestinationConfig,
    mv: &EncoderInfo,
    snap: &ObsRuntimeSnapshot,
) -> Result<VideoPlan, String> {
    let std_h264 =
        cfg.protocol != Protocol::Whip && matches!(cfg.platform_id.as_str(), "twitch" | "kick");
    let managed = std_h264 || cfg.platform_id == "youtube" || cfg.protocol == Protocol::Whip;

    // Non-RTMP transports or custom scene/geometry overrides always need a dedicated encoder.
    let forced_dedicated = cfg.protocol != Protocol::Rtmp
        || !cfg.scene_name.is_empty()
        || cfg.overrides_video_geometry();

    if !managed && !forced_dedicated {
        if !snap.output_supported_video_codecs.is_empty()
            && !snap.output_supported_video_codecs.contains(&mv.codec)
        {
            return Err(format!(
                "Codec '{}' is not supported by {}. Pick a compatible encoder under Output Overrides.",
                mv.codec,
                cfg.protocol.as_str()
            ));
        }
        return Ok(VideoPlan::BorrowMainVideo);
    }

    // HDR safety checks on verified presets.
    if mv.is_hdr && (std_h264 || cfg.protocol == Protocol::Whip) {
        return Err(
            "This destination's automatic preset requires SDR video. Use SDR in OBS or set a custom encoder."
                .to_string(),
        );
    }
    if mv.is_hdr && cfg.platform_id == "youtube" && mv.codec != "hevc" {
        return Err(
            "YouTube HDR requires HEVC. Switch OBS to HEVC or pick an HEVC encoder.".into(),
        );
    }

    let codec_ok = platform_allows_video_codec(&cfg.platform_id, cfg.protocol, &mv.codec);
    let mut needs_adapt = forced_dedicated || !codec_ok;

    let mut scaled_w = cfg.scaled_width;
    let mut scaled_h = cfg.scaled_height;
    if std_h264 && scaled_w == 0 && scaled_h == 0 && mv.width > 0 && mv.height > 0 {
        let scale = (1920.0_f64 / mv.width as f64)
            .min(1080.0_f64 / mv.height as f64)
            .min(1.0);
        if scale < 0.999 {
            scaled_w = ((mv.width as f64 * scale).round() as u32).max(2) & !1;
            scaled_h = ((mv.height as f64 * scale).round() as u32).max(2) & !1;
            needs_adapt = true;
        }
    }
    if std_h264 && (scaled_w > 1920 || scaled_h > 1080) {
        return Err("Standard Twitch/Kick compatibility supports up to 1920x1080.".to_string());
    }

    let mut fps_div = cfg.fps_divisor.max(1);
    if managed && fps_div == 1 && mv.fps_den > 0 && mv.fps_num > 60 * mv.fps_den {
        fps_div = ((mv.fps_num as f64) / (60.0 * mv.fps_den as f64)).ceil() as u32;
        needs_adapt = true;
    }

    let max_keyint = if cfg.platform_id == "youtube" && cfg.protocol == Protocol::Rtmp {
        4
    } else {
        2
    };
    let mut force_cbr = false;
    let mut force_keyint = 0u32;
    if managed {
        if !mv.rate_control.is_empty() && !mv.rate_control.eq_ignore_ascii_case("CBR") {
            force_cbr = true;
            needs_adapt = true;
        }
        if mv.keyint_sec == 0 || mv.keyint_sec > max_keyint {
            force_keyint = 2;
            needs_adapt = true;
        }
    }

    let mut bitrate = mv.bitrate_kbps;
    if std_h264 {
        let cap = if cfg.platform_id == "kick" {
            8_000
        } else {
            6_000
        };
        if bitrate == 0 || bitrate > cap {
            bitrate = cap;
            needs_adapt = true;
        }
    }

    if !needs_adapt {
        return Ok(VideoPlan::BorrowMainVideo);
    }

    let (enc_id, fallback_is_hw) = if codec_ok {
        (mv.id.clone(), false)
    } else {
        pick_fallback_h264(snap)
    };
    let note = if !codec_ok {
        if fallback_is_hw {
            "Auto H.264 (GPU)".to_string()
        } else {
            "Auto H.264 (CPU)".to_string()
        }
    } else if cfg.protocol == Protocol::Whip {
        "WHIP video".to_string()
    } else if cfg.protocol.is_mpegts() {
        format!("{} video", cfg.protocol.as_str())
    } else if !cfg.scene_name.is_empty() {
        "Custom scene".to_string()
    } else {
        "Auto compatibility".to_string()
    };

    let key = canonical_share_key(&[
        ("proto", cfg.protocol.as_str().into()),
        ("enc", enc_id.clone()),
        ("br", bitrate.to_string()),
        (
            "rc",
            if force_cbr { "CBR" } else { &mv.rate_control }.to_string(),
        ),
        (
            "ki",
            if force_keyint > 0 {
                force_keyint
            } else {
                mv.keyint_sec
            }
            .to_string(),
        ),
        ("w", scaled_w.to_string()),
        ("h", scaled_h.to_string()),
        ("div", fps_div.to_string()),
        ("scene", cfg.scene_name.clone()),
    ]);

    Ok(VideoPlan::DedicatedVideo {
        encoder_id: enc_id,
        inherit_from_main: codec_ok,
        bitrate_kbps: bitrate.clamp(500, 51_000),
        force_cbr,
        force_keyint_sec: force_keyint,
        scaled_width: scaled_w,
        scaled_height: scaled_h,
        fps_divisor: fps_div,
        apply_service_settings: cfg.protocol != Protocol::Rtmp,
        custom_settings_json: String::new(),
        share_key: key,
        note,
    })
}

/// Converts an `OBS_OUTPUT_*` stop code and optional last-error string into clear UI text.
pub fn format_stop_reason(code: i32, last_error: &str) -> String {
    let base = match code {
        -1 => "Invalid ingest URL",
        -2 => "Could not reach the server",
        -3 => "Platform does not support this encoder or format",
        -4 => "Server rejected the stream key",
        -5 => "Connection lost",
        -6 => "Out of disk space",
        -7 => "Encoder failed",
        -8 => "Platform does not accept HDR",
        _ => "Disconnected",
    };
    let detail = last_error.trim();
    if detail.is_empty() {
        base.to_string()
    } else {
        format!("{base} — {detail}")
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn standard_1080p_h264_snap() -> ObsRuntimeSnapshot {
        ObsRuntimeSnapshot {
            main_stream_active: true,
            main_video: Some(EncoderInfo {
                id: "obs_nvenc_h264_tex".into(),
                codec: "h264".into(),
                bitrate_kbps: 6000,
                rate_control: "CBR".into(),
                keyint_sec: 2,
                width: 1920,
                height: 1080,
                fps_num: 60,
                fps_den: 1,
                is_hdr: false,
            }),
            main_audio: vec![
                AudioEncoderInfo {
                    slot: 0,
                    mixer_index: 0,
                    id: "ffmpeg_aac".into(),
                    codec: "aac".into(),
                    bitrate_kbps: 160,
                },
                AudioEncoderInfo {
                    slot: 1,
                    mixer_index: 1,
                    id: "ffmpeg_aac".into(),
                    codec: "aac".into(),
                    bitrate_kbps: 160,
                },
            ],
            audio_channels: 2,
            audio_sample_rate: 48_000,
            vod_track: VodTrackStatus {
                available: true,
                track: 2,
                reason: String::new(),
            },
            output_supported_video_codecs: vec!["h264".into(), "hevc".into(), "av1".into()],
            ..Default::default()
        }
    }

    #[test]
    fn zero_copy_borrows_main_video_and_vod_track_slot() {
        let cfg = DestinationConfig {
            platform_id: "youtube".into(),
            ingest_url: "rtmps://a.rtmps.youtube.com:443/live2/".into(),
            stream_key: "yt-key".into(),
            audio_track: AUDIO_TRACK_FOLLOW_VOD,
            ..Default::default()
        };
        let plan = plan_launch(&cfg, &standard_1080p_h264_snap()).unwrap();
        assert_eq!(plan.video, VideoPlan::BorrowMainVideo);
        assert_eq!(
            plan.audio,
            AudioPlan::BorrowMainAudio {
                slot: 1,
                resolved_track: 2
            }
        );
        assert!(plan.summary.contains("Zero-copy"));
        assert!(plan.summary.contains("VOD T2"));
    }

    #[test]
    fn refuses_vod_fallback_when_unavailable() {
        let mut snap = standard_1080p_h264_snap();
        snap.vod_track.available = false;
        snap.vod_track.reason = "Twitch VOD track is off in OBS.".into();
        let cfg = DestinationConfig {
            platform_id: "youtube".into(),
            ingest_url: "rtmps://a.rtmps.youtube.com:443/live2/".into(),
            stream_key: "yt-key".into(),
            audio_track: AUDIO_TRACK_FOLLOW_VOD,
            ..Default::default()
        };
        let err = plan_launch(&cfg, &snap).unwrap_err();
        assert!(err.contains("VOD track is off"));
    }

    #[test]
    fn adapts_1440p_hevc_main_to_1080p_h264_for_twitch() {
        let mut snap = standard_1080p_h264_snap();
        if let Some(ref mut v) = snap.main_video {
            v.codec = "hevc".into();
            v.width = 2560;
            v.height = 1440;
            v.bitrate_kbps = 12_000;
        }
        let cfg = DestinationConfig {
            platform_id: "twitch".into(),
            ingest_url: "rtmp://live.twitch.tv/app/".into(),
            stream_key: "tw-key".into(),
            ..Default::default()
        };
        let plan = plan_launch(&cfg, &snap).unwrap();
        match plan.video {
            VideoPlan::DedicatedVideo {
                encoder_id,
                scaled_width,
                scaled_height,
                bitrate_kbps,
                ..
            } => {
                assert_eq!(encoder_id, "obs_x264");
                assert_eq!((scaled_width, scaled_height), (1920, 1080));
                assert_eq!(bitrate_kbps, 6000);
            }
            other => panic!("expected DedicatedVideo, got {other:?}"),
        }
    }

    #[test]
    fn whip_uses_opus_and_rejects_velora_bearer_token() {
        let cfg = DestinationConfig {
            platform_id: "velora".into(),
            protocol: Protocol::Whip,
            ingest_url: "https://publish.velora.tv/live/abc?direction=whip".into(),
            stream_key: "should-be-empty".into(),
            ..Default::default()
        };
        assert!(plan_launch(&cfg, &standard_1080p_h264_snap()).is_err());

        let mut ok_cfg = cfg;
        ok_cfg.stream_key.clear();
        let plan = plan_launch(&ok_cfg, &standard_1080p_h264_snap()).unwrap();
        assert_eq!(plan.output_id, "whip_output");
        assert_eq!(plan.service_id, "whip_custom");
        assert!(matches!(
            plan.audio,
            AudioPlan::DedicatedAudio { is_opus: true, .. }
        ));
    }

    #[test]
    fn matching_custom_bitrate_destinations_share_canonical_video_key() {
        let snap = standard_1080p_h264_snap();
        let mut a = DestinationConfig {
            platform_id: "twitch".into(),
            ingest_url: "rtmp://live.twitch.tv/app/".into(),
            stream_key: "k1".into(),
            video_mode: VideoEncodingMode::CustomBitrate,
            custom_bitrate_kbps: 4500,
            scaled_width: 1280,
            scaled_height: 720,
            ..Default::default()
        };
        let mut b = a.clone();
        b.platform_id = "rumble".into();
        b.ingest_url = "rtmp://live.rumble.com/live/".into();
        b.stream_key = "k2".into();
        a.id = "a".into();
        b.id = "b".into();

        let pa = plan_launch(&a, &snap).unwrap();
        let pb = plan_launch(&b, &snap).unwrap();
        match (pa.video, pb.video) {
            (
                VideoPlan::DedicatedVideo { share_key: ka, .. },
                VideoPlan::DedicatedVideo { share_key: kb, .. },
            ) => assert_eq!(ka, kb),
            _ => panic!("expected DedicatedVideo for both"),
        }
    }

    #[test]
    fn borrows_recording_encoder_when_requested() {
        let mut snap = standard_1080p_h264_snap();
        snap.recording_active = true;
        snap.recording_video = snap.main_video.clone();
        let cfg = DestinationConfig {
            platform_id: "youtube".into(),
            ingest_url: "rtmps://a.rtmps.youtube.com:443/live2/".into(),
            stream_key: "yt".into(),
            video_mode: VideoEncodingMode::ShareRecording,
            ..Default::default()
        };
        let plan = plan_launch(&cfg, &snap).unwrap();
        assert_eq!(plan.video, VideoPlan::BorrowRecordingVideo);
    }

    #[test]
    fn prefers_gpu_h264_fallback_for_av1_main_to_twitch() {
        let mut snap = standard_1080p_h264_snap();
        snap.fallback_h264_encoder_id = "obs_nvenc_h264_tex".into();
        if let Some(ref mut v) = snap.main_video {
            v.id = "obs_nvenc_av1_tex".into();
            v.codec = "av1".into();
            v.bitrate_kbps = 10_000;
        }
        let cfg = DestinationConfig {
            platform_id: "twitch".into(),
            ingest_url: "rtmp://live.twitch.tv/app/".into(),
            stream_key: "tw-key".into(),
            ..Default::default()
        };
        let plan = plan_launch(&cfg, &snap).unwrap();
        match plan.video {
            VideoPlan::DedicatedVideo {
                encoder_id,
                note,
                bitrate_kbps,
                ..
            } => {
                assert_eq!(encoder_id, "obs_nvenc_h264_tex");
                assert_eq!(note, "Auto H.264 (GPU)");
                assert_eq!(bitrate_kbps, 6000);
            }
            other => panic!("expected DedicatedVideo, got {other:?}"),
        }
    }

    #[test]
    fn custom_encoder_different_bitrates_produce_distinct_share_keys() {
        let snap = standard_1080p_h264_snap();
        let make = |id: &str, br: u32| DestinationConfig {
            id: id.into(),
            platform_id: "twitch".into(),
            ingest_url: "rtmp://live.twitch.tv/app/".into(),
            stream_key: "k".into(),
            video_mode: VideoEncodingMode::CustomEncoder,
            encoder_id: "obs_nvenc_h264_tex".into(),
            encoder_settings_json: "{}".into(),
            custom_bitrate_kbps: br,
            ..Default::default()
        };
        let pa = plan_launch(&make("a", 6000), &snap).unwrap();
        let pb = plan_launch(&make("b", 9000), &snap).unwrap();
        match (pa.video, pb.video) {
            (
                VideoPlan::DedicatedVideo { share_key: ka, .. },
                VideoPlan::DedicatedVideo { share_key: kb, .. },
            ) => assert_ne!(ka, kb, "different custom bitrates must not share an encoder"),
            _ => panic!("expected DedicatedVideo for both"),
        }
    }

    #[test]
    fn custom_encoder_equivalent_json_whitespace_shares_encoder_key() {
        let snap = standard_1080p_h264_snap();
        let make = |id: &str, json: &str| DestinationConfig {
            id: id.into(),
            platform_id: "twitch".into(),
            ingest_url: "rtmp://live.twitch.tv/app/".into(),
            stream_key: "k".into(),
            video_mode: VideoEncodingMode::CustomEncoder,
            encoder_id: "obs_nvenc_h264_tex".into(),
            encoder_settings_json: json.into(),
            custom_bitrate_kbps: 6000,
            ..Default::default()
        };
        let pa = plan_launch(&make("a", r#"{"preset":"p5","bf":2}"#), &snap).unwrap();
        let pb = plan_launch(&make("b", r#"{ "bf": 2, "preset": "p5" }"#), &snap).unwrap();
        match (pa.video, pb.video) {
            (
                VideoPlan::DedicatedVideo { share_key: ka, .. },
                VideoPlan::DedicatedVideo { share_key: kb, .. },
            ) => assert_eq!(ka, kb),
            _ => panic!("expected DedicatedVideo for both"),
        }
    }

    #[test]
    fn preflight_summary_deduplicates_shared_encoders_and_totals_bitrate() {
        let snap = standard_1080p_h264_snap();
        let dests = vec![
            DestinationConfig {
                id: "tw".into(),
                enabled: true,
                platform_id: "twitch".into(),
                ingest_url: "rtmp://live.twitch.tv/app/".into(),
                stream_key: "k1".into(),
                video_mode: VideoEncodingMode::CustomBitrate,
                custom_bitrate_kbps: 4500,
                ..Default::default()
            },
            DestinationConfig {
                id: "rb".into(),
                enabled: true,
                platform_id: "rumble".into(),
                ingest_url: "rtmp://live.rumble.com/live/".into(),
                stream_key: "k2".into(),
                video_mode: VideoEncodingMode::CustomBitrate,
                custom_bitrate_kbps: 4500,
                ..Default::default()
            },
            DestinationConfig {
                id: "yt".into(),
                enabled: true,
                platform_id: "youtube".into(),
                ingest_url: "rtmps://a.rtmps.youtube.com:443/live2/".into(),
                stream_key: "k3".into(),
                video_mode: VideoEncodingMode::ShareMainStream,
                ..Default::default()
            },
        ];
        let summary = summarize_preflight(&dests, &snap);
        assert_eq!(summary.destination_count, 3);
        assert_eq!(summary.dedicated_video_encoders, 1);
        assert_eq!(summary.borrowed_destinations, 1);
        assert!(summary.estimated_upload_kbps >= 4500 + 4500 + 6000);
    }
}
