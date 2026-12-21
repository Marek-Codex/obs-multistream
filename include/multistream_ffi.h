#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void multistream_free_string(char *ptr);

/* Platform catalog & pure-Rust SVG path compiler (zero Qt6Svg.dll). */
char *multistream_get_platforms_json(void);
char *multistream_get_svg_ops_json(const char *svg_path_utf8, const char *view_box_utf8);
char *multistream_get_ui_icon_ops_json(const char *name_utf8);

/* Config persistence (atomic .tmp + .bak recovery + corruption write lock). */
char *multistream_config_load(const char *path_utf8);
char *multistream_config_get_json(void);
char *multistream_config_save(void);
char *multistream_config_upsert_json(const char *dest_json_utf8);
char *multistream_config_remove(const char *id_utf8);
char *multistream_config_move(const char *id_utf8, int delta);
char *multistream_config_duplicate(const char *id_utf8);
char *multistream_config_export_json(void);
char *multistream_config_export_sanitized_json(void);
char *multistream_config_import_json(const char *raw_json_utf8);

/* Protocol inference, validation & non-destructive SRT query helpers. */
char *multistream_infer_protocol(const char *url_utf8);
char *multistream_validate_url(const char *url_utf8, const char *protocol_utf8);
char *multistream_parse_srt_url_json(const char *url_utf8);
char *multistream_update_srt_url_json(const char *url_utf8, const char *opts_json_utf8);

/* Encoder-sharing, VOD-track & compatibility planner. */
char *multistream_plan_launch_json(const char *dest_json_utf8, const char *snapshot_json_utf8);
int multistream_platform_allows_codec(const char *platform_id_utf8,
                                      const char *protocol_utf8,
                                      const char *codec_utf8);
int multistream_url_has_embedded_key(const char *url_utf8);
char *multistream_format_stop_reason(int obs_code, const char *last_error_utf8);

#ifdef __cplusplus
}
#endif
