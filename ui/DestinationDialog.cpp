#include "DestinationDialog.hpp"
#include "PlexusUi.hpp"
#include "SvgIcon.hpp"
#include "VodTrack.hpp"
#include "multistream_ffi.h"

#include <obs.h>
#include <obs-frontend-api.h>

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>
#include <cstring>
#include <vector>

namespace {

using SvgIcon::take_str;

bool is_internal_prop(const char *name)
{
    static const char *const kSkip[] = {
        "repeat_headers", "force_cuda_tex", "disable_scenecut",
        "ffmpeg_opts", "codec_id", "mux_frag_threshold", "override_ffmpeg", nullptr};
    for (int i = 0; kSkip[i]; ++i) {
        if (std::strcmp(name, kSkip[i]) == 0) return true;
    }
    return false;
}

QString pretty_prop_label(const char *name)
{
    QString s = QString::fromUtf8(name ? name : "").replace('_', ' ');
    bool cap = true;
    for (QChar &ch : s) {
        if (ch == ' ') cap = true;
        else if (cap) { ch = ch.toUpper(); cap = false; }
    }
    return s;
}

} // namespace

DestinationDialog::DestinationDialog(const QJsonObject &existing, QWidget *parent)
    : QDialog(parent), existing_(existing), is_edit_(!existing.isEmpty())
{
    setWindowTitle(is_edit_ ? "Edit Destination" : "Add Stream Destination");
    setMinimumWidth(580);
    if (!is_edit_) resize(600, 640);

    platforms_ = QJsonDocument::fromJson(take_str(multistream_get_platforms_json()).toUtf8()).array();
    build_ui();
    load_platforms();

    if (is_edit_) {
        load_existing();
    } else if (platform_list_ && platform_list_->count() > 0) {
        platform_list_->setCurrentRow(0);
    }
    update_protocol_ui();
    update_mode_ui();
    update_preflight();
    QTimer::singleShot(0, this, [this] { adjustSize(); });
}

DestinationDialog::~DestinationDialog()
{
    if (encoder_data_) {
        obs_data_release(encoder_data_);
        encoder_data_ = nullptr;
    }
}

void DestinationDialog::set_group_expanded(QGroupBox *grp, QWidget *content, bool expanded)
{
    grp->setFlat(!expanded);
    grp->setMaximumHeight(expanded ? QWIDGETSIZE_MAX : 28);
    if (auto *lay = qobject_cast<QVBoxLayout *>(grp->layout())) {
        lay->setContentsMargins(10, expanded ? 6 : 0, 10, expanded ? 8 : 0);
    }
    content->setVisible(expanded);
}

void DestinationDialog::build_ui()
{
    const auto t = PlexusUi::tokens();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(9);

    if (!is_edit_) {
        auto *filter_row = new QHBoxLayout;
        filter_row->setContentsMargins(0, 0, 0, 0);
        filter_row->setSpacing(6);

        search_edit_ = new QLineEdit(this);
        search_edit_->setClearButtonEnabled(true);
        search_edit_->setPlaceholderText(
            QString("Search %1 platforms (Twitch, Razo, YouTube, Kick, WHIP, SRT...)").arg(platforms_.size()));
        search_edit_->addAction(SvgIcon::ui_icon("search", 13, t.muted), QLineEdit::LeadingPosition);
        connect(search_edit_, &QLineEdit::textChanged, this, [this](const QString &) { filter_platforms(); });

        category_combo_ = new QComboBox(this);
        category_combo_->addItem(QString("All (%1)").arg(platforms_.size()), "all");
        category_combo_->addItem("Popular", "popular");
        category_combo_->addItem("Creator & Gaming", "gaming");
        category_combo_->addItem("Art & Social", "creative");
        category_combo_->addItem("Open & Indie", "open");
        category_combo_->addItem("Pro & Custom", "pro");
        category_combo_->setMinimumWidth(148);
        connect(category_combo_, &QComboBox::currentIndexChanged, this, [this](int) { filter_platforms(); });

        filter_row->addWidget(search_edit_, 1);
        filter_row->addWidget(category_combo_);
        root->addLayout(filter_row);

        platform_list_ = new QListWidget(this);
        platform_list_->setViewMode(QListWidget::IconMode);
        platform_list_->setResizeMode(QListWidget::Adjust);
        platform_list_->setMovement(QListWidget::Static);
        platform_list_->setWrapping(true);
        platform_list_->setWordWrap(false);
        platform_list_->setTextElideMode(Qt::ElideRight);
        platform_list_->setIconSize(QSize(30, 24));
        platform_list_->setGridSize(QSize(108, 60));
        platform_list_->setSpacing(2);
        platform_list_->setFixedHeight(194);
        platform_list_->setStyleSheet(QString(
            "QListWidget { background: %1; border: 1px solid %2; border-radius: 6px; padding: 4px; }"
            "QListWidget::item { min-height: 0px; border-radius: 5px; padding: 3px; color: %3; font-size: 11px; border: 1px solid transparent; }"
            "QListWidget::item:selected { background: %4; color: %5; font-weight: 600; border-color: %6; }"
            "QListWidget::item:hover:!selected { background: %7; }")
            .arg(PlexusUi::css(t.sunken), PlexusUi::css(t.line), PlexusUi::css(t.text),
                 PlexusUi::rgba(t.accent, 65), PlexusUi::css(t.text),
                 PlexusUi::rgba(t.accent, 140), PlexusUi::css(t.hover)));
        connect(platform_list_, &QListWidget::currentRowChanged, this, [this](int) {
            apply_platform_selection();
        });
        root->addWidget(platform_list_);
    } else {
        auto *pbar = new QFrame(this);
        pbar->setFrameShape(QFrame::NoFrame);
        pbar->setAttribute(Qt::WA_StyledBackground, true);
        pbar->setStyleSheet(QString("QFrame { background: %1; border: 1px solid %2; border-radius: 6px; }")
            .arg(PlexusUi::css(t.card), PlexusUi::css(t.line)));
        auto *pl = new QHBoxLayout(pbar);
        pl->setContentsMargins(10, 7, 10, 7);
        pl->setSpacing(8);

        edit_tile_ = new QLabel(pbar);
        edit_tile_->setFixedSize(28, 24);
        edit_tile_->setStyleSheet("background: transparent; border: none;");

        auto *change_lbl = new QLabel("Platform:", pbar);
        change_lbl->setStyleSheet(PlexusUi::mutedStyle(11));

        edit_platform_combo_ = new QComboBox(pbar);
        edit_platform_combo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        for (const auto &v : platforms_) {
            const QJsonObject p = v.toObject();
            const QString id = p["id"].toString();
            const QString label = id == "custom" ? "Custom (RTMP / WHIP / SRT / RIST)" : p["name"].toString();
            edit_platform_combo_->addItem(
                QIcon(SvgIcon::brand_tile(
                    id, p["color"].toString(), p["ink_color"].toString(),
                    p["svg_path"].toString(), p["view_box"].toString(),
                    p["abbreviation"].toString(), p["needs_dark_border"].toBool(), 22, 18)),
                label, id);
        }
        connect(edit_platform_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
            apply_edit_platform(edit_platform_combo_->currentData().toString());
        });

        pl->addWidget(edit_tile_);
        pl->addWidget(change_lbl);
        pl->addWidget(edit_platform_combo_, 1);
        root->addWidget(pbar);
    }

    hint_label_ = new QLabel(this);
    hint_label_->setWordWrap(true);
    hint_label_->setStyleSheet(QString(
        "color: %1; font-size: 11px; background: %2; border: 1px solid %3; border-radius: 5px; padding: 6px 8px;")
        .arg(PlexusUi::css(t.muted), PlexusUi::css(t.card), PlexusUi::css(t.line)));
    root->addWidget(hint_label_);

    main_form_ = PlexusUi::make_form();

    name_edit_ = new QLineEdit(this);
    name_edit_->setMaxLength(64);
    main_form_->addRow("Name:", name_edit_);

    protocol_combo_ = new QComboBox(this);
    protocol_combo_->addItem("RTMP / RTMPS", "RTMP");
    protocol_combo_->addItem("WebRTC (WHIP)", "WHIP");
    protocol_combo_->addItem("SRT", "SRT");
    protocol_combo_->addItem("RIST", "RIST");
    PlexusUi::configure_combo(protocol_combo_, 220);
    connect(protocol_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        srt_dirty_ = false;
        update_protocol_ui();
        update_preflight();
    });
    main_form_->addRow("Protocol:", protocol_combo_);

    url_edit_ = new QLineEdit(this);
    url_edit_->setPlaceholderText("rtmps://server/app");
    connect(url_edit_, &QLineEdit::editingFinished, this, [this] {
        const QString inferred = take_str(multistream_infer_protocol(url_edit_->text().toUtf8().constData()));
        if (!inferred.isEmpty()) {
            const int idx = protocol_combo_->findData(inferred);
            if (idx >= 0 && idx != protocol_combo_->currentIndex()) {
                protocol_combo_->setCurrentIndex(idx);
            }
        }
        srt_dirty_ = false;
        update_srt_fields_from_url();
        update_preflight();
    });
    main_form_->addRow("Server URL:", url_edit_);

    key_row_ = new QWidget(this);
    auto *kl = new QHBoxLayout(key_row_);
    kl->setContentsMargins(0, 0, 0, 0);
    kl->setSpacing(5);
    key_edit_ = new QLineEdit(key_row_);
    key_edit_->setEchoMode(QLineEdit::Password);
    key_edit_->setMaxLength(512);
    key_eye_btn_ = new QPushButton(key_row_);
    key_eye_btn_->setIcon(SvgIcon::ui_icon("eye", 13, t.muted));
    key_eye_btn_->setIconSize(QSize(13, 13));
    key_eye_btn_->setFixedSize(28, 28);
    key_eye_btn_->setCheckable(true);
    key_eye_btn_->setToolTip("Show / hide stream key");
    key_eye_btn_->setStyleSheet(PlexusUi::iconButtonStyle());
    connect(key_eye_btn_, &QPushButton::toggled, this, [this](bool shown) {
        const auto tk = PlexusUi::tokens();
        key_edit_->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password);
        key_eye_btn_->setIcon(SvgIcon::ui_icon(shown ? "eye_off" : "eye", 13, shown ? tk.accent : tk.muted));
    });
    key_help_btn_ = new QPushButton("Get Key", key_row_);
    key_help_btn_->setIcon(SvgIcon::ui_icon("key", 12, t.text));
    key_help_btn_->setIconSize(QSize(12, 12));
    key_help_btn_->setFixedHeight(28);
    key_help_btn_->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(key_help_btn_, &QPushButton::clicked, this, [this] {
        const QString help = SvgIcon::find_platform(platforms_, platform_id_)["key_help_url"].toString();
        if (!help.isEmpty()) QDesktopServices::openUrl(QUrl(help));
    });
    kl->addWidget(key_edit_, 1);
    kl->addWidget(key_eye_btn_);
    kl->addWidget(key_help_btn_);
    main_form_->addRow("Stream key:", key_row_);

    audio_track_combo_ = new QComboBox(this);
    {
        const VodTrackQuery vod = query_obs_vod_track();
        audio_track_combo_->addItem(
            vod.available ? QString("Follow OBS VOD Track (Track %1)").arg(vod.track)
                          : QString("Follow OBS VOD Track (unavailable)"),
            0);
        audio_track_combo_->setItemData(
            0,
            vod.available ? QString("Automatically follows OBS's configured Twitch VOD track so DMCA music stays off this feed.")
                          : QString::fromStdString(vod.reason),
            Qt::ToolTipRole);
        if (!vod.available) {
            if (auto *m = qobject_cast<QStandardItemModel *>(audio_track_combo_->model())) {
                if (auto *it = m->item(0)) it->setEnabled(false);
            }
        }
    }
    for (int i = 1; i <= 6; ++i) audio_track_combo_->addItem(QString("Track %1").arg(i), i);
    audio_track_combo_->setCurrentIndex(1);
    PlexusUi::configure_combo(audio_track_combo_, 280);
    connect(audio_track_combo_, &QComboBox::currentIndexChanged, this, [this](int) { update_preflight(); });
    main_form_->addRow("Audio track:", audio_track_combo_);

    auto_start_chk_ = new QCheckBox("Start automatically with OBS main stream", this);
    auto_start_chk_->setChecked(true);
    sync_stop_chk_ = new QCheckBox("Stop automatically with OBS main stream", this);
    sync_stop_chk_->setChecked(true);
    main_form_->addRow("", auto_start_chk_);
    main_form_->addRow("", sync_stop_chk_);
    root->addLayout(main_form_);

    // Collapsible Connection, Delay & SRT Options
    conn_group_ = new QGroupBox("Connection, delay && SRT options", this);
    conn_group_->setCheckable(true);
    conn_group_->setChecked(false);
    conn_group_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    auto *cgl = new QVBoxLayout(conn_group_);
    cgl->setContentsMargins(10, 0, 10, 0);
    conn_content_ = new QWidget(conn_group_);
    conn_form_ = PlexusUi::make_form(conn_content_);
    conn_form_->setContentsMargins(0, 2, 0, 0);

    start_delay_spin_ = new QSpinBox(conn_content_);
    start_delay_spin_->setRange(0, 60);
    start_delay_spin_->setSpecialValueText("Instant (0 s)");
    start_delay_spin_->setSuffix(" s");
    start_delay_spin_->setMaximumWidth(140);
    start_delay_spin_->setToolTip("Optional delay before auto-starting this destination when OBS starts streaming.");

    auth_user_edit_ = new QLineEdit(conn_content_);
    auth_pass_edit_ = new QLineEdit(conn_content_);
    auth_pass_edit_->setEchoMode(QLineEdit::Password);
    srt_stream_id_edit_ = new QLineEdit(conn_content_);
    srt_passphrase_edit_ = new QLineEdit(conn_content_);
    srt_passphrase_edit_->setEchoMode(QLineEdit::Password);
    srt_latency_spin_ = new QSpinBox(conn_content_);
    srt_latency_spin_->setRange(0, 10000);
    srt_latency_spin_->setSpecialValueText("URL default");
    srt_latency_spin_->setSuffix(" ms");
    srt_latency_spin_->setMaximumWidth(140);
    srt_mode_combo_ = new QComboBox(conn_content_);
    srt_mode_combo_->addItem("URL default", "");
    srt_mode_combo_->addItem("Caller", "caller");
    srt_mode_combo_->addItem("Listener", "listener");
    srt_mode_combo_->addItem("Rendezvous", "rendezvous");
    PlexusUi::configure_combo(srt_mode_combo_, 180);
    conn_hint_ = new QLabel(conn_content_);
    conn_hint_->setWordWrap(true);
    conn_hint_->setStyleSheet(PlexusUi::mutedStyle(10));

    conn_form_->addRow("Start delay:", start_delay_spin_);
    conn_form_->addRow("Username:", auth_user_edit_);
    conn_form_->addRow("Password:", auth_pass_edit_);
    conn_form_->addRow("Stream ID:", srt_stream_id_edit_);
    conn_form_->addRow("Passphrase:", srt_passphrase_edit_);
    conn_form_->addRow("Latency:", srt_latency_spin_);
    conn_form_->addRow("Mode:", srt_mode_combo_);
    conn_form_->addRow("", conn_hint_);
    cgl->addWidget(conn_content_);
    set_group_expanded(conn_group_, conn_content_, false);
    connect(conn_group_, &QGroupBox::toggled, this, [this](bool on) {
        set_group_expanded(conn_group_, conn_content_, on);
        QTimer::singleShot(0, this, [this] { adjustSize(); });
    });
    auto mark_dirty = [this] { if (!srt_loading_) srt_dirty_ = true; };
    connect(srt_stream_id_edit_, &QLineEdit::textEdited, this, mark_dirty);
    connect(srt_passphrase_edit_, &QLineEdit::textEdited, this, mark_dirty);
    connect(srt_latency_spin_, &QSpinBox::valueChanged, this, mark_dirty);
    connect(srt_mode_combo_, &QComboBox::currentIndexChanged, this, mark_dirty);
    connect(start_delay_spin_, &QSpinBox::valueChanged, this, [this](int) { update_preflight(); });
    root->addWidget(conn_group_);

    // Collapsible Output Overrides
    ovr_group_ = new QGroupBox("Output overrides (leave closed for zero-copy)", this);
    ovr_group_->setCheckable(true);
    ovr_group_->setChecked(false);
    ovr_group_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    auto *ogl = new QVBoxLayout(ovr_group_);
    ogl->setContentsMargins(10, 0, 10, 0);
    ovr_content_ = new QWidget(ovr_group_);
    auto *of = PlexusUi::make_form(ovr_content_);
    of->setContentsMargins(0, 2, 0, 0);

    scene_combo_ = new QComboBox(ovr_content_);
    scene_combo_->addItem("Follow OBS Program", "");
    {
        obs_frontend_source_list scenes = {};
        obs_frontend_get_scenes(&scenes);
        for (size_t i = 0; i < scenes.sources.num; ++i) {
            const char *n = obs_source_get_name(scenes.sources.array[i]);
            if (n && *n) scene_combo_->addItem(QString::fromUtf8(n), QString::fromUtf8(n));
        }
        obs_frontend_source_list_free(&scenes);
    }
    PlexusUi::configure_combo(scene_combo_, 240);

    video_mode_combo_ = new QComboBox(ovr_content_);
    video_mode_combo_->addItem("Share OBS Main Stream (Zero-copy / Auto)", "ShareMainStream");
    video_mode_combo_->addItem("Share OBS Recording Encoder", "ShareRecording");
    video_mode_combo_->addItem("Platform Suggested Bitrate", "PlatformSuggested");
    video_mode_combo_->addItem("Custom Bitrate", "CustomBitrate");
    video_mode_combo_->addItem("Custom Encoder", "CustomEncoder");
    PlexusUi::configure_combo(video_mode_combo_, 310);

    bitrate_spin_ = new QSpinBox(ovr_content_);
    bitrate_spin_->setRange(500, 51000);
    bitrate_spin_->setSingleStep(500);
    bitrate_spin_->setValue(6000);
    bitrate_spin_->setSuffix(" Kbps");
    bitrate_spin_->setMaximumWidth(140);

    res_combo_ = new QComboBox(ovr_content_);
    res_combo_->addItem("Match OBS", 0);
    for (const auto &wh : {std::pair{1920, 1080}, std::pair{1600, 900}, std::pair{1280, 720},
                          std::pair{1152, 648}, std::pair{960, 540}, std::pair{854, 480},
                          std::pair{640, 360}}) {
        res_combo_->addItem(QString("%1 x %2").arg(wh.first).arg(wh.second), (wh.first << 16) | wh.second);
    }
    PlexusUi::configure_combo(res_combo_, 180);

    fps_combo_ = new QComboBox(ovr_content_);
    fps_combo_->addItem("Match OBS", 1);
    fps_combo_->addItem("Half (e.g. 60 -> 30)", 2);
    fps_combo_->addItem("Third (e.g. 60 -> 20)", 3);
    fps_combo_->addItem("Quarter (e.g. 60 -> 15)", 4);
    PlexusUi::configure_combo(fps_combo_, 200);

    audio_bitrate_combo_ = new QComboBox(ovr_content_);
    audio_bitrate_combo_->addItem("Match OBS (zero-copy on RTMP)", 0);
    for (int kbps : {64, 96, 128, 160, 192, 256, 320}) {
        audio_bitrate_combo_->addItem(QString("%1 Kbps").arg(kbps), kbps);
    }
    PlexusUi::configure_combo(audio_bitrate_combo_, 240);

    encoder_combo_ = new QComboBox(ovr_content_);
    PlexusUi::configure_combo(encoder_combo_, 300);

    show_props_chk_ = new QCheckBox("Show encoder properties", ovr_content_);
    props_scroll_ = new QScrollArea(ovr_content_);
    props_scroll_->setWidgetResizable(true);
    props_scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    props_scroll_->setFrameShape(QFrame::NoFrame);
    props_scroll_->setMaximumHeight(200);
    props_widget_ = new QWidget(props_scroll_);
    props_layout_ = PlexusUi::make_form(props_widget_);
    props_layout_->setContentsMargins(0, 4, 0, 0);
    props_scroll_->setWidget(props_widget_);

    of->addRow("Scene:", scene_combo_);
    of->addRow("Video encoding:", video_mode_combo_);
    of->addRow("Bitrate:", bitrate_spin_);
    of->addRow("Resolution:", res_combo_);
    of->addRow("Frame rate:", fps_combo_);
    of->addRow("Audio bitrate:", audio_bitrate_combo_);
    of->addRow("Encoder:", encoder_combo_);
    of->addRow("", show_props_chk_);
    of->addRow("", props_scroll_);

    ogl->addWidget(ovr_content_);
    set_group_expanded(ovr_group_, ovr_content_, false);
    connect(ovr_group_, &QGroupBox::toggled, this, [this](bool on) {
        set_group_expanded(ovr_group_, ovr_content_, on);
        QTimer::singleShot(0, this, [this] { adjustSize(); });
    });
    connect(scene_combo_, &QComboBox::currentIndexChanged, this, [this](int) { update_preflight(); });
    connect(video_mode_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        update_mode_ui();
        update_preflight();
    });
    connect(bitrate_spin_, &QSpinBox::valueChanged, this, [this](int) { update_preflight(); });
    connect(res_combo_, &QComboBox::currentIndexChanged, this, [this](int) { update_preflight(); });
    connect(fps_combo_, &QComboBox::currentIndexChanged, this, [this](int) { update_preflight(); });
    connect(audio_bitrate_combo_, &QComboBox::currentIndexChanged, this, [this](int) { update_preflight(); });
    connect(encoder_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (video_mode_combo_->currentData().toString() == "CustomEncoder") {
            if (encoder_data_) { obs_data_release(encoder_data_); encoder_data_ = nullptr; }
            rebuild_encoder_props(encoder_combo_->currentData().toString());
        }
        update_preflight();
    });
    connect(show_props_chk_, &QCheckBox::toggled, this, [this](bool) {
        update_mode_ui();
        QTimer::singleShot(0, this, [this] { adjustSize(); });
    });
    root->addWidget(ovr_group_);

    // Live pre-flight status bar
    preflight_lbl_ = new QLabel(this);
    preflight_lbl_->setWordWrap(true);
    preflight_lbl_->setStyleSheet(QString(
        "color: %1; font-size: 11px; font-weight: 600; background: %2; border: 1px solid %3; "
        "border-radius: 5px; padding: 6px 9px;")
        .arg(PlexusUi::css(t.ok), PlexusUi::rgba(t.ok, 24), PlexusUi::rgba(t.ok, 90)));
    root->addWidget(preflight_lbl_);

    // Footer buttons
    auto *bbox = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    if (auto *cancel_btn = bbox->button(QDialogButtonBox::Cancel)) {
        cancel_btn->setFixedHeight(28);
        cancel_btn->setStyleSheet(PlexusUi::compactActionButtonStyle());
    }
    auto *save_btn = bbox->addButton(is_edit_ ? "Save" : "Add Destination", QDialogButtonBox::AcceptRole);
    save_btn->setFixedHeight(28);
    save_btn->setStyleSheet(PlexusUi::accentButtonStyle());
    connect(save_btn, &QPushButton::clicked, this, &DestinationDialog::on_save);
    connect(bbox, &QDialogButtonBox::rejected, this, &QDialog::reject);

    if (is_edit_) {
        auto *del_btn = bbox->addButton("Remove", QDialogButtonBox::DestructiveRole);
        del_btn->setIcon(SvgIcon::ui_icon("trash", 12, t.err));
        del_btn->setIconSize(QSize(12, 12));
        del_btn->setFixedHeight(28);
        del_btn->setStyleSheet(PlexusUi::tintButtonStyle(t.err));
        connect(del_btn, &QPushButton::clicked, this, &DestinationDialog::on_remove);
    }
    root->addWidget(bbox);
}

void DestinationDialog::load_platforms()
{
    if (!platform_list_) return;
    platform_list_->clear();
    for (const auto &v : platforms_) {
        const QJsonObject p = v.toObject();
        const QString id = p["id"].toString();
        const QString name = id == "custom" ? "Custom" : p["name"].toString();
        auto *item = new QListWidgetItem(name, platform_list_);
        item->setSizeHint(QSize(102, 56));
        item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
        item->setData(Qt::UserRole, id);
        item->setData(Qt::UserRole + 1, p["category"].toString());
        item->setData(Qt::UserRole + 2,
                      QString("%1 %2 %3 %4").arg(p["name"].toString(), id,
                                                 p["default_protocol"].toString(),
                                                 p["setup_hint"].toString()).toLower());
        item->setToolTip(p["setup_hint"].toString());
        item->setIcon(QIcon(SvgIcon::brand_tile(
            id, p["color"].toString(), p["ink_color"].toString(),
            p["svg_path"].toString(), p["view_box"].toString(),
            p["abbreviation"].toString(), p["needs_dark_border"].toBool(), 30, 24)));
    }
}

void DestinationDialog::filter_platforms()
{
    if (!platform_list_) return;
    const QString q = search_edit_ ? search_edit_->text().trimmed().toLower() : QString();
    const QString cat = category_combo_ ? category_combo_->currentData().toString() : QString("all");

    QListWidgetItem *first_visible = nullptr;
    QListWidgetItem *current = platform_list_->currentItem();
    bool current_hidden = (current == nullptr);

    for (int i = 0; i < platform_list_->count(); ++i) {
        auto *it = platform_list_->item(i);
        const bool cat_ok = (cat == "all") || (it->data(Qt::UserRole + 1).toString() == cat);
        const bool text_ok = q.isEmpty() || it->data(Qt::UserRole + 2).toString().contains(q);
        const bool show = cat_ok && text_ok;
        it->setHidden(!show);
        if (show && !first_visible) first_visible = it;
        if (it == current && !show) current_hidden = true;
    }

    if (current_hidden && first_visible) {
        platform_list_->setCurrentItem(first_visible);
    }
}

void DestinationDialog::apply_platform_selection()
{
    if (!platform_list_ || !platform_list_->currentItem()) return;
    platform_id_ = platform_list_->currentItem()->data(Qt::UserRole).toString();
    const QJsonObject p = SvgIcon::find_platform(platforms_, platform_id_);
    name_edit_->setText(platform_id_ == "custom" ? "Custom Output" : p["name"].toString());
    url_edit_->setText(p["default_url"].toString());
    hint_label_->setText(p["setup_hint"].toString());
    key_help_btn_->setEnabled(!p["key_help_url"].toString().isEmpty());

    const int pi = protocol_combo_->findData(p["default_protocol"].toString("RTMP"));
    if (pi >= 0) protocol_combo_->setCurrentIndex(pi);

    rebuild_encoders("");
    update_protocol_ui();
    update_preflight();
}

void DestinationDialog::apply_edit_platform(const QString &new_id)
{
    if (new_id.isEmpty()) return;
    platform_id_ = new_id;
    const QJsonObject p = SvgIcon::find_platform(platforms_, platform_id_);
    if (edit_tile_) {
        edit_tile_->setPixmap(SvgIcon::brand_tile(
            platform_id_, p["color"].toString(), p["ink_color"].toString(),
            p["svg_path"].toString(), p["view_box"].toString(),
            p["abbreviation"].toString("?"), p["needs_dark_border"].toBool(), 28, 24));
    }
    hint_label_->setText(p["setup_hint"].toString("Configure your destination connection details."));
    key_help_btn_->setEnabled(!p["key_help_url"].toString().isEmpty());
    // Do NOT wipe existing URL/key unless URL is empty.
    if (url_edit_->text().trimmed().isEmpty() && !p["default_url"].toString().isEmpty()) {
        url_edit_->setText(p["default_url"].toString());
    }
    rebuild_encoders(encoder_combo_->currentData().toString());
    update_protocol_ui();
    update_preflight();
}

void DestinationDialog::load_existing()
{
    platform_id_ = existing_["platform_id"].toString("custom");
    if (edit_platform_combo_) {
        const QSignalBlocker blocker(edit_platform_combo_);
        const int idx = edit_platform_combo_->findData(platform_id_);
        edit_platform_combo_->setCurrentIndex(idx >= 0 ? idx : edit_platform_combo_->findData("custom"));
    }
    const QJsonObject p = SvgIcon::find_platform(platforms_, platform_id_);
    if (edit_tile_) {
        edit_tile_->setPixmap(SvgIcon::brand_tile(
            platform_id_, p["color"].toString(), p["ink_color"].toString(),
            p["svg_path"].toString(), p["view_box"].toString(),
            p["abbreviation"].toString("?"), p["needs_dark_border"].toBool(), 28, 24));
    }
    hint_label_->setText(p["setup_hint"].toString("Configure your destination connection details."));
    key_help_btn_->setEnabled(!p["key_help_url"].toString().isEmpty());

    name_edit_->setText(existing_["display_name"].toString());
    const int pi = protocol_combo_->findData(existing_["protocol"].toString("RTMP").toUpper());
    if (pi >= 0) protocol_combo_->setCurrentIndex(pi);
    url_edit_->setText(existing_["ingest_url"].toString());
    key_edit_->setText(existing_["stream_key"].toString());
    auth_user_edit_->setText(existing_["auth_username"].toString());
    auth_pass_edit_->setText(existing_["auth_password"].toString());
    start_delay_spin_->setValue(std::clamp(existing_["start_delay_sec"].toInt(0), 0, 60));
    auto_start_chk_->setChecked(existing_["auto_start"].toBool(true));
    sync_stop_chk_->setChecked(existing_["sync_stop"].toBool(true));

    const int ti = audio_track_combo_->findData(existing_["audio_track"].toInt(1));
    audio_track_combo_->setCurrentIndex(ti >= 0 ? ti : 1);

    const QString scene = existing_["scene_name"].toString();
    int si = scene_combo_->findData(scene);
    if (si < 0 && !scene.isEmpty()) {
        scene_combo_->addItem(scene + " (missing)", scene);
        si = scene_combo_->count() - 1;
    }
    scene_combo_->setCurrentIndex(si >= 0 ? si : 0);

    const int mi = video_mode_combo_->findData(existing_["video_mode"].toString("ShareMainStream"));
    video_mode_combo_->setCurrentIndex(mi >= 0 ? mi : 0);
    bitrate_spin_->setValue(existing_["custom_bitrate_kbps"].toInt(6000));

    const int sw = existing_["scaled_width"].toInt(0);
    const int sh = existing_["scaled_height"].toInt(0);
    const int packed = (sw > 0 && sh > 0) ? ((sw << 16) | sh) : 0;
    int ri = res_combo_->findData(packed);
    if (ri < 0 && packed != 0) {
        res_combo_->addItem(QString("%1 x %2").arg(sw).arg(sh), packed);
        ri = res_combo_->count() - 1;
    }
    res_combo_->setCurrentIndex(ri >= 0 ? ri : 0);

    const int fi = fps_combo_->findData(existing_["fps_divisor"].toInt(1));
    fps_combo_->setCurrentIndex(fi >= 0 ? fi : 0);

    const int ab = existing_["audio_bitrate_kbps"].toInt(0);
    int ai = audio_bitrate_combo_->findData(ab);
    if (ai < 0) {
        audio_bitrate_combo_->addItem(QString("%1 Kbps").arg(ab), ab);
        ai = audio_bitrate_combo_->count() - 1;
    }
    audio_bitrate_combo_->setCurrentIndex(ai);

    const QString enc_id = existing_["encoder_id"].toString();
    rebuild_encoders(enc_id);
    const QString enc_json = existing_["encoder_settings_json"].toString();
    if (!enc_json.isEmpty()) {
        if (encoder_data_) obs_data_release(encoder_data_);
        encoder_data_ = obs_data_create_from_json(enc_json.toUtf8().constData());
    }
    if (video_mode_combo_->currentData().toString() == "CustomEncoder") {
        rebuild_encoder_props(enc_id);
    }

    update_srt_fields_from_url();

    const bool has_conn = start_delay_spin_->value() > 0 || !auth_user_edit_->text().isEmpty();
    conn_group_->setChecked(has_conn);
    set_group_expanded(conn_group_, conn_content_, has_conn);

    const bool has_ovr = !scene.isEmpty() ||
                         video_mode_combo_->currentData().toString() != "ShareMainStream" ||
                         packed != 0 || fps_combo_->currentData().toInt() != 1 || ab != 0;
    ovr_group_->setChecked(has_ovr);
    set_group_expanded(ovr_group_, ovr_content_, has_ovr);
}

void DestinationDialog::update_protocol_ui()
{
    const QString proto = protocol_combo_->currentData().toString();
    const bool whip = (proto == "WHIP");
    const bool srt = (proto == "SRT");
    const bool rist = (proto == "RIST");
    const bool rtmp = (proto == "RTMP");
    const bool velora_whip = (whip && platform_id_ == "velora");

    if (auto *lbl = qobject_cast<QLabel *>(main_form_->labelForField(url_edit_))) {
        lbl->setText(whip ? "WHIP endpoint:" : (srt ? "SRT URL:" : (rist ? "RIST URL:" : "Server URL:")));
    }
    if (auto *lbl = qobject_cast<QLabel *>(main_form_->labelForField(key_row_))) {
        lbl->setText(whip ? "Bearer token:" : ((srt || rist) ? "Auth:" : "Stream key:"));
    }
    url_edit_->setPlaceholderText(
        whip ? "https://server/whip" : (srt ? "srt://host:9000" : (rist ? "rist://host:5000" : "rtmps://server/app")));
    key_edit_->setEnabled(!srt && !rist && !velora_whip);
    key_eye_btn_->setEnabled(!srt && !rist && !velora_whip);
    if (velora_whip) key_edit_->clear();
    key_edit_->setPlaceholderText(
        velora_whip ? "Embedded in Velora URL (leave empty)" :
        whip ? "Optional bearer token" :
        (srt || rist) ? "Configured inside URL / options below" : "Stream key");
    key_help_btn_->setVisible(!srt && !rist);

    // Keep Connection options visible for ALL protocols so start delay is always accessible.
    conn_group_->setVisible(true);
    conn_form_->setRowVisible(start_delay_spin_, true);
    conn_form_->setRowVisible(auth_user_edit_, rtmp);
    conn_form_->setRowVisible(auth_pass_edit_, rtmp);
    QWidget *const srt_widgets[] = {srt_stream_id_edit_, srt_passphrase_edit_, srt_latency_spin_, srt_mode_combo_};
    for (QWidget *w : srt_widgets) {
        conn_form_->setRowVisible(w, srt);
    }
    conn_hint_->setText(
        whip ? "Optional auto-start delay when OBS starts streaming."
        : rtmp ? "Optional server auth & auto-start delay; most platforms only need a stream key."
        : srt ? "Extra URL query parameters are preserved automatically."
        : "RIST uses the complete receiver URL including auth and transport options.");

    update_srt_fields_from_url();
    rebuild_encoders(encoder_combo_->currentData().toString());
}

void DestinationDialog::update_srt_fields_from_url()
{
    if (srt_dirty_) return;
    srt_loading_ = true;
    const QJsonObject o = QJsonDocument::fromJson(
        take_str(multistream_parse_srt_url_json(url_edit_->text().toUtf8().constData())).toUtf8()).object();
    srt_stream_id_edit_->setText(o["stream_id"].toString());
    srt_passphrase_edit_->setText(o["passphrase"].toString());
    srt_latency_spin_->setValue(o["latency_ms"].toInt(0));
    const int mi = srt_mode_combo_->findData(o["mode"].toString());
    srt_mode_combo_->setCurrentIndex(mi >= 0 ? mi : 0);
    srt_loading_ = false;
}

void DestinationDialog::update_mode_ui()
{
    const QString mode = video_mode_combo_->currentData().toString();
    const bool share_main = (mode == "ShareMainStream");
    bitrate_spin_->setEnabled(mode == "CustomBitrate");
    encoder_combo_->setEnabled(mode == "CustomEncoder");
    show_props_chk_->setEnabled(mode == "CustomEncoder");

    const bool show_props = (mode == "CustomEncoder") && show_props_chk_->isChecked() &&
                            props_layout_ && props_layout_->rowCount() > 0;
    props_scroll_->setVisible(show_props);

    if (share_main) {
        sync_stop_chk_->setChecked(true);
        sync_stop_chk_->setEnabled(false);
        sync_stop_chk_->setToolTip("Zero-copy outputs stop with OBS main stream because borrowed encoders close with it.");
    } else {
        sync_stop_chk_->setEnabled(true);
        sync_stop_chk_->setToolTip("Outputs with borrowed encoders always stop when their donor stops.");
    }
}

void DestinationDialog::update_preflight()
{
    if (!preflight_lbl_) return;
    const auto t = PlexusUi::tokens();
    const QString proto = protocol_combo_->currentData().toString();
    const QString mode = video_mode_combo_->currentData().toString();
    const bool has_scene = !scene_combo_->currentData().toString().isEmpty();
    const bool has_geom = (res_combo_->currentData().toInt() != 0) || (fps_combo_->currentData().toInt() != 1);
    const int ab = audio_bitrate_combo_->currentData().toInt();
    const int track = audio_track_combo_->currentData().toInt();
    const int delay = start_delay_spin_->value();

    const QString track_txt = track == 0 ? QString("VOD Track") : QString("Track %1").arg(track);
    const QString delay_txt = delay > 0 ? QString::fromUtf8(" \xc2\xb7 %1s delay").arg(delay) : QString();

    const bool pure_zero_copy = (proto == "RTMP") && (mode == "ShareMainStream") && !has_scene && !has_geom && (ab == 0);
    QColor accent = t.ok;
    QString msg;

    if (pure_zero_copy) {
        msg = QString::fromUtf8("Zero-copy video + audio (0% extra GPU/CPU if OBS codec matches) \xc2\xb7 %1%2")
            .arg(track_txt, delay_txt);
        accent = t.ok;
    } else if (mode == "ShareRecording" && proto == "RTMP" && !has_scene && !has_geom) {
        msg = QString::fromUtf8("Shares OBS recording video encoder \xc2\xb7 %1%2").arg(track_txt, delay_txt);
        accent = t.ok;
    } else if (proto == "WHIP") {
        msg = QString::fromUtf8("WHIP output (dedicated video + Opus audio) \xc2\xb7 %1%2").arg(track_txt, delay_txt);
        accent = t.accent;
    } else if (proto == "SRT" || proto == "RIST") {
        msg = QString::fromUtf8("%1 MPEG-TS output (dedicated encode, pooled if identical) \xc2\xb7 %2%3")
            .arg(proto, track_txt, delay_txt);
        accent = t.accent;
    } else {
        const QString reason = mode == "CustomBitrate"
            ? QString("Dedicated %1 Kbps encode").arg(bitrate_spin_->value())
            : mode == "CustomEncoder"
                ? QString("Custom encoder")
                : mode == "PlatformSuggested"
                    ? QString("Platform suggested bitrate")
                    : QString("Dedicated encode (GPU H.264 fallback if needed)");
        msg = QString::fromUtf8("%1 (pooled if identical) \xc2\xb7 %2%3").arg(reason, track_txt, delay_txt);
        accent = t.warn;
    }

    preflight_lbl_->setText(msg);
    preflight_lbl_->setStyleSheet(QString(
        "color: %1; font-size: 11px; font-weight: 600; background: %2; border: 1px solid %3; "
        "border-radius: 5px; padding: 6px 9px;")
        .arg(PlexusUi::css(accent), PlexusUi::rgba(accent, 24), PlexusUi::rgba(accent, 90)));
}

void DestinationDialog::rebuild_encoders(const QString &saved_id)
{
    if (!encoder_combo_) return;
    const QSignalBlocker blocker(encoder_combo_);
    encoder_combo_->clear();
    encoder_combo_->addItem("Match OBS encoder", "");

    const QString proto = protocol_combo_->currentData().toString();
    const QString out_id = (proto == "WHIP")
        ? "whip_output"
        : ((proto == "SRT" || proto == "RIST") ? "ffmpeg_mpegts_muxer" : "rtmp_output");
    const char *out_codecs = obs_get_output_supported_video_codecs(out_id.toUtf8().constData());
    const QStringList allowed_by_out = out_codecs ? QString::fromUtf8(out_codecs).split(';', Qt::SkipEmptyParts) : QStringList{};

    struct Entry { QString id; QString label; int tier; };
    std::vector<Entry> list;
    const char *eid = nullptr;
    for (size_t i = 0; obs_enum_encoder_types(i, &eid); ++i) {
        if (obs_get_encoder_type(eid) != OBS_ENCODER_VIDEO) continue;
        const QString id = QString::fromUtf8(eid);
        const char *codec = obs_get_encoder_codec(eid);
        const QString c = QString::fromUtf8(codec ? codec : "");
        const bool deprecated = (obs_get_encoder_caps(eid) & OBS_ENCODER_CAP_DEPRECATED) != 0;
        const bool out_ok = allowed_by_out.isEmpty() || allowed_by_out.contains(c);
        const bool plat_ok = multistream_platform_allows_codec(
            platform_id_.toUtf8().constData(), proto.toUtf8().constData(), c.toUtf8().constData()) != 0;
        const bool ok = !deprecated && out_ok && plat_ok;
        if (!ok && id != saved_id) continue;

        const char *disp = obs_encoder_get_display_name(eid);
        QString label = disp && *disp ? QString::fromUtf8(disp) : id;
        if (!c.isEmpty()) label = c.toUpper() + " — " + label;
        const QString lower = id.toLower();
        const bool hw = lower.contains("nvenc") || lower.contains("qsv") || lower.contains("amf");
        list.push_back({id, ok ? label : label + " (incompatible)", hw ? 0 : 1});
    }
    std::sort(list.begin(), list.end(), [](const Entry &a, const Entry &b) {
        return a.tier != b.tier ? a.tier < b.tier : a.label < b.label;
    });
    for (const auto &e : list) encoder_combo_->addItem(e.label, e.id);
    if (!saved_id.isEmpty() && encoder_combo_->findData(saved_id) < 0) {
        encoder_combo_->addItem(saved_id + " (unavailable)", saved_id);
    }
    const int idx = saved_id.isEmpty() ? 0 : encoder_combo_->findData(saved_id);
    encoder_combo_->setCurrentIndex(idx >= 0 ? idx : 0);
}

void DestinationDialog::clear_encoder_props()
{
    auto *nw = new QWidget(props_scroll_);
    props_layout_ = PlexusUi::make_form(nw);
    props_layout_->setContentsMargins(0, 4, 0, 0);
    props_scroll_->setWidget(nw);
    props_widget_ = nw;
}

void DestinationDialog::rebuild_encoder_props(const QString &enc_id)
{
    clear_encoder_props();
    if (enc_id.isEmpty()) return;
    const QByteArray ba = enc_id.toUtf8();
    obs_data_t *defaults = obs_encoder_defaults(ba.constData());
    if (defaults) {
        if (encoder_data_) { obs_data_apply(defaults, encoder_data_); obs_data_release(encoder_data_); }
        encoder_data_ = defaults;
    } else if (!encoder_data_) {
        encoder_data_ = obs_data_create();
    }
    obs_properties_t *props = obs_get_encoder_properties(ba.constData());
    if (!props) return;
    obs_properties_apply_settings(props, encoder_data_);

    for (obs_property_t *prop = obs_properties_first(props); prop; obs_property_next(&prop)) {
        const char *pn = obs_property_name(prop);
        if (!pn || is_internal_prop(pn) || !obs_property_visible(prop)) continue;
        const char *pd = obs_property_description(prop);
        const QString lbl = (pd && *pd && std::strcmp(pd, pn) != 0) ? QString::fromUtf8(pd) : pretty_prop_label(pn);
        const QString key = QString::fromUtf8(pn);
        QWidget *w = nullptr;

        switch (obs_property_get_type(prop)) {
        case OBS_PROPERTY_BOOL: {
            auto *cb = new QCheckBox(props_widget_);
            cb->setChecked(obs_data_get_bool(encoder_data_, pn));
            connect(cb, &QCheckBox::toggled, this, [this, key](bool v) {
                obs_data_set_bool(encoder_data_, key.toUtf8().constData(), v);
            });
            w = cb;
            break;
        }
        case OBS_PROPERTY_INT: {
            auto *sb = new QSpinBox(props_widget_);
            const int mx = obs_property_int_max(prop);
            const int mn = obs_property_int_min(prop);
            sb->setRange(mn, mx > mn ? mx : INT_MAX);
            sb->setSingleStep(std::max(1, obs_property_int_step(prop)));
            sb->setValue(static_cast<int>(obs_data_get_int(encoder_data_, pn)));
            connect(sb, &QSpinBox::valueChanged, this, [this, key](int v) {
                obs_data_set_int(encoder_data_, key.toUtf8().constData(), v);
            });
            w = sb;
            break;
        }
        case OBS_PROPERTY_FLOAT: {
            auto *sb = new QDoubleSpinBox(props_widget_);
            sb->setRange(obs_property_float_min(prop), obs_property_float_max(prop));
            sb->setSingleStep(std::max(0.1, obs_property_float_step(prop)));
            sb->setValue(obs_data_get_double(encoder_data_, pn));
            connect(sb, &QDoubleSpinBox::valueChanged, this, [this, key](double v) {
                obs_data_set_double(encoder_data_, key.toUtf8().constData(), v);
            });
            w = sb;
            break;
        }
        case OBS_PROPERTY_TEXT: {
            auto *le = new QLineEdit(props_widget_);
            le->setText(QString::fromUtf8(obs_data_get_string(encoder_data_, pn)));
            connect(le, &QLineEdit::textChanged, this, [this, key](const QString &v) {
                obs_data_set_string(encoder_data_, key.toUtf8().constData(), v.toUtf8().constData());
            });
            w = le;
            break;
        }
        case OBS_PROPERTY_LIST: {
            auto *cb = new QComboBox(props_widget_);
            const obs_combo_format fmt = obs_property_list_format(prop);
            for (size_t i = 0; i < obs_property_list_item_count(prop); ++i) {
                const char *in = obs_property_list_item_name(prop, i);
                if (!in) continue;
                if (fmt == OBS_COMBO_FORMAT_STRING)
                    cb->addItem(QString::fromUtf8(in), QString::fromUtf8(obs_property_list_item_string(prop, i)));
                else if (fmt == OBS_COMBO_FORMAT_INT)
                    cb->addItem(QString::fromUtf8(in), QVariant(static_cast<qlonglong>(obs_property_list_item_int(prop, i))));
                else if (fmt == OBS_COMBO_FORMAT_FLOAT)
                    cb->addItem(QString::fromUtf8(in), QVariant(obs_property_list_item_float(prop, i)));
            }
            const int cur = fmt == OBS_COMBO_FORMAT_STRING
                ? cb->findData(QString::fromUtf8(obs_data_get_string(encoder_data_, pn)))
                : fmt == OBS_COMBO_FORMAT_INT
                    ? cb->findData(QVariant(static_cast<qlonglong>(obs_data_get_int(encoder_data_, pn))))
                    : cb->findData(QVariant(obs_data_get_double(encoder_data_, pn)));
            if (cur >= 0) cb->setCurrentIndex(cur);
            connect(cb, &QComboBox::currentIndexChanged, this, [this, cb, key, fmt](int) {
                if (!encoder_data_) return;
                const QByteArray k = key.toUtf8();
                if (fmt == OBS_COMBO_FORMAT_STRING) obs_data_set_string(encoder_data_, k.constData(), cb->currentData().toString().toUtf8().constData());
                else if (fmt == OBS_COMBO_FORMAT_INT) obs_data_set_int(encoder_data_, k.constData(), cb->currentData().toLongLong());
                else if (fmt == OBS_COMBO_FORMAT_FLOAT) obs_data_set_double(encoder_data_, k.constData(), cb->currentData().toDouble());
            });
            w = cb;
            break;
        }
        default:
            break;
        }
        if (w) {
            w->setEnabled(obs_property_enabled(prop));
            props_layout_->addRow(lbl + ":", w);
        }
    }
    obs_properties_destroy(props);
}

void DestinationDialog::on_save()
{
    const QString proto = protocol_combo_->currentData().toString();
    QString url = url_edit_->text().trimmed();

    if (proto == "SRT" && srt_dirty_) {
        const QJsonObject opts{
            {"stream_id", srt_stream_id_edit_->text()},
            {"passphrase", srt_passphrase_edit_->text()},
            {"latency_ms", srt_latency_spin_->value()},
            {"mode", srt_mode_combo_->currentData().toString()},
        };
        const QString opts_str = QString::fromUtf8(QJsonDocument(opts).toJson(QJsonDocument::Compact));
        const QJsonObject res = QJsonDocument::fromJson(
            take_str(multistream_update_srt_url_json(url.toUtf8().constData(), opts_str.toUtf8().constData())).toUtf8()).object();
        if (!res["ok"].toBool()) {
            QMessageBox::warning(this, "SRT options", res["error"].toString("Invalid SRT options."));
            return;
        }
        url = res["url"].toString();
        url_edit_->setText(url);
        srt_dirty_ = false;
    }

    const QJsonObject url_check = QJsonDocument::fromJson(
        take_str(multistream_validate_url(url.toUtf8().constData(), proto.toUtf8().constData())).toUtf8()).object();
    if (!url_check["ok"].toBool()) {
        QMessageBox::warning(this, "Check server URL", url_check["error"].toString("Invalid ingest URL."));
        return;
    }

    const QString mode = video_mode_combo_->currentData().toString();
    const int packed_res = res_combo_->currentData().toInt();
    QJsonObject obj;
    obj["id"] = is_edit_ ? existing_["id"].toString() : QString();
    obj["platform_id"] = platform_id_.isEmpty() ? "custom" : platform_id_;
    obj["display_name"] = name_edit_->text().trimmed().isEmpty()
        ? SvgIcon::find_platform(platforms_, platform_id_)["name"].toString("Output")
        : name_edit_->text().trimmed();
    obj["protocol"] = proto;
    obj["ingest_url"] = url;
    obj["stream_key"] = key_edit_->text().trimmed();
    obj["auth_username"] = auth_user_edit_->text();
    obj["auth_password"] = auth_pass_edit_->text();
    obj["enabled"] = is_edit_ ? existing_["enabled"].toBool(true) : true;
    obj["auto_start"] = auto_start_chk_->isChecked();
    obj["sync_stop"] = sync_stop_chk_->isChecked();
    obj["start_delay_sec"] = start_delay_spin_->value();
    obj["audio_track"] = audio_track_combo_->currentData().toInt();
    obj["audio_bitrate_kbps"] = audio_bitrate_combo_->currentData().toInt();
    obj["scene_name"] = scene_combo_->currentData().toString();
    obj["video_mode"] = mode;
    obj["custom_bitrate_kbps"] = bitrate_spin_->value();
    obj["scaled_width"] = packed_res ? (packed_res >> 16) : 0;
    obj["scaled_height"] = packed_res ? (packed_res & 0xFFFF) : 0;
    obj["fps_divisor"] = fps_combo_->currentData().toInt();
    obj["encoder_id"] = mode == "CustomEncoder" ? encoder_combo_->currentData().toString() : QString();
    if (mode == "CustomEncoder" && encoder_data_) {
        const char *j = obs_data_get_json(encoder_data_);
        obj["encoder_settings_json"] = j ? QString::fromUtf8(j) : QString();
    } else {
        obj["encoder_settings_json"] = QString();
    }

    const QString payload = QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    const QJsonObject res = QJsonDocument::fromJson(
        take_str(multistream_config_upsert_json(payload.toUtf8().constData())).toUtf8()).object();
    if (!res["ok"].toBool()) {
        QMessageBox::warning(this, "Save failed", res["error"].toString("Could not save destination."));
        return;
    }
    saved_id_ = res["id"].toString();
    accept();
}

void DestinationDialog::on_remove()
{
    if (QMessageBox::question(this, "Remove destination",
                              QString("Remove '%1'?").arg(name_edit_->text())) != QMessageBox::Yes) {
        return;
    }
    const QString id = existing_["id"].toString();
    const QJsonObject res = QJsonDocument::fromJson(
        take_str(multistream_config_remove(id.toUtf8().constData())).toUtf8()).object();
    if (!res["ok"].toBool()) {
        QMessageBox::warning(this, "Remove failed", res["error"].toString("Could not remove destination."));
        return;
    }
    saved_id_.clear();
    accept();
}
