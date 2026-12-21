#pragma once

#include <obs.h>

#include <string>
#include <vector>

class OutputController;

class HotkeyManager {
public:
    explicit HotkeyManager(OutputController *controller);
    ~HotkeyManager();

    void reload();
    void save() const;

private:
    struct Binding {
        HotkeyManager *self = nullptr;
        std::string id; // empty = global start/stop all
        obs_hotkey_pair_id pair_id = OBS_INVALID_HOTKEY_PAIR_ID;
    };

    static bool on_start(void *data, obs_hotkey_pair_id id, obs_hotkey_t *hk, bool pressed);
    static bool on_stop(void *data, obs_hotkey_pair_id id, obs_hotkey_t *hk, bool pressed);

    void unregister_all();
    std::string config_path() const;

    OutputController *controller_ = nullptr;
    std::vector<Binding *> bindings_;
};
