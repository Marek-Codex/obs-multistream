#pragma once

#include <QCheckBox>
#include <QFrame>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QString>

#include <string>

class OutputController;

class DestinationCard : public QFrame {
    Q_OBJECT
public:
    DestinationCard(const QJsonObject &dest, const QJsonObject &platform,
                    OutputController *controller, QWidget *parent = nullptr);

    const std::string &id() const { return id_; }
    void update_status(bool live, const QString &message);
    void update_stats(const QString &stats, bool degraded);

signals:
    void changed();
    void move_requested(const QString &id, int delta);
    void duplicate_requested(const QString &id);
    void remove_requested(const QString &id);

protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    void build_ui();
    void populate_menu(QMenu *menu);
    void apply_stripe(const QColor &stripe, bool highlight = false);
    void on_toggle();
    void on_edit();

    QJsonObject dest_;
    QJsonObject platform_;
    std::string id_;
    OutputController *controller_ = nullptr;

    QCheckBox *enabled_chk_ = nullptr;
    QLabel *lamp_ = nullptr;
    QLabel *name_lbl_ = nullptr;
    QLabel *sub_lbl_ = nullptr;
    QLabel *stats_lbl_ = nullptr;
    QPushButton *toggle_btn_ = nullptr;
    QString last_card_qss_;
    bool is_live_ = false;
};
