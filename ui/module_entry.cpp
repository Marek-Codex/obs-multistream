#include "HotkeyManager.hpp"
#include "MultistreamDock.hpp"
#include "OutputController.hpp"
#include "SvgIcon.hpp"
#include "multistream_ffi.h"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/platform.h>

#include <QAction>
#include <QDockWidget>
#include <QMainWindow>

#include <string>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-multistream", "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
    return obs_module_text("PluginDescription");
}

namespace {

OutputController *g_controller = nullptr;
HotkeyManager *g_hotkeys = nullptr;
MultistreamDock *g_dock = nullptr;
QDockWidget *g_dock_wrapper = nullptr;

std::string config_file_path()
{
    char *dir = obs_module_config_path("");
    std::string p = dir ? dir : "";
    bfree(dir);
    return p + "config.json";
}

void show_dock()
{
    if (g_dock_wrapper) {
        g_dock_wrapper->show();
        g_dock_wrapper->raise();
    }
}

void on_frontend_event(obs_frontend_event event, void *)
{
    switch (event) {
    case OBS_FRONTEND_EVENT_FINISHED_LOADING: {
        g_dock = new MultistreamDock(g_controller, g_hotkeys, nullptr);
        obs_frontend_add_dock_by_id("obs-multistream-dock", obs_module_text("DockTitle"), g_dock);
        if (auto *mw = static_cast<QMainWindow *>(obs_frontend_get_main_window())) {
            g_dock_wrapper = mw->findChild<QDockWidget *>("obs-multistream-dock");
        }
        if (auto *act = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction(obs_module_text("ToolsMenuItem")))) {
            QObject::connect(act, &QAction::triggered, show_dock);
        }
        break;
    }
    case OBS_FRONTEND_EVENT_STREAMING_STARTING:
        if (g_controller) g_controller->on_main_stream_starting();
        break;
    case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
        if (g_controller) g_controller->on_main_stream_stopped();
        break;
    case OBS_FRONTEND_EVENT_RECORDING_STOPPED:
        if (g_controller) g_controller->on_recording_stopped();
        break;
    case OBS_FRONTEND_EVENT_PROFILE_CHANGED:
        if (g_controller) g_controller->stop_all();
        SvgIcon::take_str(multistream_config_load(config_file_path().c_str()));
        if (g_dock) g_dock->refresh_destinations();
        break;
    case OBS_FRONTEND_EVENT_EXIT:
        if (g_controller) g_controller->stop_all();
        g_dock_wrapper = nullptr;
        g_dock = nullptr;
        break;
    default:
        break;
    }
}

} // namespace

bool obs_module_load(void)
{
    if (char *dir = obs_module_config_path("")) {
        os_mkdirs(dir);
        bfree(dir);
    }
    SvgIcon::take_str(multistream_config_load(config_file_path().c_str()));

    g_controller = new OutputController();
    g_hotkeys = new HotkeyManager(g_controller);
    g_hotkeys->reload();

    obs_frontend_add_event_callback(on_frontend_event, nullptr);
    blog(LOG_INFO, "[obs-multistream] Loaded v1.0.1 (Plexus Forge)");
    return true;
}

void obs_module_unload(void)
{
    obs_frontend_remove_event_callback(on_frontend_event, nullptr);
    SvgIcon::take_str(multistream_config_save());
    if (g_hotkeys) {
        g_hotkeys->save();
        delete g_hotkeys;
        g_hotkeys = nullptr;
    }
    delete g_controller;
    g_controller = nullptr;
    g_dock_wrapper = nullptr;
    g_dock = nullptr;
    blog(LOG_INFO, "[obs-multistream] Unloaded.");
}
