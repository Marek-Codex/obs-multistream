#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>

#include <obs-data.h>

class DestinationDialog : public QDialog {
    Q_OBJECT
public:
    // Pass empty `existing` to add a new destination; pass a saved JSON object to edit.
    explicit DestinationDialog(const QJsonObject &existing = {}, QWidget *parent = nullptr);
    ~DestinationDialog() override;

    QString saved_id() const { return saved_id_; }

private:
    void build_ui();
    void load_platforms();
    void filter_platforms();
    void load_existing();
    void apply_platform_selection();
    void apply_edit_platform(const QString &new_id);
    void update_protocol_ui();
    void update_srt_fields_from_url();
    void update_mode_ui();
    void update_preflight();
    void rebuild_encoders(const QString &saved_id);
    void rebuild_encoder_props(const QString &enc_id);
    void clear_encoder_props();
    void set_group_expanded(QGroupBox *grp, QWidget *content, bool expanded);
    void on_save();
    void on_remove();

    QJsonObject existing_;
    bool is_edit_ = false;
    QString platform_id_;
    QString saved_id_;
    QJsonArray platforms_;

    // Add-mode picker
    QLineEdit *search_edit_ = nullptr;
    QComboBox *category_combo_ = nullptr;
    QListWidget *platform_list_ = nullptr;

    // Edit-mode platform bar
    QLabel *edit_tile_ = nullptr;
    QComboBox *edit_platform_combo_ = nullptr;

    QLabel *hint_label_ = nullptr;
    QLabel *preflight_lbl_ = nullptr;

    // Main form
    QFormLayout *main_form_ = nullptr;
    QLineEdit *name_edit_ = nullptr;
    QComboBox *protocol_combo_ = nullptr;
    QLineEdit *url_edit_ = nullptr;
    QWidget *key_row_ = nullptr;
    QLineEdit *key_edit_ = nullptr;
    QPushButton *key_eye_btn_ = nullptr;
    QPushButton *key_help_btn_ = nullptr;
    QComboBox *audio_track_combo_ = nullptr;
    QCheckBox *auto_start_chk_ = nullptr;
    QCheckBox *sync_stop_chk_ = nullptr;

    // Connection / SRT / delay options
    QGroupBox *conn_group_ = nullptr;
    QWidget *conn_content_ = nullptr;
    QFormLayout *conn_form_ = nullptr;
    QSpinBox *start_delay_spin_ = nullptr;
    QLineEdit *auth_user_edit_ = nullptr;
    QLineEdit *auth_pass_edit_ = nullptr;
    QLineEdit *srt_stream_id_edit_ = nullptr;
    QLineEdit *srt_passphrase_edit_ = nullptr;
    QSpinBox *srt_latency_spin_ = nullptr;
    QComboBox *srt_mode_combo_ = nullptr;
    QLabel *conn_hint_ = nullptr;
    bool srt_dirty_ = false;
    bool srt_loading_ = false;

    // Output overrides
    QGroupBox *ovr_group_ = nullptr;
    QWidget *ovr_content_ = nullptr;
    QComboBox *scene_combo_ = nullptr;
    QComboBox *video_mode_combo_ = nullptr;
    QSpinBox *bitrate_spin_ = nullptr;
    QComboBox *res_combo_ = nullptr;
    QComboBox *fps_combo_ = nullptr;
    QComboBox *audio_bitrate_combo_ = nullptr;
    QComboBox *encoder_combo_ = nullptr;
    QCheckBox *show_props_chk_ = nullptr;
    QScrollArea *props_scroll_ = nullptr;
    QWidget *props_widget_ = nullptr;
    QFormLayout *props_layout_ = nullptr;
    obs_data_t *encoder_data_ = nullptr;
};
