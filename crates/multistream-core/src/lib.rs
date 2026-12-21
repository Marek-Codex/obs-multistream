pub mod config;
pub mod planner;
pub mod platforms;
pub mod svg;
pub mod url;

pub use config::{
    generate_uuid_v4, ConfigStore, DestinationConfig, MultistreamConfig, VideoEncodingMode,
    AUDIO_TRACK_FOLLOW_VOD, CONFIG_SCHEMA_VERSION,
};
pub use planner::{
    format_stop_reason, plan_launch, platform_allows_video_codec, suggested_video_bitrate_kbps,
    summarize_preflight, AudioEncoderInfo, AudioPlan, EncoderInfo, LaunchPlan, ObsRuntimeSnapshot,
    PreflightSummary, VideoPlan, VodTrackStatus,
};
pub use platforms::{find_platform, PlatformDef, PLATFORMS};
pub use svg::{compile_svg_path, ui_icon, PathOp, SvgError};
pub use url::{
    infer_protocol, parse_srt_options, strip_srt_passphrase, update_srt_url,
    url_carries_embedded_key, validate_ingest_url, Protocol, SrtOptions,
};
