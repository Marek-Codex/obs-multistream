#include "VodTrack.hpp"

#include <obs-frontend-api.h>
#include <obs.h>
#include <util/config-file.h>
#include <util/dstr.h>

#include <cstring>

namespace {

bool service_supports_vod_track(const char *name)
{
    return name && *name && astrcmpi(name, "Twitch") == 0;
}

} // namespace

VodTrackQuery query_obs_vod_track()
{
    VodTrackQuery info;

    config_t *profile = obs_frontend_get_profile_config();
    if (!profile) {
        info.reason = "OBS profile settings are unavailable.";
        return info;
    }

    // Borrowed pointer owned by OBS frontend — NEVER call obs_service_release() on it!
    obs_service_t *service = obs_frontend_get_streaming_service();
    if (!service) {
        info.reason = "No streaming service is configured in OBS.";
        return info;
    }

    const char *service_id = obs_service_get_id(service);
    const bool custom_server = service_id && std::strcmp(service_id, "rtmp_custom") == 0;

    if (custom_server) {
        config_t *user = obs_frontend_get_user_config();
        if (!user || !config_get_bool(user, "General", "EnableCustomServerVodTrack")) {
            info.reason = "Custom servers need \"Enable VOD track for custom servers\" enabled in OBS Advanced settings.";
            return info;
        }
    } else {
        obs_data_t *settings = obs_service_get_settings(service);
        const char *name = settings ? obs_data_get_string(settings, "service") : "";
        const bool supported = service_supports_vod_track(name);
        const std::string service_name = name ? name : "";
        if (settings) obs_data_release(settings);
        if (!supported) {
            info.reason = service_name.empty()
                ? "Your main OBS streaming service does not expose a VOD track."
                : "\"" + service_name + "\" has no VOD track — only Twitch (or custom VOD opt-in) does.";
            return info;
        }
    }

    const char *mode = config_get_string(profile, "Output", "Mode");
    const bool advanced = mode && std::strcmp(mode, "Advanced") == 0;

    if (advanced) {
        if (!config_get_bool(profile, "AdvOut", "VodTrackEnabled")) {
            info.reason = "Twitch VOD track is disabled in OBS Settings → Output.";
            return info;
        }
        const int idx = static_cast<int>(config_get_int(profile, "AdvOut", "VodTrackIndex"));
        if (idx < 1 || idx > 6) {
            info.reason = "OBS reports an invalid VOD track index.";
            return info;
        }
        info.available = true;
        info.track = idx;
        return info;
    }

    if (!custom_server && !config_get_bool(profile, "SimpleOutput", "UseAdvanced")) {
        info.reason = "Simple output mode requires Advanced encoder settings for the VOD track.";
        return info;
    }
    if (!config_get_bool(profile, "SimpleOutput", "VodTrackEnabled")) {
        info.reason = "Twitch VOD track is disabled in OBS Settings → Output.";
        return info;
    }

    info.available = true;
    info.track = 2;
    return info;
}
