#include "DestinationCard.hpp"
#include "DestinationDialog.hpp"
#include "OutputController.hpp"
#include "PlexusUi.hpp"
#include "SvgIcon.hpp"
#include "multistream_ffi.h"

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QMessageBox>
#include <QMouseEvent>
#include <QSizePolicy>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

DestinationCard::DestinationCard(const QJsonObject &dest, const QJsonObject &platform,
                                 OutputController *controller, QWidget *parent)
    : QFrame(parent),
      dest_(dest),
      platform_(platform),
      id_(dest["id"].toString().toStdString()),
      controller_(controller)
{
    setObjectName("msCard");
    setFrameShape(QFrame::NoFrame);
    setAttribute(Qt::WA_StyledBackground, true);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu(this);
        populate_menu(&menu);
        menu.exec(mapToGlobal(pos));
    });
    build_ui();
}

void DestinationCard::apply_stripe(const QColor &stripe, bool highlight)
{
    const QString qss = PlexusUi::cardStyle(stripe, highlight);
    if (qss != last_card_qss_) {
        last_card_qss_ = qss;
        setStyleSheet(qss);
    }
}

void DestinationCard::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        on_edit();
        event->accept();
        return;
    }
    QFrame::mouseDoubleClickEvent(event);
}

void DestinationCard::populate_menu(QMenu *menu)
{
    const auto t = PlexusUi::tokens();
    const QString qid = QString::fromStdString(id_);

    auto *edit_act = menu->addAction(SvgIcon::ui_icon("pencil", 12, t.text), "Edit...");
    connect(edit_act, &QAction::triggered, this, &DestinationCard::on_edit);

    auto *dup_act = menu->addAction(SvgIcon::ui_icon("copy", 12, t.text), "Duplicate");
    connect(dup_act, &QAction::triggered, this, [this, qid] { emit duplicate_requested(qid); });

    const QString help_url = platform_["key_help_url"].toString();
    auto *dash_act = menu->addAction(SvgIcon::ui_icon("external", 12, t.text), "Open Dashboard");
    dash_act->setEnabled(!help_url.isEmpty());
    connect(dash_act, &QAction::triggered, this, [help_url] {
        if (!help_url.isEmpty()) QDesktopServices::openUrl(QUrl(help_url));
    });

    menu->addSeparator();

    auto *up_act = menu->addAction(SvgIcon::ui_icon("arrow_up", 12, t.text), "Move Up");
    connect(up_act, &QAction::triggered, this, [this, qid] { emit move_requested(qid, -1); });

    auto *dn_act = menu->addAction(SvgIcon::ui_icon("arrow_down", 12, t.text), "Move Down");
    connect(dn_act, &QAction::triggered, this, [this, qid] { emit move_requested(qid, 1); });

    menu->addSeparator();

    auto *rm_act = menu->addAction(SvgIcon::ui_icon("trash", 12, t.err), "Remove...");
    connect(rm_act, &QAction::triggered, this, [this, qid] { emit remove_requested(qid); });
}

void DestinationCard::build_ui()
{
    const auto t = PlexusUi::tokens();
    apply_stripe(t.faint, false);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 7, 8, 7);
    root->setSpacing(4);

    // Row 1: enable | brand tile | name (stretch) | edit | more | Start/Stop
    auto *row1 = new QHBoxLayout;
    row1->setContentsMargins(0, 0, 0, 0);
    row1->setSpacing(5);

    enabled_chk_ = new QCheckBox(this);
    enabled_chk_->setFixedWidth(18);
    enabled_chk_->setChecked(dest_["enabled"].toBool(true));
    enabled_chk_->setStyleSheet(PlexusUi::cardCheckboxStyle());
    enabled_chk_->setToolTip("Include this destination in Auto-start, Start All, and hotkeys.");
    connect(enabled_chk_, &QCheckBox::toggled, this, [this](bool on) {
        dest_["enabled"] = on;
        if (!on && controller_) controller_->stop_destination(id_, false);
        const QString payload = QString::fromUtf8(QJsonDocument(dest_).toJson(QJsonDocument::Compact));
        const QJsonObject res = QJsonDocument::fromJson(
            SvgIcon::take_str(multistream_config_upsert_json(payload.toUtf8().constData())).toUtf8()).object();
        if (!res["ok"].toBool()) {
            QMessageBox::warning(this, "Save failed", res["error"].toString("Could not save destination."));
        }
        emit changed();
    });

    auto *tile = new QLabel(this);
    tile->setFixedSize(26, 24);
    tile->setPixmap(SvgIcon::brand_tile(
        platform_["id"].toString(dest_["platform_id"].toString()),
        platform_["color"].toString(),
        platform_["ink_color"].toString(),
        platform_["svg_path"].toString(),
        platform_["view_box"].toString(),
        platform_["abbreviation"].toString("?"),
        platform_["needs_dark_border"].toBool(), 26, 24));
    tile->setToolTip(platform_["name"].toString("Custom"));
    tile->setStyleSheet("background: transparent; border: none;");

    const QString display_name = dest_["display_name"].toString();
    name_lbl_ = new QLabel(display_name, this);
    name_lbl_->setStyleSheet(QString("font-size: 12px; font-weight: 600; color: %1; background: transparent; border: none;")
        .arg(PlexusUi::css(t.text)));
    name_lbl_->setMinimumWidth(0);
    name_lbl_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    name_lbl_->setToolTip(display_name);

    auto *edit_btn = new QPushButton(this);
    edit_btn->setIcon(SvgIcon::ui_icon("pencil", 12, t.muted));
    edit_btn->setIconSize(QSize(12, 12));
    edit_btn->setFixedSize(24, 24);
    edit_btn->setToolTip("Edit destination");
    edit_btn->setStyleSheet(PlexusUi::iconButtonStyle());
    connect(edit_btn, &QPushButton::clicked, this, &DestinationCard::on_edit);

    auto *more_btn = new QToolButton(this);
    more_btn->setIcon(SvgIcon::ui_icon("more", 13, t.muted));
    more_btn->setIconSize(QSize(13, 13));
    more_btn->setFixedSize(24, 24);
    more_btn->setAutoRaise(true);
    more_btn->setPopupMode(QToolButton::InstantPopup);
    more_btn->setToolTip("More actions");
    more_btn->setStyleSheet(PlexusUi::toolButtonStyle());
    auto *menu = new QMenu(more_btn);
    populate_menu(menu);
    more_btn->setMenu(menu);

    toggle_btn_ = new QPushButton("Start", this);
    toggle_btn_->setFixedSize(54, 24);
    toggle_btn_->setStyleSheet(PlexusUi::tintButtonStyle(t.ok));
    connect(toggle_btn_, &QPushButton::clicked, this, &DestinationCard::on_toggle);

    row1->addWidget(enabled_chk_);
    row1->addWidget(tile);
    row1->addWidget(name_lbl_, 1);
    row1->addWidget(edit_btn);
    row1->addWidget(more_btn);
    row1->addWidget(toggle_btn_);
    root->addLayout(row1);

    // Row 2: lamp | status text (stretch) | compact non-default chips
    auto *row2 = new QHBoxLayout;
    row2->setContentsMargins(22, 0, 0, 0);
    row2->setSpacing(5);

    lamp_ = new QLabel(this);
    lamp_->setFixedSize(8, 8);
    lamp_->setStyleSheet("background: transparent; border: none;");
    lamp_->setPixmap(SvgIcon::status_lamp(t.ok, false, 8));

    sub_lbl_ = new QLabel(this);
    sub_lbl_->setMinimumWidth(0);
    sub_lbl_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    sub_lbl_->setStyleSheet(PlexusUi::mutedStyle(10));

    row2->addWidget(lamp_);
    row2->addWidget(sub_lbl_, 1);

    auto add_chip = [&](const QString &label, const QColor &col, const QString &tip = {}) {
        auto *chip = new QLabel(label, this);
        chip->setStyleSheet(PlexusUi::chipStyle(col));
        if (!tip.isEmpty()) chip->setToolTip(tip);
        row2->addWidget(chip);
    };

    if (!dest_["auto_start"].toBool(true)) {
        add_chip("MANUAL", t.muted, "Manual start only (does not auto-start with OBS stream).");
    }
    const QString proto = dest_["protocol"].toString("RTMP").toUpper();
    if (proto != "RTMP") {
        add_chip(proto, t.accent, QString("Transport protocol: %1").arg(proto));
    }
    const int track = dest_["audio_track"].toInt(1);
    if (track != 1) {
        add_chip(track == 0 ? "VOD" : QString("T%1").arg(track), t.accent,
                 track == 0 ? "Follows OBS's Twitch VOD track." : QString("Uses OBS audio track %1.").arg(track));
    }
    if (dest_["video_mode"].toString() == "ShareRecording") {
        add_chip("REC", t.accent, "Borrows OBS's recording video encoder.");
    }
    const QString scene = dest_["scene_name"].toString();
    if (!scene.isEmpty()) {
        add_chip("SCENE", t.accent, QString("Uses dedicated scene: %1").arg(scene));
    }
    const int delay = dest_["start_delay_sec"].toInt(0);
    if (delay > 0) {
        add_chip(QString("%1s").arg(delay), t.warn, QString("Auto-start delayed by %1 second(s).").arg(delay));
    }
    root->addLayout(row2);

    // Row 3: live telemetry (hidden while idle)
    stats_lbl_ = new QLabel(this);
    stats_lbl_->setContentsMargins(35, 0, 0, 0);
    stats_lbl_->setStyleSheet(PlexusUi::mutedStyle(10));
    stats_lbl_->setVisible(false);
    root->addWidget(stats_lbl_);

    update_status(controller_ && controller_->is_live(id_),
                  controller_ ? controller_->status_message(id_) : QString());
}

void DestinationCard::update_status(bool live, const QString &message)
{
    const auto t = PlexusUi::tokens();
    const bool enabled = dest_["enabled"].toBool(true);
    const bool has_out = controller_ && controller_->has_output(id_);
    is_live_ = live;

    const bool is_transient = message == "Starting..." ||
                              message == "Stopping..." ||
                              message == "Reconnecting..." ||
                              message.startsWith("Starting in ");

    if (!enabled && !has_out) {
        apply_stripe(t.faint, false);
        lamp_->setPixmap(SvgIcon::status_lamp(t.faint, false, 8));
        sub_lbl_->setText("Disabled");
        sub_lbl_->setToolTip("Destination is disabled.");
        sub_lbl_->setStyleSheet(PlexusUi::mutedStyle(10));
        toggle_btn_->setText("Start");
        toggle_btn_->setEnabled(false);
        toggle_btn_->setStyleSheet(PlexusUi::tintButtonStyle(t.muted));
        update_stats("", false);
        return;
    }

    if (is_transient) {
        apply_stripe(t.warn, true);
        lamp_->setPixmap(SvgIcon::status_lamp(t.warn, true, 8));
        sub_lbl_->setText(message);
        sub_lbl_->setToolTip(message);
        sub_lbl_->setStyleSheet(PlexusUi::statusStyle(t.warn, 10, true));
        toggle_btn_->setText(message == "Stopping..." ? "..." : "Stop");
        toggle_btn_->setEnabled(message != "Stopping...");
        toggle_btn_->setStyleSheet(PlexusUi::tintButtonStyle(t.err));
    } else if (live) {
        apply_stripe(t.ok, false);
        lamp_->setPixmap(SvgIcon::status_lamp(t.ok, true, 8));
        const QString sum = controller_ ? controller_->encoder_summary(id_) : QString();
        const QString text = sum.isEmpty() ? QString("Live") : QString::fromUtf8("Live \xc2\xb7 ") + sum;
        sub_lbl_->setText(text);
        sub_lbl_->setToolTip(text);
        sub_lbl_->setStyleSheet(PlexusUi::statusStyle(t.ok, 10, true));
        toggle_btn_->setText("Stop");
        toggle_btn_->setEnabled(true);
        toggle_btn_->setStyleSheet(PlexusUi::tintButtonStyle(t.err));
    } else if (!message.isEmpty()) {
        apply_stripe(t.err, true);
        lamp_->setPixmap(SvgIcon::status_lamp(t.err, true, 8));
        sub_lbl_->setText(message);
        sub_lbl_->setToolTip(message);
        sub_lbl_->setStyleSheet(PlexusUi::statusStyle(t.err, 10, false));
        toggle_btn_->setText("Start");
        toggle_btn_->setEnabled(true);
        toggle_btn_->setStyleSheet(PlexusUi::tintButtonStyle(t.ok));
        update_stats("", false);
    } else {
        apply_stripe(t.faint, false);
        lamp_->setPixmap(SvgIcon::status_lamp(t.ok, false, 8));
        const QString proto = dest_["protocol"].toString("RTMP").toUpper();
        const bool embedded = multistream_url_has_embedded_key(dest_["ingest_url"].toString().toUtf8().constData()) != 0;
        const bool needs_key = (proto == "RTMP" && !embedded && dest_["stream_key"].toString().isEmpty());
        const QString msg = needs_key ? "Paste stream key to start" : "Ready";
        sub_lbl_->setText(msg);
        sub_lbl_->setToolTip(msg);
        sub_lbl_->setStyleSheet(PlexusUi::mutedStyle(10));
        toggle_btn_->setText("Start");
        toggle_btn_->setEnabled(true);
        toggle_btn_->setStyleSheet(PlexusUi::tintButtonStyle(t.ok));
        update_stats("", false);
    }
}

void DestinationCard::update_stats(const QString &stats, bool degraded)
{
    const auto t = PlexusUi::tokens();
    stats_lbl_->setText(stats);
    stats_lbl_->setToolTip(stats);
    stats_lbl_->setStyleSheet(degraded ? PlexusUi::statusStyle(t.warn, 10, true) : PlexusUi::mutedStyle(10));
    stats_lbl_->setVisible(!stats.isEmpty());
    if (is_live_) {
        apply_stripe(degraded ? t.warn : t.ok, degraded);
    }
}

void DestinationCard::on_toggle()
{
    if (!controller_) return;
    if (controller_->has_output(id_)) {
        controller_->stop_destination(id_, false);
    } else {
        update_status(false, "Starting...");
        controller_->start_destination(id_);
    }
}

void DestinationCard::on_edit()
{
    const bool was_running = controller_ && controller_->has_output(id_);
    DestinationDialog dlg(dest_, window());
    if (dlg.exec() == QDialog::Accepted) {
        if (was_running && controller_) {
            controller_->stop_destination(id_, true);
            if (!dlg.saved_id().isEmpty()) {
                controller_->start_destination(dlg.saved_id().toStdString());
            }
        }
        emit changed();
    }
}
