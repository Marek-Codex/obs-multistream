use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Serialize, Deserialize, Default)]
#[serde(rename_all = "UPPERCASE")]
pub enum Protocol {
    #[default]
    Rtmp,
    Whip,
    Srt,
    Rist,
}

impl Protocol {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Rtmp => "RTMP",
            Self::Whip => "WHIP",
            Self::Srt => "SRT",
            Self::Rist => "RIST",
        }
    }

    pub fn obs_output_id(self) -> &'static str {
        match self {
            Self::Rtmp => "rtmp_output",
            Self::Whip => "whip_output",
            Self::Srt | Self::Rist => "ffmpeg_mpegts_muxer",
        }
    }

    pub fn obs_service_id(self) -> &'static str {
        match self {
            Self::Whip => "whip_custom",
            Self::Rtmp | Self::Srt | Self::Rist => "rtmp_custom",
        }
    }

    pub fn is_mpegts(self) -> bool {
        matches!(self, Self::Srt | Self::Rist)
    }

    pub fn parse_loose(s: &str) -> Self {
        match s.trim().to_ascii_uppercase().as_str() {
            "WHIP" | "WEBRTC" => Self::Whip,
            "SRT" => Self::Srt,
            "RIST" => Self::Rist,
            _ => Self::Rtmp,
        }
    }
}

/// Extracts lowercase URL scheme before `://`.
pub fn url_scheme(url: &str) -> Option<String> {
    let trimmed = url.trim();
    let idx = trimmed.find("://")?;
    let scheme = trimmed[..idx].trim().to_ascii_lowercase();
    if scheme.is_empty() {
        None
    } else {
        Some(scheme)
    }
}

/// Infers `Protocol` from an ingest URL scheme (`rtmp`/`rtmps`, `http`/`https`, `srt`, `rist`).
pub fn infer_protocol(url: &str) -> Option<Protocol> {
    match url_scheme(url)?.as_str() {
        "rtmp" | "rtmps" => Some(Protocol::Rtmp),
        "http" | "https" => Some(Protocol::Whip),
        "srt" => Some(Protocol::Srt),
        "rist" => Some(Protocol::Rist),
        _ => None,
    }
}

/// Validates that `url` matches `protocol` and contains a non-empty host.
pub fn validate_ingest_url(url: &str, protocol: Protocol) -> Result<(), String> {
    let trimmed = url.trim();
    if trimmed.is_empty() {
        return Err("Enter an ingest URL.".to_string());
    }
    let Some(scheme_pos) = trimmed.find("://") else {
        return Err("URL must include a scheme (e.g. rtmps://, https://, srt://, rist://).".into());
    };
    let scheme = trimmed[..scheme_pos].to_ascii_lowercase();
    let ok = match protocol {
        Protocol::Rtmp => scheme == "rtmp" || scheme == "rtmps",
        Protocol::Whip => scheme == "http" || scheme == "https",
        Protocol::Srt => scheme == "srt",
        Protocol::Rist => scheme == "rist",
    };
    if !ok {
        let hint = match protocol {
            Protocol::Rtmp => "Use an rtmp:// or rtmps:// URL for RTMP.",
            Protocol::Whip => "Use an http:// or https:// endpoint URL for WHIP.",
            Protocol::Srt => "Use an srt://host:port URL for SRT.",
            Protocol::Rist => "Use a rist://host:port URL for RIST.",
        };
        return Err(hint.to_string());
    }
    let after_scheme = &trimmed[scheme_pos + 3..];
    let authority_end = after_scheme
        .find(['/', '?', '#'])
        .unwrap_or(after_scheme.len());
    let authority = after_scheme[..authority_end].trim();
    if authority.is_empty() {
        return Err("Ingest URL is missing a server hostname.".to_string());
    }
    Ok(())
}

/// Detects `rtmp://host/app/KEY` URLs that already contain the stream key in the path.
pub fn url_carries_embedded_key(url: &str) -> bool {
    let trimmed = url.trim();
    let Some(scheme_pos) = trimmed.find("://") else {
        return false;
    };
    let rest = &trimmed[scheme_pos + 3..];
    let Some(path_start) = rest.find('/') else {
        return false;
    };
    let path_only = rest[path_start + 1..]
        .split(['?', '#'])
        .next()
        .unwrap_or("");
    let segments = path_only.split('/').filter(|s| !s.is_empty()).count();
    segments >= 2
}

/// Parsed SRT connection query parameters (`latency` exposed in milliseconds).
#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct SrtOptions {
    pub stream_id: String,
    pub passphrase: String,
    /// `0` means "use URL/default".
    pub latency_ms: u32,
    /// `""`, `"caller"`, `"listener"`, or `"rendezvous"`.
    pub mode: String,
}

fn percent_decode(input: &str) -> String {
    let bytes = input.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        match bytes[i] {
            b'+' => {
                out.push(b' ');
                i += 1;
            }
            b'%' if i + 2 < bytes.len() => {
                if let (Some(h), Some(l)) = (hex_val(bytes[i + 1]), hex_val(bytes[i + 2])) {
                    out.push((h << 4) | l);
                    i += 3;
                } else {
                    out.push(b'%');
                    i += 1;
                }
            }
            b => {
                out.push(b);
                i += 1;
            }
        }
    }
    String::from_utf8_lossy(&out).into_owned()
}

fn percent_encode(input: &str) -> String {
    let mut out = String::with_capacity(input.len());
    for &b in input.as_bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~' | b':') {
            out.push(b as char);
        } else {
            out.push_str(&format!("%{b:02X}"));
        }
    }
    out
}

fn hex_val(b: u8) -> Option<u8> {
    match b {
        b'0'..=b'9' => Some(b - b'0'),
        b'a'..=b'f' => Some(b - b'a' + 10),
        b'A'..=b'F' => Some(b - b'A' + 10),
        _ => None,
    }
}

fn split_base_and_query(url: &str) -> (&str, Vec<(String, String)>) {
    let trimmed = url.trim();
    let Some(qpos) = trimmed.find('?') else {
        return (trimmed, Vec::new());
    };
    let base = &trimmed[..qpos];
    let query_str = trimmed[qpos + 1..].split('#').next().unwrap_or("");
    let mut pairs = Vec::new();
    for item in query_str.split('&') {
        if item.is_empty() {
            continue;
        }
        let (k, v) = match item.find('=') {
            Some(eq) => (&item[..eq], &item[eq + 1..]),
            None => (item, ""),
        };
        pairs.push((percent_decode(k), percent_decode(v)));
    }
    (base, pairs)
}

/// Parses `streamid`, `passphrase`, `latency` (us -> ms), and `mode` from an `srt://` URL.
pub fn parse_srt_options(url: &str) -> SrtOptions {
    let (_, pairs) = split_base_and_query(url);
    let mut opts = SrtOptions::default();
    for (k, v) in pairs {
        match k.to_ascii_lowercase().as_str() {
            "streamid" => opts.stream_id = v,
            "passphrase" => opts.passphrase = v,
            "latency" => {
                if let Ok(us) = v.parse::<u64>() {
                    opts.latency_ms = (us / 1000) as u32;
                }
            }
            "mode" => opts.mode = v.to_ascii_lowercase(),
            _ => {}
        }
    }
    opts
}

/// Non-destructively updates SRT query parameters while preserving unknown query items.
/// Validates passphrase length (`>= 10` UTF-8 bytes when non-empty) per SRT spec.
pub fn update_srt_url(url: &str, opts: &SrtOptions) -> Result<String, String> {
    if !opts.passphrase.is_empty() && opts.passphrase.len() < 10 {
        return Err("SRT passphrase must be at least 10 bytes long.".to_string());
    }
    let trimmed = url.trim();
    if infer_protocol(trimmed) != Some(Protocol::Srt) {
        return Ok(trimmed.to_string());
    }
    let (base, mut pairs) = split_base_and_query(trimmed);
    pairs.retain(|(k, _)| {
        !matches!(
            k.to_ascii_lowercase().as_str(),
            "streamid" | "passphrase" | "latency" | "mode"
        )
    });

    if !opts.stream_id.trim().is_empty() {
        pairs.push(("streamid".to_string(), opts.stream_id.trim().to_string()));
    }
    if !opts.passphrase.is_empty() {
        pairs.push(("passphrase".to_string(), opts.passphrase.clone()));
    }
    if opts.latency_ms > 0 {
        pairs.push((
            "latency".to_string(),
            (opts.latency_ms as u64 * 1000).to_string(),
        ));
    }
    let mode = opts.mode.trim().to_ascii_lowercase();
    if matches!(mode.as_str(), "caller" | "listener" | "rendezvous") {
        pairs.push(("mode".to_string(), mode));
    }

    if pairs.is_empty() {
        return Ok(base.to_string());
    }
    let q = pairs
        .into_iter()
        .map(|(k, v)| format!("{}={}", percent_encode(&k), percent_encode(&v)))
        .collect::<Vec<_>>()
        .join("&");
    Ok(format!("{base}?{q}"))
}

/// Strips any `passphrase` query parameter from an SRT URL while preserving all others.
pub fn strip_srt_passphrase(url: &str) -> String {
    if infer_protocol(url) != Some(Protocol::Srt) {
        return url.to_string();
    }
    let (base, mut pairs) = split_base_and_query(url);
    pairs.retain(|(k, _)| !k.eq_ignore_ascii_case("passphrase"));
    if pairs.is_empty() {
        return base.to_string();
    }
    let q = pairs
        .into_iter()
        .map(|(k, v)| format!("{}={}", percent_encode(&k), percent_encode(&v)))
        .collect::<Vec<_>>()
        .join("&");
    format!("{base}?{q}")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn infers_and_validates_all_protocols() {
        assert_eq!(
            infer_protocol("rtmp://live.twitch.tv/app/"),
            Some(Protocol::Rtmp)
        );
        assert_eq!(
            infer_protocol("rtmps://a.rtmps.youtube.com:443/live2/"),
            Some(Protocol::Rtmp)
        );
        assert_eq!(
            infer_protocol("https://publish.velora.tv/live/abc?direction=whip"),
            Some(Protocol::Whip)
        );
        assert_eq!(
            infer_protocol("srt://ingest.example.com:9000"),
            Some(Protocol::Srt)
        );
        assert_eq!(
            infer_protocol("rist://ingest.example.com:5000"),
            Some(Protocol::Rist)
        );
        assert!(validate_ingest_url("srt://host:9000", Protocol::Srt).is_ok());
        assert!(validate_ingest_url("rtmp://host/app", Protocol::Srt).is_err());
        assert!(validate_ingest_url("https://", Protocol::Whip).is_err());
    }

    #[test]
    fn detects_embedded_rtmp_key() {
        assert!(!url_carries_embedded_key("rtmp://live.twitch.tv/app/"));
        assert!(url_carries_embedded_key(
            "rtmp://live.example.com/app/my_key_123"
        ));
        assert!(url_carries_embedded_key("rtmps://host/live/key?foo=bar"));
    }

    #[test]
    fn srt_options_roundtrip_and_preserve_unknown_params() {
        let initial = "srt://edge.example.com:9000?pkt_size=1316&latency=120000";
        let parsed = parse_srt_options(initial);
        assert_eq!(parsed.latency_ms, 120);

        let updated = update_srt_url(
            initial,
            &SrtOptions {
                stream_id: "publish:live".into(),
                passphrase: "supersecretpassphrase".into(),
                latency_ms: 250,
                mode: "caller".into(),
            },
        )
        .unwrap();
        assert!(updated.contains("pkt_size=1316"));
        assert!(updated.contains("latency=250000"));
        assert!(updated.contains("mode=caller"));
        assert!(updated.contains("streamid=publish:live"));

        let reparsed = parse_srt_options(&updated);
        assert_eq!(reparsed.latency_ms, 250);
        assert_eq!(reparsed.mode, "caller");
        assert_eq!(reparsed.stream_id, "publish:live");
        assert_eq!(reparsed.passphrase, "supersecretpassphrase");

        assert!(update_srt_url(
            initial,
            &SrtOptions {
                passphrase: "short".into(),
                ..Default::default()
            }
        )
        .is_err());
    }

    #[test]
    fn strip_srt_passphrase_keeps_other_params() {
        let raw = "srt://edge.example.com:9000?streamid=publish:live&passphrase=supersecret&latency=200000&mode=caller&pkt_size=1316";
        let clean = strip_srt_passphrase(raw);
        assert!(!clean.to_ascii_lowercase().contains("passphrase="));
        assert!(clean.contains("streamid=publish:live"));
        assert!(clean.contains("latency=200000"));
        assert!(clean.contains("mode=caller"));
        assert!(clean.contains("pkt_size=1316"));

        let only_pw = "srt://edge.example.com:9000?passphrase=supersecret";
        assert_eq!(strip_srt_passphrase(only_pw), "srt://edge.example.com:9000");

        let rtmp = "rtmp://live.twitch.tv/app/";
        assert_eq!(strip_srt_passphrase(rtmp), rtmp);
    }
}
