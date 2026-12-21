#pragma once

#include <string>

struct VodTrackQuery {
    bool available = false;
    int track = 0; // 1..6 when available
    std::string reason;
};

VodTrackQuery query_obs_vod_track();
