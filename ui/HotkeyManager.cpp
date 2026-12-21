#include "HotkeyManager.hpp"
#include "OutputController.hpp"
#include "SvgIcon.hpp"
#include "multistream_ffi.h"

#include <obs-module.h>
#include <util/platform.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>

namespace {
constexpr const char *kGlobalStartKey = "obs_multistream.start_all";
constexpr const char *kGlobalStopKey = "obs_multistream.stop_all";
} // namespace

HotkeyManager::HotkeyManager(OutputController *controller)
    : controller_(controller)
{}

HotkeyManager::~HotkeyManager()
{
    unregister_all();
}

std::string HotkeyManager::config_path() const
{
    char *dir = obs_module_config_path("");
    std::string path = dir ? dir : "";
    bfree(dir);
    return path + "hotkeys.json";
}

void HotkeyManager::unregister_all()
{
    for (Binding *b : bindings_) {
        if (b->pair_id != OBS_INVALID_HOTKEY_PAIR_ID) {
            obs_hotkey_pair_unregister(b->pair_id);
        }
        delete b;
    }
    bindings_.clear();
}

bool HotkeyManager::on_start(void *data, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed)
{
    if (!pressed) return false;
    auto *b = static_cast<Binding *>(data);
    if (!b || !b->self || !b->self->controller_) return false;
    OutputController *ctrl = b->self->controller_;
    const std::string id = b->id;
    QMetaObject::invokeMethod(ctrl, [ctrl, id] {
        if (id.empty()) ctrl->start_all();
        else ctrl->start_destination(id);
    }, Qt::QueuedConnection);
    return true;
}

bool HotkeyManager::on_stop(void *data, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed)
{
    if (!pressed) return false;
    auto *b = static_cast<Binding *>(data);
    if (!b || !b->self || !b->self->controller_) return false;
    OutputController *ctrl = b->self->controller_;
    const std::string id = b->id;
    QMetaObject::invokeMethod(ctrl, [ctrl, id] {
        if (id.empty()) ctrl->stop_all();
        else ctrl->stop_destination(id, false);
    }, Qt::QueuedConnection);
    return true;
}

void HotkeyManager::reload()
{
    if (!bindings_.empty()) save();
    unregister_all();

    obs_data_t *saved = obs_data_create_from_json_file(config_path().c_str());

    auto reg = [&](const std::string &id, const std::string &s_key, const std::string &s_lbl,
                   const std::string &t_key, const std::string &t_lbl) {
        auto *b = new Binding{this, id, OBS_INVALID_HOTKEY_PAIR_ID};
        b->pair_id = obs_hotkey_pair_register_frontend(
            s_key.c_str(), s_lbl.c_str(),
            t_key.c_str(), t_lbl.c_str(),
            on_start, on_stop, b, b);
        if (b->pair_id == OBS_INVALID_HOTKEY_PAIR_ID) {
            delete b;
            return;
        }
        if (saved) {
            if (obs_data_t *entry = obs_data_get_obj(saved, s_key.c_str())) {
                obs_data_array_t *a0 = obs_data_get_array(entry, "start");
                obs_data_array_t *a1 = obs_data_get_array(entry, "stop");
                obs_hotkey_pair_load(b->pair_id, a0, a1);
                if (a0) obs_data_array_release(a0);
                if (a1) obs_data_array_release(a1);
                obs_data_release(entry);
            }
        }
        bindings_.push_back(b);
    };

    reg("", kGlobalStartKey, "Multistream: Start all extra outputs",
        kGlobalStopKey, "Multistream: Stop all extra outputs");

    const QJsonObject root = QJsonDocument::fromJson(
        SvgIcon::take_str(multistream_config_get_json()).toUtf8()).object();
    for (const auto &v : root["destinations"].toArray()) {
        const QJsonObject d = v.toObject();
        const std::string id = d["id"].toString().toStdString();
        const std::string lbl = d["display_name"].toString("Output").toStdString();
        reg(id,
            "obs_multistream.start." + id, "Multistream: Start " + lbl,
            "obs_multistream.stop." + id, "Multistream: Stop " + lbl);
    }
    if (saved) obs_data_release(saved);
}

void HotkeyManager::save() const
{
    obs_data_t *root = obs_data_create();
    for (const Binding *b : bindings_) {
        if (b->pair_id == OBS_INVALID_HOTKEY_PAIR_ID) continue;
        obs_data_array_t *a0 = nullptr;
        obs_data_array_t *a1 = nullptr;
        obs_hotkey_pair_save(b->pair_id, &a0, &a1);
        obs_data_t *entry = obs_data_create();
        if (a0) obs_data_set_array(entry, "start", a0);
        if (a1) obs_data_set_array(entry, "stop", a1);
        const std::string key = b->id.empty() ? kGlobalStartKey : ("obs_multistream.start." + b->id);
        obs_data_set_obj(root, key.c_str(), entry);
        obs_data_release(entry);
        if (a0) obs_data_array_release(a0);
        if (a1) obs_data_array_release(a1);
    }
    if (char *dir = obs_module_config_path("")) {
        os_mkdirs(dir);
        bfree(dir);
    }
    obs_data_save_json_safe(root, config_path().c_str(), "tmp", "bak");
    obs_data_release(root);
}
