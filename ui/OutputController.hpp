#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

#include <callback/calldata.h>
#include <obs.h>

#include <cstdint>
#include <map>
#include <string>

class OutputController : public QObject {
    Q_OBJECT
public:
    explicit OutputController(QObject *parent = nullptr);
    ~OutputController() override;

    void on_main_stream_starting();
    void on_main_stream_stopped();
    void on_recording_stopped();

    void start_destination(const std::string &id);
    void stop_destination(const std::string &id, bool force = false);
    void start_all();
    void stop_all();

    bool is_live(const std::string &id) const;
    bool has_output(const std::string &id) const;
    bool has_any_output() const { return !entries_.empty() || !pending_starts_.empty(); }
    int live_count() const;
    bool is_bandwidth_test() const { return bandwidth_test_; }
    QString encoder_summary(const std::string &id) const;
    QString status_message(const std::string &id) const;

signals:
    void status_changed(const QString &id, bool live, const QString &message);
    void stats_changed(const QString &id, const QString &stats_text, bool degraded);
    void aggregate_stats_changed(int live_count, double total_kbps, bool any_degraded);
    void bandwidth_test_changed(bool active);

private:
    struct SignalCtx {
        OutputController *self = nullptr;
        std::string id;
        uint64_t generation = 0;
    };

    struct SceneViewLease {
        obs_view_t *view = nullptr;
        video_t *video = nullptr;
        int refs = 0;
    };

    struct OutputEntry {
        obs_output_t *output = nullptr;
        obs_service_t *service = nullptr;
        obs_encoder_t *video_enc = nullptr;
        obs_encoder_t *audio_enc = nullptr;
        std::string scene_view_key;
        std::string video_share_key;
        std::string audio_share_key;
        SignalCtx *signal_ctx = nullptr;

        bool borrowed_main_video = false;
        bool borrowed_rec_video = false;
        bool borrowed_main_audio = false;
        bool sync_stop = true;
        bool expected_stop = false;
        bool live = false;
        bool degraded = false;
        uint64_t generation = 0;
        uint64_t last_bytes = 0;
        double last_kbps = 0.0;
        qint64 started_ms = 0;
        QString summary;
        QString last_status;
    };

    struct PendingStart {
        uint64_t token = 0;
        QString status;
    };

    static void cb_started(void *priv, calldata_t *data);
    static void cb_stopping(void *priv, calldata_t *data);
    static void cb_stopped(void *priv, calldata_t *data);
    static void cb_reconnect(void *priv, calldata_t *data);
    static void cb_reconnect_ok(void *priv, calldata_t *data);

    bool is_current(const std::string &id, uint64_t gen) const;
    void handle_started(const std::string &id);
    void handle_stopping(const std::string &id);
    void handle_stopped(const std::string &id, int code);
    void handle_reconnecting(const std::string &id);
    void handle_reconnect_ok(const std::string &id);

    void start_entry(const QJsonObject &dest);
    void release_entry(OutputEntry &entry);
    void cancel_pending(const std::string &id);
    video_t *acquire_scene_view(const std::string &scene_name, std::string &out_key, QString &out_err);
    void release_scene_view(const std::string &key);

    QString find_fallback_h264_encoder() const;
    QJsonObject build_runtime_snapshot(const QString &output_id) const;
    bool detect_bandwidth_test() const;
    void emit_aggregate_stats();
    void poll_stats();

    std::map<std::string, OutputEntry> entries_;
    std::map<std::string, PendingStart> pending_starts_;
    std::map<std::string, SceneViewLease> scene_views_;
    uint64_t generation_ = 0;
    bool bandwidth_test_ = false;
    QTimer stats_timer_;
};
