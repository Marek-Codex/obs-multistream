#pragma once

#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <vector>

class DestinationCard;
class HotkeyManager;
class OutputController;

class MultistreamDock : public QWidget {
    Q_OBJECT
public:
    MultistreamDock(OutputController *controller, HotkeyManager *hotkeys, QWidget *parent = nullptr);

    void refresh_destinations();

private:
    void build_ui();
    void update_buttons();
    void update_summary_label(int live_count, double total_kbps, bool any_degraded);
    void on_add();
    void on_export(bool sanitized);
    void on_import();
    void on_about();
    void on_move(const QString &id, int delta);
    void on_duplicate(const QString &id);
    void on_remove(const QString &id);

    OutputController *controller_ = nullptr;
    HotkeyManager *hotkeys_ = nullptr;
    QJsonArray platforms_;

    QLabel *summary_lbl_ = nullptr;
    QLabel *bw_banner_ = nullptr;
    QLabel *cfg_banner_ = nullptr;
    QStackedWidget *stack_ = nullptr;
    QWidget *card_container_ = nullptr;
    QVBoxLayout *card_layout_ = nullptr;
    QPushButton *start_all_btn_ = nullptr;
    QPushButton *stop_all_btn_ = nullptr;
    std::vector<DestinationCard *> cards_;
    int dest_count_ = 0;
    int last_live_ = 0;
    double last_kbps_ = 0.0;
    bool last_degraded_ = false;
};
