use multistream_core::{
    compile_svg_path, format_stop_reason, infer_protocol, parse_srt_options, plan_launch,
    platform_allows_video_codec, ui_icon, update_srt_url, url_carries_embedded_key,
    validate_ingest_url, ConfigStore, DestinationConfig, ObsRuntimeSnapshot, Protocol, SrtOptions,
    PLATFORMS,
};
use std::ffi::{c_char, c_int, CStr, CString};
use std::path::Path;
use std::sync::{Mutex, OnceLock};

static STORE: OnceLock<Mutex<ConfigStore>> = OnceLock::new();

fn store() -> &'static Mutex<ConfigStore> {
    STORE.get_or_init(|| Mutex::new(ConfigStore::new()))
}

fn into_c_string(s: String) -> *mut c_char {
    CString::new(s)
        .unwrap_or_else(|_| CString::new("{}").expect("valid json"))
        .into_raw()
}

fn read_c_str<'a>(ptr: *const c_char) -> &'a str {
    if ptr.is_null() {
        return "";
    }
    unsafe { CStr::from_ptr(ptr) }.to_str().unwrap_or("")
}

fn err_json(msg: impl Into<String>) -> *mut c_char {
    into_c_string(serde_json::json!({ "ok": false, "error": msg.into() }).to_string())
}

/// # Safety
/// `ptr` must be null or a pointer previously returned by this library and not yet freed.
#[no_mangle]
pub unsafe extern "C" fn multistream_free_string(ptr: *mut c_char) {
    if !ptr.is_null() {
        let _ = CString::from_raw(ptr);
    }
}

#[no_mangle]
pub extern "C" fn multistream_get_platforms_json() -> *mut c_char {
    let json = serde_json::to_string(PLATFORMS).unwrap_or_else(|_| "[]".to_string());
    into_c_string(json)
}

#[no_mangle]
pub extern "C" fn multistream_get_svg_ops_json(
    svg_path_utf8: *const c_char,
    view_box_utf8: *const c_char,
) -> *mut c_char {
    let d = read_c_str(svg_path_utf8);
    let vb = read_c_str(view_box_utf8);
    match compile_svg_path(d, vb) {
        Ok(ops) => {
            let json = serde_json::to_string(&ops).unwrap_or_else(|_| "[]".to_string());
            into_c_string(json)
        }
        Err(_) => into_c_string("[]".to_string()),
    }
}

#[no_mangle]
pub extern "C" fn multistream_get_ui_icon_ops_json(name_utf8: *const c_char) -> *mut c_char {
    let name = read_c_str(name_utf8);
    let Some((d, vb)) = ui_icon(name) else {
        return into_c_string("[]".to_string());
    };
    match compile_svg_path(d, vb) {
        Ok(ops) => into_c_string(serde_json::to_string(&ops).unwrap_or_else(|_| "[]".into())),
        Err(_) => into_c_string("[]".to_string()),
    }
}

#[no_mangle]
pub extern "C" fn multistream_config_load(path_utf8: *const c_char) -> *mut c_char {
    let path = read_c_str(path_utf8);
    if path.is_empty() {
        return err_json("Empty config path.");
    }
    let Ok(mut g) = store().lock() else {
        return err_json("Config lock poisoned.");
    };
    match g.load_from(Path::new(path)) {
        Ok(()) => into_c_string(
            serde_json::json!({
                "ok": true,
                "writable": g.is_writable(),
                "recovered": g.recovered_from_backup(),
                "message": g.last_error(),
            })
            .to_string(),
        ),
        Err(e) => into_c_string(
            serde_json::json!({
                "ok": false,
                "writable": g.is_writable(),
                "recovered": false,
                "error": e,
            })
            .to_string(),
        ),
    }
}

#[no_mangle]
pub extern "C" fn multistream_config_get_json() -> *mut c_char {
    let json = store()
        .lock()
        .ok()
        .map(|g| {
            serde_json::json!({
                "schema_version": g.config().schema_version,
                "writable": g.is_writable(),
                "error": g.last_error(),
                "destinations": g.config().destinations,
            })
            .to_string()
        })
        .unwrap_or_else(|| "{}".to_string());
    into_c_string(json)
}

#[no_mangle]
pub extern "C" fn multistream_config_save() -> *mut c_char {
    let Ok(mut g) = store().lock() else {
        return err_json("Config lock poisoned.");
    };
    match g.save() {
        Ok(()) => into_c_string(r#"{"ok":true}"#.to_string()),
        Err(e) => err_json(e),
    }
}

#[no_mangle]
pub extern "C" fn multistream_config_upsert_json(dest_json_utf8: *const c_char) -> *mut c_char {
    let raw = read_c_str(dest_json_utf8);
    let dest: DestinationConfig = match serde_json::from_str(raw) {
        Ok(d) => d,
        Err(e) => return err_json(format!("Invalid destination JSON: {e}")),
    };
    let Ok(mut g) = store().lock() else {
        return err_json("Config lock poisoned.");
    };
    match g.upsert(dest) {
        Ok(id) => into_c_string(serde_json::json!({ "ok": true, "id": id }).to_string()),
        Err(e) => err_json(e),
    }
}

#[no_mangle]
pub extern "C" fn multistream_config_remove(id_utf8: *const c_char) -> *mut c_char {
    let id = read_c_str(id_utf8);
    let Ok(mut g) = store().lock() else {
        return err_json("Config lock poisoned.");
    };
    match g.remove(id) {
        Ok(removed) => {
            into_c_string(serde_json::json!({ "ok": true, "removed": removed }).to_string())
        }
        Err(e) => err_json(e),
    }
}

#[no_mangle]
pub extern "C" fn multistream_config_move(id_utf8: *const c_char, delta: c_int) -> *mut c_char {
    let id = read_c_str(id_utf8);
    let Ok(mut g) = store().lock() else {
        return err_json("Config lock poisoned.");
    };
    match g.move_item(id, delta) {
        Ok(moved) => into_c_string(serde_json::json!({ "ok": true, "moved": moved }).to_string()),
        Err(e) => err_json(e),
    }
}

#[no_mangle]
pub extern "C" fn multistream_config_duplicate(id_utf8: *const c_char) -> *mut c_char {
    let id = read_c_str(id_utf8);
    let Ok(mut g) = store().lock() else {
        return err_json("Config lock poisoned.");
    };
    match g.duplicate(id) {
        Ok(Some(new_id)) => {
            into_c_string(serde_json::json!({ "ok": true, "id": new_id }).to_string())
        }
        Ok(None) => err_json("Destination not found."),
        Err(e) => err_json(e),
    }
}

#[no_mangle]
pub extern "C" fn multistream_config_export_json() -> *mut c_char {
    let json = store()
        .lock()
        .ok()
        .map(|g| g.export_json())
        .unwrap_or_else(|| "{}".to_string());
    into_c_string(json)
}

#[no_mangle]
pub extern "C" fn multistream_config_export_sanitized_json() -> *mut c_char {
    let json = store()
        .lock()
        .ok()
        .map(|g| g.export_json_sanitized())
        .unwrap_or_else(|| "{}".to_string());
    into_c_string(json)
}

#[no_mangle]
pub extern "C" fn multistream_config_import_json(raw_json_utf8: *const c_char) -> *mut c_char {
    let raw = read_c_str(raw_json_utf8);
    let Ok(mut g) = store().lock() else {
        return err_json("Config lock poisoned.");
    };
    match g.import_json(raw) {
        Ok(count) => into_c_string(serde_json::json!({ "ok": true, "count": count }).to_string()),
        Err(e) => err_json(e),
    }
}

#[no_mangle]
pub extern "C" fn multistream_infer_protocol(url_utf8: *const c_char) -> *mut c_char {
    let url = read_c_str(url_utf8);
    let s = infer_protocol(url).map(|p| p.as_str()).unwrap_or("");
    into_c_string(s.to_string())
}

#[no_mangle]
pub extern "C" fn multistream_validate_url(
    url_utf8: *const c_char,
    protocol_utf8: *const c_char,
) -> *mut c_char {
    let url = read_c_str(url_utf8);
    let proto = Protocol::parse_loose(read_c_str(protocol_utf8));
    match validate_ingest_url(url, proto) {
        Ok(()) => into_c_string(r#"{"ok":true}"#.to_string()),
        Err(e) => err_json(e),
    }
}

#[no_mangle]
pub extern "C" fn multistream_parse_srt_url_json(url_utf8: *const c_char) -> *mut c_char {
    let opts = parse_srt_options(read_c_str(url_utf8));
    into_c_string(serde_json::to_string(&opts).unwrap_or_else(|_| "{}".to_string()))
}

#[no_mangle]
pub extern "C" fn multistream_update_srt_url_json(
    url_utf8: *const c_char,
    opts_json_utf8: *const c_char,
) -> *mut c_char {
    let url = read_c_str(url_utf8);
    let opts: SrtOptions = match serde_json::from_str(read_c_str(opts_json_utf8)) {
        Ok(o) => o,
        Err(e) => return err_json(format!("Invalid SRT options: {e}")),
    };
    match update_srt_url(url, &opts) {
        Ok(next) => into_c_string(serde_json::json!({ "ok": true, "url": next }).to_string()),
        Err(e) => err_json(e),
    }
}

#[no_mangle]
pub extern "C" fn multistream_plan_launch_json(
    dest_json_utf8: *const c_char,
    snapshot_json_utf8: *const c_char,
) -> *mut c_char {
    let dest: DestinationConfig =
        match serde_json::from_str::<DestinationConfig>(read_c_str(dest_json_utf8)) {
            Ok(d) => d.sanitized(),
            Err(e) => return err_json(format!("Invalid destination: {e}")),
        };
    let snap: ObsRuntimeSnapshot = match serde_json::from_str(read_c_str(snapshot_json_utf8)) {
        Ok(s) => s,
        Err(e) => return err_json(format!("Invalid runtime snapshot: {e}")),
    };
    match plan_launch(&dest, &snap) {
        Ok(plan) => into_c_string(serde_json::json!({ "ok": true, "plan": plan }).to_string()),
        Err(e) => err_json(e),
    }
}

#[no_mangle]
pub extern "C" fn multistream_platform_allows_codec(
    platform_id_utf8: *const c_char,
    protocol_utf8: *const c_char,
    codec_utf8: *const c_char,
) -> c_int {
    let pid = read_c_str(platform_id_utf8);
    let proto = Protocol::parse_loose(read_c_str(protocol_utf8));
    let codec = read_c_str(codec_utf8);
    i32::from(platform_allows_video_codec(pid, proto, codec))
}

#[no_mangle]
pub extern "C" fn multistream_url_has_embedded_key(url_utf8: *const c_char) -> c_int {
    i32::from(url_carries_embedded_key(read_c_str(url_utf8)))
}

#[no_mangle]
pub extern "C" fn multistream_format_stop_reason(
    obs_code: c_int,
    last_error_utf8: *const c_char,
) -> *mut c_char {
    into_c_string(format_stop_reason(obs_code, read_c_str(last_error_utf8)))
}
