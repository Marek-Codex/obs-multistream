#include "MultistreamDock.hpp"
#include "DestinationCard.hpp"
#include "DestinationDialog.hpp"
#include "HotkeyManager.hpp"
#include "OutputController.hpp"
#include "PlexusUi.hpp"
#include "SvgIcon.hpp"
#include "multistream_ffi.h"

#include <obs-frontend-api.h>

#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QMessageBox>
#include <QSaveFile>
#include <QScrollArea>
#include <QSizePolicy>
#include <QToolButton>

MultistreamDock::MultistreamDock(OutputController *controller, HotkeyManager *hotkeys, QWidget *parent)
    : QWidget(parent), controller_(controller), hotkeys_(hotkeys)
{
    platforms_ = QJsonDocument::fromJson(SvgIcon::take_str(multistream_get_platforms_json()).toUtf8()).array();
    build_ui();
    refresh_destinations();

    connect(controller_, &OutputController::status_changed, this,
            [this](const QString &id, bool live, const QString &msg) {
                for (auto *c : cards_) {
                    if (QString::fromStdString(c->id()) == id) c->update_status(live, msg);
                }
                update_buttons();
            });
    connect(controller_, &OutputController::stats_changed, this,
            [this](const QString &id, const QString &stats, bool degraded) {
                for (auto *c : cards_) {
                    if (QString::fromStdString(c->id()) == id) c->update_stats(stats, degraded);
                }
            });
    connect(controller_, &OutputController::aggregate_stats_changed, this,
            [this](int live, double kbps, bool degraded) {
                last_live_ = live;
                last_kbps_ = kbps;
                last_degraded_ = degraded;
                update_summary_label(live, kbps, degraded);
            });
    connect(controller_, &OutputController::bandwidth_test_changed, this,
            [this](bool active) { bw_banner_->setVisible(active); });
}

void MultistreamDock::build_ui()
{
    const auto t = PlexusUi::tokens();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    // Compact summary & action toolbar (no duplicate dock title)
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(6);

    summary_lbl_ = new QLabel(this);
    summary_lbl_->setMinimumWidth(0);
    summary_lbl_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    summary_lbl_->setStyleSheet(PlexusUi::mutedStyle(11));
    bar->addWidget(summary_lbl_, 1);

    auto *add_btn = new QPushButton("Add", this);
    add_btn->setIcon(SvgIcon::ui_icon("plus", 11, t.text));
    add_btn->setIconSize(QSize(11, 11));
    add_btn->setFixedHeight(24);
    add_btn->setToolTip("Add a stream destination");
    add_btn->setStyleSheet(PlexusUi::compactActionButtonStyle());
    connect(add_btn, &QPushButton::clicked, this, &MultistreamDock::on_add);
    bar->addWidget(add_btn);

    auto *more_btn = new QToolButton(this);
    more_btn->setIcon(SvgIcon::ui_icon("more", 14, t.muted));
    more_btn->setIconSize(QSize(14, 14));
    more_btn->setFixedSize(24, 24);
    more_btn->setAutoRaise(true);
    more_btn->setPopupMode(QToolButton::InstantPopup);
    more_btn->setToolTip("More options");
    more_btn->setStyleSheet(PlexusUi::toolButtonStyle());
    auto *menu = new QMenu(more_btn);
    menu->setToolTipsVisible(true);

    auto *exp_full = menu->addAction("Export destinations (with keys)...");
    exp_full->setToolTip("Includes stream keys, passwords, and SRT passphrases — keep private.");
    connect(exp_full, &QAction::triggered, this, [this] { on_export(false); });

    auto *exp_clean = menu->addAction("Export shareable template (no keys)...");
    exp_clean->setToolTip("Strips stream keys, passwords, and SRT passphrases so you can share safely.");
    connect(exp_clean, &QAction::triggered, this, [this] { on_export(true); });

    auto *imp_act = menu->addAction("Import destinations...");
    imp_act->setToolTip("Supports OBS Multistream and legacy JSON exports.");
    connect(imp_act, &QAction::triggered, this, &MultistreamDock::on_import);

    menu->addSeparator();
    auto *about_act = menu->addAction("About OBS Multistream");
    connect(about_act, &QAction::triggered, this, &MultistreamDock::on_about);
    more_btn->setMenu(menu);
    bar->addWidget(more_btn);
    root->addLayout(bar);

    // Bandwidth test warning
    bw_banner_ = new QLabel("OBS bandwidth test detected — extra outputs are paused.", this);
    bw_banner_->setWordWrap(true);
    bw_banner_->setStyleSheet(QString(
        "font-size: 11px; padding: 6px 8px; border-radius: 5px; border: 1px solid %1; color: %2; background: %3;")
        .arg(PlexusUi::rgba(t.warn, 120), PlexusUi::css(t.warn), PlexusUi::rgba(t.warn, 36)));
    bw_banner_->setVisible(false);
    root->addWidget(bw_banner_);

    // Config warning banner (backup recovery / corruption write-lock)
    cfg_banner_ = new QLabel(this);
    cfg_banner_->setWordWrap(true);
    cfg_banner_->setStyleSheet(QString(
        "font-size: 11px; padding: 6px 8px; border-radius: 5px; border: 1px solid %1; color: %2; background: %3;")
        .arg(PlexusUi::rgba(t.err, 120), PlexusUi::css(t.err), PlexusUi::rgba(t.err, 34)));
    cfg_banner_->setVisible(false);
    root->addWidget(cfg_banner_);

    // Stacked empty state vs scrollable destination card list
    stack_ = new QStackedWidget(this);

    auto *empty_page = new QWidget(stack_);
    empty_page->setObjectName("msEmptyPage");
    empty_page->setStyleSheet("#msEmptyPage { background: transparent; }");
    auto *el = new QVBoxLayout(empty_page);
    el->setContentsMargins(12, 16, 12, 16);
    el->setSpacing(8);
    el->addStretch();

    auto *empty_icon = new QLabel(empty_page);
    empty_icon->setPixmap(SvgIcon::ui_icon("broadcast", 36, t.faint).pixmap(36, 36));
    empty_icon->setAlignment(Qt::AlignCenter);
    empty_icon->setStyleSheet("background: transparent; border: none;");

    auto *empty_title = new QLabel("No stream destinations yet", empty_page);
    empty_title->setAlignment(Qt::AlignCenter);
    empty_title->setStyleSheet(QString("font-size: 12px; font-weight: 600; color: %1; background: transparent; border: none;")
        .arg(PlexusUi::css(t.text)));

    auto *empty_sub = new QLabel("Piggybacks on OBS's main encoder for zero extra GPU/CPU load.", empty_page);
    empty_sub->setAlignment(Qt::AlignCenter);
    empty_sub->setWordWrap(true);
    empty_sub->setStyleSheet(PlexusUi::mutedStyle(10));

    auto *empty_add = new QPushButton("Add Destination", empty_page);
    empty_add->setIcon(SvgIcon::ui_icon("plus", 12, t.onAccent));
    empty_add->setIconSize(QSize(12, 12));
    empty_add->setFixedHeight(28);
    empty_add->setStyleSheet(PlexusUi::accentButtonStyle());
    connect(empty_add, &QPushButton::clicked, this, &MultistreamDock::on_add);

    el->addWidget(empty_icon);
    el->addWidget(empty_title);
    el->addWidget(empty_sub);
    el->addSpacing(4);
    el->addWidget(empty_add, 0, Qt::AlignCenter);
    el->addStretch();
    stack_->addWidget(empty_page);

    auto *scroll = new QScrollArea(stack_);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet("QScrollArea { background: transparent; border: none; }");
    scroll->viewport()->setAutoFillBackground(false);
    scroll->viewport()->setObjectName("msScrollViewport");
    scroll->viewport()->setStyleSheet("#msScrollViewport { background: transparent; }");

    card_container_ = new QWidget(scroll);
    card_container_->setObjectName("msCardContainer");
    card_container_->setStyleSheet("#msCardContainer { background: transparent; }");
    card_layout_ = new QVBoxLayout(card_container_);
    card_layout_->setContentsMargins(0, 0, 2, 0);
    card_layout_->setSpacing(6);
    card_layout_->addStretch();
    scroll->setWidget(card_container_);
    stack_->addWidget(scroll);

    root->addWidget(stack_, 1);

    // Subtle hairline separator above footer
    auto *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFixedHeight(1);
    line->setStyleSheet(QString("background: %1; border: none;").arg(PlexusUi::css(t.line)));
    root->addWidget(line);

    // Footer buttons
    auto *foot = new QHBoxLayout;
    foot->setContentsMargins(0, 0, 0, 0);
    foot->setSpacing(6);

    start_all_btn_ = new QPushButton("Start All", this);
    start_all_btn_->setIcon(SvgIcon::ui_icon("play", 11, t.ok));
    start_all_btn_->setIconSize(QSize(11, 11));
    start_all_btn_->setFixedHeight(28);
    start_all_btn_->setStyleSheet(PlexusUi::tintButtonStyle(t.ok));
    connect(start_all_btn_, &QPushButton::clicked, this, [this] { controller_->start_all(); });

    stop_all_btn_ = new QPushButton("Stop All", this);
    stop_all_btn_->setIcon(SvgIcon::ui_icon("stop", 11, t.err));
    stop_all_btn_->setIconSize(QSize(11, 11));
    stop_all_btn_->setFixedHeight(28);
    stop_all_btn_->setStyleSheet(PlexusUi::tintButtonStyle(t.err));
    connect(stop_all_btn_, &QPushButton::clicked, this, [this] { controller_->stop_all(); });

    foot->addWidget(start_all_btn_, 1);
    foot->addWidget(stop_all_btn_, 1);
    root->addLayout(foot);
}

void MultistreamDock::update_summary_label(int live_count, double total_kbps, bool any_degraded)
{
    const auto t = PlexusUi::tokens();
    if (live_count > 0) {
        const QColor col = any_degraded ? t.warn : t.ok;
        const QString mbps = total_kbps >= 100.0
            ? QString::fromUtf8(" \xc2\xb7 %1 Mbps").arg(total_kbps / 1000.0, 0, 'f', 1)
            : QString();
        summary_lbl_->setText(QString::fromUtf8("\xe2\x97\x8f %1 LIVE%2").arg(live_count).arg(mbps));
        summary_lbl_->setStyleSheet(PlexusUi::statusStyle(col, 11, true));
    } else if (dest_count_ > 0) {
        summary_lbl_->setText(QString::fromUtf8("%1 %2 \xc2\xb7 Zero-copy")
            .arg(dest_count_)
            .arg(dest_count_ == 1 ? "destination" : "destinations"));
        summary_lbl_->setStyleSheet(PlexusUi::mutedStyle(11));
    } else {
        summary_lbl_->setText("No destinations");
        summary_lbl_->setStyleSheet(PlexusUi::mutedStyle(11));
    }
}

void MultistreamDock::refresh_destinations()
{
    if (hotkeys_) hotkeys_->reload();

    for (auto *c : cards_) c->deleteLater();
    cards_.clear();

    const int n = card_layout_->count();
    QLayoutItem *stretch = n > 0 ? card_layout_->takeAt(n - 1) : nullptr;

    const QJsonObject root = SvgIcon::parse_json_obj(multistream_config_get_json());

    const bool writable = root["writable"].toBool(true);
    const QString cfg_err = root["error"].toString();
    if (!writable || !cfg_err.isEmpty()) {
        cfg_banner_->setText(cfg_err.isEmpty() ? "Config is read-only to preserve unreadable files." : cfg_err);
        cfg_banner_->setVisible(true);
    } else {
        cfg_banner_->setVisible(false);
    }

    const QJsonArray dests = root["destinations"].toArray();
    dest_count_ = dests.size();
    for (const auto &v : dests) {
        const QJsonObject d = v.toObject();
        auto *card = new DestinationCard(d, SvgIcon::find_platform(platforms_, d["platform_id"].toString()), controller_, card_container_);
        connect(card, &DestinationCard::changed, this, &MultistreamDock::refresh_destinations);
        connect(card, &DestinationCard::move_requested, this, &MultistreamDock::on_move);
        connect(card, &DestinationCard::duplicate_requested, this, &MultistreamDock::on_duplicate);
        connect(card, &DestinationCard::remove_requested, this, &MultistreamDock::on_remove);
        card_layout_->addWidget(card);
        cards_.push_back(card);
    }

    if (stretch) card_layout_->addItem(stretch);
    else card_layout_->addStretch();

    stack_->setCurrentIndex(cards_.empty() ? 0 : 1);
    update_buttons();
}

void MultistreamDock::update_buttons()
{
    if (!controller_) return;
    last_live_ = controller_->live_count();
    update_summary_label(last_live_, last_live_ > 0 ? last_kbps_ : 0.0, last_live_ > 0 && last_degraded_);

    const bool any_active = controller_->has_any_output();
    bool any_idle_enabled = false;
    const QJsonObject root = SvgIcon::parse_json_obj(multistream_config_get_json());
    for (const auto &v : root["destinations"].toArray()) {
        const QJsonObject d = v.toObject();
        const std::string id = d["id"].toString().toStdString();
        if (d["enabled"].toBool(true) && !controller_->has_output(id)) {
            any_idle_enabled = true;
            break;
        }
    }
    stop_all_btn_->setEnabled(any_active);
    start_all_btn_->setEnabled(any_idle_enabled);
}

void MultistreamDock::on_add()
{
    DestinationDialog dlg({}, window());
    if (dlg.exec() == QDialog::Accepted) refresh_destinations();
}

void MultistreamDock::on_move(const QString &id, int delta)
{
    SvgIcon::take_str(multistream_config_move(id.toUtf8().constData(), delta));
    refresh_destinations();
}

void MultistreamDock::on_duplicate(const QString &id)
{
    const QJsonObject res = SvgIcon::parse_json_obj(multistream_config_duplicate(id.toUtf8().constData()));
    if (!res["ok"].toBool()) {
        QMessageBox::warning(this, "Duplicate failed", res["error"].toString("Could not duplicate destination."));
        return;
    }
    refresh_destinations();
}

void MultistreamDock::on_remove(const QString &id)
{
    QString label = "this destination";
    const QJsonObject root = SvgIcon::parse_json_obj(multistream_config_get_json());
    for (const auto &v : root["destinations"].toArray()) {
        const QJsonObject d = v.toObject();
        if (d["id"].toString() == id) {
            label = QString("'%1'").arg(d["display_name"].toString("destination"));
            break;
        }
    }
    if (QMessageBox::question(this, "Remove destination",
                              QString("Remove %1?").arg(label)) != QMessageBox::Yes) {
        return;
    }
    if (controller_) controller_->stop_destination(id.toStdString(), true);
    const QJsonObject res = SvgIcon::parse_json_obj(multistream_config_remove(id.toUtf8().constData()));
    if (!res["ok"].toBool()) {
        QMessageBox::warning(this, "Remove failed", res["error"].toString("Could not remove destination."));
        return;
    }
    refresh_destinations();
}

void MultistreamDock::on_export(bool sanitized)
{
    const QString title = sanitized
        ? "Export shareable template (keys stripped)"
        : "Export destinations (contains stream keys)";
    const QString def_name = sanitized ? "obs-multistream-template.json" : "obs-multistream.json";
    const QString path = QFileDialog::getSaveFileName(this, title, def_name, "JSON (*.json)");
    if (path.isEmpty()) return;
    const QByteArray data = SvgIcon::take_str(
        sanitized ? multistream_config_export_sanitized_json() : multistream_config_export_json()).toUtf8();
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        QMessageBox::warning(this, "Export failed", "Could not write the export file.");
    }
}

void MultistreamDock::on_import()
{
    if (controller_ && controller_->has_any_output()) {
        QMessageBox::information(this, "Stop outputs first", "Stop all active multistream outputs before importing.");
        return;
    }
    const QString path = QFileDialog::getOpenFileName(this, "Import destinations", {}, "JSON (*.json)");
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 2 * 1024 * 1024) {
        QMessageBox::warning(this, "Import failed", "Choose a valid JSON file smaller than 2 MB.");
        return;
    }
    const QByteArray data = f.readAll();
    if (QMessageBox::question(this, "Replace destinations?",
                              "Importing replaces your current destination list. Continue?") != QMessageBox::Yes) {
        return;
    }
    const QJsonObject res = SvgIcon::parse_json_obj(multistream_config_import_json(data.constData()));
    if (!res["ok"].toBool()) {
        QMessageBox::warning(this, "Import failed", res["error"].toString("Invalid export file."));
        return;
    }
    refresh_destinations();
}

void MultistreamDock::on_about()
{
    const auto t = PlexusUi::tokens();
    auto *dlg = new QDialog(static_cast<QWidget *>(obs_frontend_get_main_window()));
    dlg->setWindowTitle("About OBS Multistream");
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setFixedWidth(440);

    auto *outer = new QVBoxLayout(dlg);
    outer->setContentsMargins(16, 14, 16, 14);
    outer->setSpacing(10);

    auto *card = new QFrame(dlg);
    card->setObjectName("msAboutCard");
    card->setFrameShape(QFrame::NoFrame);
    card->setAttribute(Qt::WA_StyledBackground, true);
    card->setStyleSheet(PlexusUi::cardFrameStyle("msAboutCard"));
    auto *lay = new QVBoxLayout(card);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);

    auto *head = new QHBoxLayout;
    auto *ttl = new QLabel("OBS Multistream", card);
    ttl->setStyleSheet(QString("font-size: 16px; font-weight: 700; color: %1; background: transparent; border: none;")
                           .arg(PlexusUi::css(t.accent)));
    auto *pill = new QLabel(QString::fromUtf8("v1.0.2 \xc2\xb7 Plexus Forge"), card);
    pill->setStyleSheet(PlexusUi::pillStyle(t.accent));
    head->addWidget(ttl);
    head->addStretch();
    head->addWidget(pill);
    lay->addLayout(head);

    auto *body = new QLabel(
        "Zero-copy multistreaming for OBS Studio 33+ across 36 platforms over RTMP/RTMPS, WebRTC (WHIP), SRT, and RIST.<br><br>"
        "Shares OBS's main stream encoder (or recording encoder) by default for zero extra encoding cost, "
        "automatically falls back to GPU H.264 when a platform needs it, follows Twitch's VOD track, "
        "mirrors Auto-Reconnect &amp; Stream Delay, and pools identical dedicated encodes.<br><br>"
        "<b>Built by MarekCodex (Plexus Forge) for the Codex Plexus community</b><br>"
        "<a href=\"https://marekcodex.tv\">marekcodex.tv</a> &middot; "
        "<a href=\"https://twitch.tv/marekcodex\">Twitch</a> &middot; "
        "<a href=\"https://ko-fi.com/marekcodex\">Ko-fi</a> &middot; "
        "<a href=\"https://github.com/Marek-Codex\">GitHub</a>",
        card);
    body->setWordWrap(true);
    body->setOpenExternalLinks(true);
    body->setStyleSheet("background: transparent; border: none;");
    lay->addWidget(body);

    auto *close_btn = new QPushButton("Close", dlg);
    close_btn->setFixedHeight(28);
    close_btn->setStyleSheet(PlexusUi::accentButtonStyle());
    connect(close_btn, &QPushButton::clicked, dlg, &QDialog::accept);
    outer->addWidget(card);
    outer->addWidget(close_btn, 0, Qt::AlignRight);
    dlg->exec();
}
