#include "OutputController.hpp"
#include "SvgIcon.hpp"
#include "VodTrack.hpp"
#include "multistream_ffi.h"

#include <callback/signal.h>
#include <obs-frontend-api.h>
#include <util/config-file.h>

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMetaObject>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {

using SvgIcon::take_str;

QString format_uptime(qint64 secs)
{
    if (secs < 0) secs = 0;
    const qint64 h = secs / 3600;
    const qint64 m = (secs % 3600) / 60;
    const qint64 s = secs % 60;
    if (h > 0) {
        return QString("%1:%2:%3").arg(h).arg(m, 2, 10, QChar('0')).arg(s, 2, 10, QChar('0'));
    }
    return QString("%1:%2").arg(m, 2, 10, QChar('0')).arg(s, 2, 10, QChar('0'));
}

QJsonObject find_destination(const std::string &id)
{
    const QJsonObject root = QJsonDocument::fromJson(take_str(multistream_config_get_json()).toUtf8()).object();
    const QString target = QString::fromStdString(id);
    for (const auto &v : root["destinations"].toArray()) {
        const QJsonObject o = v.toObject();
        if (o["id"].toString() == target) return o;
    }
    return {};
}

QJsonObject encoder_to_json(obs_encoder_t *enc, const obs_video_info &ovi, bool has_ovi)
{
    QJsonObject o;
    if (!enc) return o;
    const char *id = obs_encoder_get_id(enc);
    const char *codec = obs_encoder_get_codec(enc);
    o["id"] = QString::fromUtf8(id ? id : "");
    o["codec"] = QString::fromUtf8(codec ? codec : "");

    obs_data_t *s = obs_encoder_get_settings(enc);
    if (s) {
        o["bitrate_kbps"] = static_cast<qint64>(obs_data_get_int(s, "bitrate"));
        const char *rc = obs_data_get_string(s, "rate_control");
        o["rate_control"] = QString::fromUtf8(rc ? rc : "");
        o["keyint_sec"] = static_cast<qint64>(obs_data_get_int(s, "keyint_sec"));
        obs_data_release(s);
    }
    if (has_ovi) {
        o["width"] = static_cast<qint64>(ovi.output_width);
        o["height"] = static_cast<qint64>(ovi.output_height);
        o["fps_num"] = static_cast<qint64>(ovi.fps_num);
        o["fps_den"] = static_cast<qint64>(ovi.fps_den);
        o["is_hdr"] = (ovi.colorspace == VIDEO_CS_2100_PQ || ovi.colorspace == VIDEO_CS_2100_HLG);
    }
    return o;
}

} // namespace

OutputController::OutputController(QObject *parent)
    : QObject(parent)
{
    stats_timer_.setInterval(2000);
    connect(&stats_timer_, &QTimer::timeout, this, &OutputController::poll_stats);
}

OutputController::~OutputController()
{
    stats_timer_.stop();
    pending_starts_.clear();
    for (auto &[id, entry] : entries_) {
        if (entry.output && obs_output_active(entry.output)) {
            obs_output_force_stop(entry.output);
        }
        release_entry(entry);
    }
    entries_.clear();
    for (auto &[key, lease] : scene_views_) {
        if (lease.view) {
            obs_view_remove(lease.view);
            obs_view_destroy(lease.view);
        }
    }
    scene_views_.clear();
}

void OutputController::cancel_pending(const std::string &id)
{
    pending_starts_.erase(id);
}

void OutputController::on_main_stream_starting()
{
    bandwidth_test_ = detect_bandwidth_test();
    if (bandwidth_test_) {
        blog(LOG_INFO, "[obs-multistream] Bandwidth test detected — skipping extra outputs.");
        emit bandwidth_test_changed(true);
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(take_str(multistream_config_get_json()).toUtf8()).object();
    for (const auto &v : root["destinations"].toArray()) {
        const QJsonObject d = v.toObject();
        const std::string id = d["id"].toString().toStdString();
        if (!d["enabled"].toBool(true) || !d["auto_start"].toBool(true) || has_output(id)) {
            continue;
        }
        const int delay_sec = std::clamp(d["start_delay_sec"].toInt(0), 0, 60);
        if (delay_sec > 0) {
            const uint64_t token = ++generation_;
            const QString msg = QString("Starting in %1s...").arg(delay_sec);
            pending_starts_[id] = PendingStart{token, msg};
            emit status_changed(QString::fromStdString(id), false, msg);
            QTimer::singleShot(delay_sec * 1000, this, [this, id, token] {
                auto it = pending_starts_.find(id);
                if (it == pending_starts_.end() || it->second.token != token) return;
                pending_starts_.erase(it);
                if (bandwidth_test_) return;
                start_destination(id);
            });
        } else {
            start_entry(d);
        }
    }
}

void OutputController::on_main_stream_stopped()
{
    if (bandwidth_test_) {
        bandwidth_test_ = false;
        emit bandwidth_test_changed(false);
        return;
    }
    // Cancel any queued delayed auto-starts.
    if (!pending_starts_.empty()) {
        std::vector<std::string> pending_ids;
        pending_ids.reserve(pending_starts_.size());
        for (const auto &[id, _] : pending_starts_) pending_ids.push_back(id);
        for (const auto &id : pending_ids) {
            pending_starts_.erase(id);
            emit status_changed(QString::fromStdString(id), false, "");
        }
    }
    std::vector<std::string> to_stop;
    for (const auto &[id, entry] : entries_) {
        if (entry.borrowed_main_video || entry.borrowed_main_audio || entry.sync_stop) {
            to_stop.push_back(id);
        }
    }
    for (const auto &id : to_stop) {
        stop_destination(id, false);
    }
    emit_aggregate_stats();
}

void OutputController::on_recording_stopped()
{
    std::vector<std::string> to_stop;
    for (const auto &[id, entry] : entries_) {
        if (entry.borrowed_rec_video) {
            to_stop.push_back(id);
        }
    }
    for (const auto &id : to_stop) {
        stop_destination(id, false);
    }
}

void OutputController::start_destination(const std::string &id)
{
    cancel_pending(id);
    if (bandwidth_test_) {
        emit status_changed(QString::fromStdString(id), false, "Bandwidth test active");
        return;
    }
    const QJsonObject d = find_destination(id);
    if (d.isEmpty()) {
        emit status_changed(QString::fromStdString(id), false, "Destination not found");
        return;
    }
    start_entry(d);
}

void OutputController::stop_destination(const std::string &id, bool force)
{
    auto pit = pending_starts_.find(id);
    if (pit != pending_starts_.end()) {
        pending_starts_.erase(pit);
        emit status_changed(QString::fromStdString(id), false, "");
        emit stats_changed(QString::fromStdString(id), "", false);
        emit_aggregate_stats();
    }

    auto it = entries_.find(id);
    if (it == entries_.end()) return;

    const bool active = it->second.output && obs_output_active(it->second.output);
    if (force || !active) {
        if (active) obs_output_force_stop(it->second.output);
        release_entry(it->second);
        entries_.erase(it);
        emit status_changed(QString::fromStdString(id), false, "");
        emit stats_changed(QString::fromStdString(id), "", false);
        emit_aggregate_stats();
        if (entries_.empty()) stats_timer_.stop();
        return;
    }
    it->second.expected_stop = true;
    it->second.last_status = "Stopping...";
    emit status_changed(QString::fromStdString(id), false, it->second.last_status);
    obs_output_stop(it->second.output);
}

void OutputController::start_all()
{
    if (bandwidth_test_) {
        emit bandwidth_test_changed(true);
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(take_str(multistream_config_get_json()).toUtf8()).object();
    for (const auto &v : root["destinations"].toArray()) {
        const QJsonObject d = v.toObject();
        const std::string id = d["id"].toString().toStdString();
        if (d["enabled"].toBool(true) && !has_output(id)) {
            start_entry(d);
        }
    }
}

void OutputController::stop_all()
{
    std::vector<std::string> ids;
    ids.reserve(entries_.size() + pending_starts_.size());
    for (const auto &[id, _] : pending_starts_) ids.push_back(id);
    for (const auto &[id, _] : entries_) ids.push_back(id);
    for (const auto &id : ids) stop_destination(id, false);
}

bool OutputController::is_live(const std::string &id) const
{
    auto it = entries_.find(id);
    return it != entries_.end() && it->second.live && it->second.output && obs_output_active(it->second.output);
}

bool OutputController::has_output(const std::string &id) const
{
    return entries_.count(id) != 0 || pending_starts_.count(id) != 0;
}

int OutputController::live_count() const
{
    int n = 0;
    for (const auto &[_, e] : entries_) {
        if (e.live && e.output && obs_output_active(e.output)) ++n;
    }
    return n;
}

QString OutputController::encoder_summary(const std::string &id) const
{
    auto it = entries_.find(id);
    return it != entries_.end() ? it->second.summary : QString();
}

QString OutputController::status_message(const std::string &id) const
{
    if (auto it = entries_.find(id); it != entries_.end()) {
        return it->second.last_status;
    }
    if (auto pit = pending_starts_.find(id); pit != pending_starts_.end()) {
        return pit->second.status;
    }
    return {};
}

void OutputController::emit_aggregate_stats()
{
    int live = 0;
    double total_kbps = 0.0;
    bool any_degraded = false;
    for (const auto &[_, e] : entries_) {
        if (e.live && e.output && obs_output_active(e.output)) {
            ++live;
            total_kbps += e.last_kbps;
            if (e.degraded) any_degraded = true;
        }
    }
    emit aggregate_stats_changed(live, total_kbps, any_degraded);
}

QString OutputController::find_fallback_h264_encoder() const
{
    static const char *const kPriority[] = {
        "obs_nvenc_h264_tex",
        "jim_nvenc",
        "obs_qsv11_v2",
        "obs_qsv11",
        "h264_texture_amf",
        "obs_x264",
        nullptr,
    };
    for (int p = 0; kPriority[p]; ++p) {
        const char *eid = nullptr;
        for (size_t i = 0; obs_enum_encoder_types(i, &eid); ++i) {
            if (!eid || std::strcmp(eid, kPriority[p]) != 0) continue;
            if (obs_get_encoder_type(eid) != OBS_ENCODER_VIDEO) continue;
            if ((obs_get_encoder_caps(eid) & OBS_ENCODER_CAP_DEPRECATED) != 0) continue;
            return QString::fromUtf8(eid);
        }
    }
    return "obs_x264";
}

bool OutputController::detect_bandwidth_test() const
{
    obs_output_t *main = obs_frontend_get_streaming_output();
    if (!main) return false;
    bool testing = false;
    if (obs_service_t *svc = obs_output_get_service(main)) {
        if (obs_data_t *s = obs_service_get_settings(svc)) {
            testing = obs_data_get_bool(s, "bwtest");
            obs_data_release(s);
        }
        const char *key = obs_service_get_connect_info(svc, OBS_SERVICE_CONNECT_INFO_STREAM_ID);
        if (key && std::strstr(key, "bandwidthtest")) testing = true;
    }
    obs_output_release(main);
    return testing;
}

QJsonObject OutputController::build_runtime_snapshot(const QString &output_id) const
{
    QJsonObject snap;
    obs_video_info ovi = {};
    const bool has_ovi = obs_get_video_info(&ovi);

    obs_output_t *main = obs_frontend_get_streaming_output();
    snap["main_stream_active"] = (main && obs_output_active(main));
    QJsonArray main_audio;
    if (main) {
        if (obs_encoder_t *mv = obs_output_get_video_encoder(main)) {
            snap["main_video"] = encoder_to_json(mv, ovi, has_ovi);
        }
        for (size_t slot = 0; slot < MAX_AUDIO_MIXES; ++slot) {
            obs_encoder_t *ae = obs_output_get_audio_encoder(main, slot);
            if (!ae) continue;
            QJsonObject ao;
            ao["slot"] = static_cast<qint64>(slot);
            ao["mixer_index"] = static_cast<qint64>(obs_encoder_get_mixer_index(ae));
            ao["id"] = QString::fromUtf8(obs_encoder_get_id(ae) ? obs_encoder_get_id(ae) : "");
            ao["codec"] = QString::fromUtf8(obs_encoder_get_codec(ae) ? obs_encoder_get_codec(ae) : "");
            if (obs_data_t *as = obs_encoder_get_settings(ae)) {
                ao["bitrate_kbps"] = static_cast<qint64>(obs_data_get_int(as, "bitrate"));
                obs_data_release(as);
            } else {
                ao["bitrate_kbps"] = 0;
            }
            main_audio.append(ao);
        }
        obs_output_release(main);
    }
    snap["main_audio"] = main_audio;

    obs_output_t *rec = obs_frontend_get_recording_output();
    snap["recording_active"] = (rec && obs_output_active(rec));
    if (rec) {
        if (obs_encoder_t *rv = obs_output_get_video_encoder(rec)) {
            snap["recording_video"] = encoder_to_json(rv, ovi, has_ovi);
        }
        obs_output_release(rec);
    }

    obs_audio_info oai = {};
    if (obs_get_audio_info(&oai)) {
        snap["audio_sample_rate"] = static_cast<qint64>(oai.samples_per_sec);
        snap["audio_channels"] = static_cast<qint64>(get_audio_channels(oai.speakers));
    } else {
        snap["audio_sample_rate"] = 48000;
        snap["audio_channels"] = 2;
    }

    const VodTrackQuery vod = query_obs_vod_track();
    snap["vod_track"] = QJsonObject{
        {"available", vod.available},
        {"track", vod.track},
        {"reason", QString::fromStdString(vod.reason)},
    };

    QJsonArray codecs;
    const char *list = obs_get_output_supported_video_codecs(output_id.toUtf8().constData());
    if (list && *list) {
        for (const QString &c : QString::fromUtf8(list).split(';', Qt::SkipEmptyParts)) {
            codecs.append(c);
        }
    }
    snap["output_supported_video_codecs"] = codecs;
    snap["fallback_h264_encoder_id"] = find_fallback_h264_encoder();
    return snap;
}

video_t *OutputController::acquire_scene_view(const std::string &scene_name, std::string &out_key, QString &out_err)
{
    auto it = scene_views_.find(scene_name);
    if (it != scene_views_.end() && it->second.video) {
        it->second.refs += 1;
        out_key = scene_name;
        return it->second.video;
    }
    obs_source_t *scene = obs_get_source_by_name(scene_name.c_str());
    if (!scene) {
        out_err = QString("Scene '%1' not found.").arg(QString::fromStdString(scene_name));
        return nullptr;
    }
    obs_video_info ovi = {};
    if (!obs_get_video_info(&ovi)) {
        obs_source_release(scene);
        out_err = "Could not query OBS video settings.";
        return nullptr;
    }
    obs_view_t *view = obs_view_create();
    obs_view_set_source(view, 0, scene);
    obs_source_release(scene);
    video_t *vid = obs_view_add2(view, &ovi);
    if (!vid) {
        obs_view_destroy(view);
        out_err = QString("Could not create private mix for scene '%1'.").arg(QString::fromStdString(scene_name));
        return nullptr;
    }
    scene_views_[scene_name] = SceneViewLease{view, vid, 1};
    out_key = scene_name;
    return vid;
}

void OutputController::release_scene_view(const std::string &key)
{
    if (key.empty()) return;
    auto it = scene_views_.find(key);
    if (it == scene_views_.end()) return;
    it->second.refs -= 1;
    if (it->second.refs <= 0) {
        if (it->second.view) {
            obs_view_remove(it->second.view);
            obs_view_destroy(it->second.view);
        }
        scene_views_.erase(it);
    }
}

void OutputController::start_entry(const QJsonObject &dest)
{
    const std::string id = dest["id"].toString().toStdString();
    const QString proto = dest["protocol"].toString("RTMP").toUpper();
    const QString output_id_hint = (proto == "WHIP")
        ? "whip_output"
        : ((proto == "SRT" || proto == "RIST") ? "ffmpeg_mpegts_muxer" : "rtmp_output");

    // Force immediate teardown (and cancel any delayed start) under the same id.
    stop_destination(id, true);

    const QJsonObject snap = build_runtime_snapshot(output_id_hint);
    const QString dest_str = QString::fromUtf8(QJsonDocument(dest).toJson(QJsonDocument::Compact));
    const QString snap_str = QString::fromUtf8(QJsonDocument(snap).toJson(QJsonDocument::Compact));
    const QJsonObject plan_resp = QJsonDocument::fromJson(
        take_str(multistream_plan_launch_json(dest_str.toUtf8().constData(), snap_str.toUtf8().constData())).toUtf8())
        .object();

    if (!plan_resp["ok"].toBool()) {
        emit status_changed(QString::fromStdString(id), false, plan_resp["error"].toString("Launch rejected"));
        return;
    }

    const QJsonObject plan = plan_resp["plan"].toObject();
    const QString output_id = plan["output_id"].toString();
    const QString service_id = plan["service_id"].toString();
    const QJsonObject vplan = plan["video"].toObject();
    const QJsonObject aplan = plan["audio"].toObject();
    const bool is_whip = (proto == "WHIP");
    const bool is_mpegts = (proto == "SRT" || proto == "RIST");

    OutputEntry entry;
    entry.summary = plan["summary"].toString();
    entry.sync_stop = dest["sync_stop"].toBool(true);
    entry.last_status = "Starting...";

    // Service
    obs_data_t *svc_settings = obs_data_create();
    obs_data_set_string(svc_settings, "server", dest["ingest_url"].toString().toUtf8().constData());
    obs_data_set_string(svc_settings, is_whip ? "bearer_token" : "key",
                        dest["stream_key"].toString().toUtf8().constData());
    if (!is_whip && !is_mpegts) {
        const QString user = dest["auth_username"].toString();
        const QString pass = dest["auth_password"].toString();
        obs_data_set_bool(svc_settings, "use_auth", !user.isEmpty());
        obs_data_set_string(svc_settings, "username", user.toUtf8().constData());
        obs_data_set_string(svc_settings, "password", pass.toUtf8().constData());
    }
    const std::string svc_name = "obs_ms_svc_" + id;
    entry.service = obs_service_create(service_id.toUtf8().constData(), svc_name.c_str(), svc_settings, nullptr);
    obs_data_release(svc_settings);
    if (!entry.service) {
        emit status_changed(QString::fromStdString(id), false, "Failed to create streaming service.");
        return;
    }

    // Optional private scene mix (shared via refcounted lease pool)
    video_t *custom_video = nullptr;
    const std::string scene_name = dest["scene_name"].toString().toStdString();
    if (!scene_name.empty()) {
        QString scene_err;
        custom_video = acquire_scene_view(scene_name, entry.scene_view_key, scene_err);
        if (!custom_video) {
            release_entry(entry);
            emit status_changed(QString::fromStdString(id), false, scene_err);
            return;
        }
    }

    // Video encoder (borrow main/recording, reuse sibling dedicated, or create dedicated)
    const QString vkind = vplan["kind"].toString();
    if (vkind == "borrow_main_video") {
        obs_output_t *main = obs_frontend_get_streaming_output();
        obs_encoder_t *enc = main ? obs_output_get_video_encoder(main) : nullptr;
        if (enc) {
            entry.video_enc = obs_encoder_get_ref(enc);
            entry.borrowed_main_video = true;
        }
        if (main) obs_output_release(main);
    } else if (vkind == "borrow_recording_video") {
        obs_output_t *rec = obs_frontend_get_recording_output();
        obs_encoder_t *enc = rec ? obs_output_get_video_encoder(rec) : nullptr;
        if (enc) {
            entry.video_enc = obs_encoder_get_ref(enc);
            entry.borrowed_rec_video = true;
        }
        if (rec) obs_output_release(rec);
    } else if (vkind == "dedicated_video") {
        entry.video_share_key = vplan["share_key"].toString().toStdString();
        for (const auto &[_, other] : entries_) {
            if (!other.borrowed_main_video && !other.borrowed_rec_video &&
                other.video_enc && other.video_share_key == entry.video_share_key) {
                entry.video_enc = obs_encoder_get_ref(other.video_enc);
                entry.summary += " (shared)";
                break;
            }
        }
        if (!entry.video_enc) {
            const std::string enc_id = vplan["encoder_id"].toString().toStdString();
            obs_data_t *es = nullptr;
            const bool inherit = vplan["inherit_from_main"].toBool(false);
            const QString custom_json = vplan["custom_settings_json"].toString();

            if (!custom_json.isEmpty()) {
                es = obs_data_create_from_json(custom_json.toUtf8().constData());
            } else if (inherit) {
                obs_output_t *main = obs_frontend_get_streaming_output();
                obs_encoder_t *mv = main ? obs_output_get_video_encoder(main) : nullptr;
                es = obs_data_create();
                if (mv) {
                    obs_data_t *inherited = obs_encoder_get_settings(mv);
                    if (inherited) {
                        obs_data_apply(es, inherited);
                        obs_data_release(inherited);
                    }
                }
                if (main) obs_output_release(main);
            } else {
                es = obs_encoder_defaults(enc_id.c_str());
                if (!es) es = obs_data_create();
            }

            if (!es) es = obs_data_create();
            const int br = vplan["bitrate_kbps"].toInt(0);
            if (br > 0) obs_data_set_int(es, "bitrate", br);
            if (vplan["force_cbr"].toBool(false)) obs_data_set_string(es, "rate_control", "CBR");
            const int ki = vplan["force_keyint_sec"].toInt(0);
            if (ki > 0) obs_data_set_int(es, "keyint_sec", ki);
            if (vplan["apply_service_settings"].toBool(false)) {
                obs_service_apply_encoder_settings(entry.service, es, nullptr);
            }

            const std::string vname = "obs_ms_vid_" + id;
            entry.video_enc = obs_video_encoder_create(enc_id.c_str(), vname.c_str(), es, nullptr);
            obs_data_release(es);
            if (entry.video_enc) {
                obs_encoder_set_video(entry.video_enc, custom_video ? custom_video : obs_get_video());
                const int sw = vplan["scaled_width"].toInt(0);
                const int sh = vplan["scaled_height"].toInt(0);
                if (sw > 0 && sh > 0) {
                    obs_encoder_set_scaled_size(entry.video_enc, static_cast<uint32_t>(sw), static_cast<uint32_t>(sh));
                }
                const int div = vplan["fps_divisor"].toInt(1);
                if (div > 1) {
                    obs_encoder_set_frame_rate_divisor(entry.video_enc, static_cast<uint32_t>(div));
                }
            }
        }
    }

    // Audio encoder (independent of video!)
    const QString akind = aplan["kind"].toString();
    if (akind == "borrow_main_audio") {
        const size_t slot = static_cast<size_t>(aplan["slot"].toInt(0));
        obs_output_t *main = obs_frontend_get_streaming_output();
        obs_encoder_t *ae = main ? obs_output_get_audio_encoder(main, slot) : nullptr;
        if (ae) {
            entry.audio_enc = obs_encoder_get_ref(ae);
            entry.borrowed_main_audio = true;
        }
        if (main) obs_output_release(main);
    } else if (akind == "dedicated_audio") {
        entry.audio_share_key = aplan["share_key"].toString().toStdString();
        for (const auto &[_, other] : entries_) {
            if (!other.borrowed_main_audio && other.audio_enc &&
                other.audio_share_key == entry.audio_share_key) {
                entry.audio_enc = obs_encoder_get_ref(other.audio_enc);
                break;
            }
        }
        if (!entry.audio_enc) {
            const std::string enc_id = aplan["encoder_id"].toString().toStdString();
            const int mix_idx = std::clamp(aplan["resolved_track"].toInt(1) - 1, 0, 5);
            const bool is_opus = aplan["is_opus"].toBool(false);
            obs_data_t *as = obs_data_create();
            if (!is_opus) {
                obs_output_t *main = obs_frontend_get_streaming_output();
                obs_encoder_t *ae = main ? obs_output_get_audio_encoder(main, 0) : nullptr;
                if (ae && obs_encoder_get_codec(ae) && std::strcmp(obs_encoder_get_codec(ae), "aac") == 0) {
                    if (obs_data_t *inherited = obs_encoder_get_settings(ae)) {
                        obs_data_apply(as, inherited);
                        obs_data_release(inherited);
                    }
                }
                if (main) obs_output_release(main);
            }
            const int br = aplan["bitrate_kbps"].toInt(160);
            if (br > 0) obs_data_set_int(as, "bitrate", br);
            if (aplan["apply_service_settings"].toBool(false)) {
                obs_service_apply_encoder_settings(entry.service, nullptr, as);
            }
            const std::string aname = "obs_ms_aud_" + id;
            entry.audio_enc = obs_audio_encoder_create(enc_id.c_str(), aname.c_str(), as, static_cast<size_t>(mix_idx), nullptr);
            obs_data_release(as);
            if (entry.audio_enc) {
                obs_encoder_set_audio(entry.audio_enc, obs_get_audio());
            }
        }
    }

    if (!entry.video_enc || !entry.audio_enc) {
        release_entry(entry);
        emit status_changed(QString::fromStdString(id), false, "Failed to attach video/audio encoders.");
        return;
    }

    const std::string out_name = "obs_ms_out_" + id;
    entry.output = obs_output_create(output_id.toUtf8().constData(), out_name.c_str(), nullptr, nullptr);
    if (!entry.output) {
        release_entry(entry);
        emit status_changed(QString::fromStdString(id), false, "Failed to create output.");
        return;
    }

    obs_output_set_service(entry.output, entry.service);
    obs_output_set_video_encoder(entry.output, entry.video_enc);
    obs_output_set_audio_encoder(entry.output, entry.audio_enc, 0);

    // Mirror OBS's configured stream delay and auto-reconnect policy.
    if (config_t *prof = obs_frontend_get_profile_config()) {
        const bool use_delay = config_get_bool(prof, "Output", "DelayEnable");
        const int delay_sec = static_cast<int>(config_get_int(prof, "Output", "DelaySec"));
        const bool preserve = config_get_bool(prof, "Output", "DelayPreserve");
        obs_output_set_delay(entry.output, use_delay ? static_cast<uint32_t>(std::max(0, delay_sec)) : 0,
                             preserve ? OBS_OUTPUT_DELAY_PRESERVE : 0);

        const bool reconnect = config_has_user_value(prof, "Output", "Reconnect")
            ? config_get_bool(prof, "Output", "Reconnect")
            : true;
        if (reconnect) {
            const int retry_delay = config_has_user_value(prof, "Output", "RetryDelay")
                ? std::clamp(static_cast<int>(config_get_int(prof, "Output", "RetryDelay")), 1, 60)
                : 5;
            const int max_retries = config_has_user_value(prof, "Output", "MaxRetries")
                ? std::clamp(static_cast<int>(config_get_int(prof, "Output", "MaxRetries")), 0, 100)
                : 20;
            obs_output_set_reconnect_settings(entry.output, max_retries, retry_delay);
        } else {
            obs_output_set_reconnect_settings(entry.output, 0, 0);
        }
    }

    entry.generation = ++generation_;
    entry.signal_ctx = new SignalCtx{this, id, entry.generation};
    signal_handler_t *sh = obs_output_get_signal_handler(entry.output);
    signal_handler_connect(sh, "start", cb_started, entry.signal_ctx);
    signal_handler_connect(sh, "stopping", cb_stopping, entry.signal_ctx);
    signal_handler_connect(sh, "stop", cb_stopped, entry.signal_ctx);
    signal_handler_connect(sh, "reconnect", cb_reconnect, entry.signal_ctx);
    signal_handler_connect(sh, "reconnect_success", cb_reconnect_ok, entry.signal_ctx);

    if (!obs_output_start(entry.output)) {
        const char *err = obs_output_get_last_error(entry.output);
        const QString msg = err && *err ? QString::fromUtf8(err) : QString("Connection failed");
        release_entry(entry);
        emit status_changed(QString::fromStdString(id), false, msg);
        return;
    }

    entries_[id] = entry;
    if (!stats_timer_.isActive()) stats_timer_.start();
    emit status_changed(QString::fromStdString(id), false, entry.last_status);
}

void OutputController::release_entry(OutputEntry &entry)
{
    if (entry.output && entry.signal_ctx) {
        if (signal_handler_t *sh = obs_output_get_signal_handler(entry.output)) {
            signal_handler_disconnect(sh, "start", cb_started, entry.signal_ctx);
            signal_handler_disconnect(sh, "stopping", cb_stopping, entry.signal_ctx);
            signal_handler_disconnect(sh, "stop", cb_stopped, entry.signal_ctx);
            signal_handler_disconnect(sh, "reconnect", cb_reconnect, entry.signal_ctx);
            signal_handler_disconnect(sh, "reconnect_success", cb_reconnect_ok, entry.signal_ctx);
        }
        delete entry.signal_ctx;
        entry.signal_ctx = nullptr;
    }
    if (entry.output) { obs_output_release(entry.output); entry.output = nullptr; }
    if (entry.service) { obs_service_release(entry.service); entry.service = nullptr; }
    if (entry.video_enc) { obs_encoder_release(entry.video_enc); entry.video_enc = nullptr; }
    if (entry.audio_enc) { obs_encoder_release(entry.audio_enc); entry.audio_enc = nullptr; }

    // Strictly AFTER obs_encoder_release() so the encoder never loses its video_t prematurely.
    if (!entry.scene_view_key.empty()) {
        release_scene_view(entry.scene_view_key);
        entry.scene_view_key.clear();
    }
}

bool OutputController::is_current(const std::string &id, uint64_t gen) const
{
    auto it = entries_.find(id);
    return it != entries_.end() && it->second.generation == gen;
}

void OutputController::cb_started(void *priv, calldata_t *)
{
    auto *ctx = static_cast<SignalCtx *>(priv);
    QMetaObject::invokeMethod(ctx->self, [s = ctx->self, id = ctx->id, g = ctx->generation] {
        if (s->is_current(id, g)) s->handle_started(id);
    }, Qt::QueuedConnection);
}

void OutputController::cb_stopping(void *priv, calldata_t *)
{
    auto *ctx = static_cast<SignalCtx *>(priv);
    QMetaObject::invokeMethod(ctx->self, [s = ctx->self, id = ctx->id, g = ctx->generation] {
        if (s->is_current(id, g)) s->handle_stopping(id);
    }, Qt::QueuedConnection);
}

void OutputController::cb_stopped(void *priv, calldata_t *data)
{
    auto *ctx = static_cast<SignalCtx *>(priv);
    const int code = static_cast<int>(calldata_int(data, "code"));
    QMetaObject::invokeMethod(ctx->self, [s = ctx->self, id = ctx->id, g = ctx->generation, code] {
        if (s->is_current(id, g)) s->handle_stopped(id, code);
    }, Qt::QueuedConnection);
}

void OutputController::cb_reconnect(void *priv, calldata_t *)
{
    auto *ctx = static_cast<SignalCtx *>(priv);
    QMetaObject::invokeMethod(ctx->self, [s = ctx->self, id = ctx->id, g = ctx->generation] {
        if (s->is_current(id, g)) s->handle_reconnecting(id);
    }, Qt::QueuedConnection);
}

void OutputController::cb_reconnect_ok(void *priv, calldata_t *)
{
    auto *ctx = static_cast<SignalCtx *>(priv);
    QMetaObject::invokeMethod(ctx->self, [s = ctx->self, id = ctx->id, g = ctx->generation] {
        if (s->is_current(id, g)) s->handle_reconnect_ok(id);
    }, Qt::QueuedConnection);
}

void OutputController::handle_started(const std::string &id)
{
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.expected_stop) return;
    it->second.live = true;
    it->second.degraded = false;
    it->second.last_status.clear();
    it->second.started_ms = QDateTime::currentMSecsSinceEpoch();
    emit status_changed(QString::fromStdString(id), true, "");
    emit_aggregate_stats();
}

void OutputController::handle_stopping(const std::string &id)
{
    auto it = entries_.find(id);
    if (it == entries_.end()) return;
    it->second.live = false;
    it->second.last_kbps = 0.0;
    it->second.last_status = "Stopping...";
    emit status_changed(QString::fromStdString(id), false, it->second.last_status);
    emit_aggregate_stats();
}

void OutputController::handle_stopped(const std::string &id, int code)
{
    auto it = entries_.find(id);
    if (it == entries_.end()) return;
    const bool expected = it->second.expected_stop;
    QString reason;
    if (!expected) {
        const char *last_err = it->second.output ? obs_output_get_last_error(it->second.output) : nullptr;
        reason = take_str(multistream_format_stop_reason(code, last_err ? last_err : ""));
    }
    release_entry(it->second);
    entries_.erase(it);
    emit status_changed(QString::fromStdString(id), false, reason);
    emit stats_changed(QString::fromStdString(id), "", false);
    emit_aggregate_stats();
    if (entries_.empty()) stats_timer_.stop();
}

void OutputController::handle_reconnecting(const std::string &id)
{
    auto it = entries_.find(id);
    if (it == entries_.end()) return;
    it->second.live = false;
    it->second.last_kbps = 0.0;
    it->second.last_status = "Reconnecting...";
    emit status_changed(QString::fromStdString(id), false, it->second.last_status);
    emit_aggregate_stats();
}

void OutputController::handle_reconnect_ok(const std::string &id)
{
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.expected_stop) return;
    it->second.live = true;
    it->second.last_status.clear();
    emit status_changed(QString::fromStdString(id), true, "");
    emit_aggregate_stats();
}

void OutputController::poll_stats()
{
    if (entries_.empty()) {
        stats_timer_.stop();
        emit_aggregate_stats();
        return;
    }
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    for (auto &[id, entry] : entries_) {
        if (!entry.output || !obs_output_active(entry.output)) {
            entry.last_kbps = 0.0;
            entry.degraded = false;
            emit stats_changed(QString::fromStdString(id), "", false);
            continue;
        }
        const uint64_t bytes = obs_output_get_total_bytes(entry.output);
        const uint64_t delta = bytes >= entry.last_bytes ? bytes - entry.last_bytes : 0;
        entry.last_bytes = bytes;
        const double kbps = (static_cast<double>(delta) * 8.0) / static_cast<double>(stats_timer_.interval());
        entry.last_kbps = kbps;
        const int dropped = obs_output_get_frames_dropped(entry.output);
        const int total = obs_output_get_total_frames(entry.output);
        const double drop_pct = total > 0 ? (static_cast<double>(dropped) * 100.0) / total : 0.0;
        const int cong = static_cast<int>(std::round(std::clamp(obs_output_get_congestion(entry.output), 0.0f, 1.0f) * 100.0f));

        QString text = QString("%1 Kbps").arg(static_cast<int>(std::round(kbps)));
        if (entry.started_ms > 0) {
            text += QString::fromUtf8(" \xc2\xb7 ") + format_uptime((now_ms - entry.started_ms) / 1000);
        }
        if (dropped > 0) {
            text += QString::fromUtf8(" \xc2\xb7 %1 dropped (%2%)").arg(dropped).arg(drop_pct, 0, 'f', 1);
        }
        if (cong > 0) {
            text += QString::fromUtf8(" \xc2\xb7 %1% cong.").arg(cong);
        }
        const bool degraded = dropped > 0 || cong > 15;
        entry.degraded = degraded;
        emit stats_changed(QString::fromStdString(id), text, degraded);
    }
    emit_aggregate_stats();
}
