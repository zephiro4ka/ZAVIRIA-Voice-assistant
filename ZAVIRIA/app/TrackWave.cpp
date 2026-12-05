#include "TrackWave.h"

#include <algorithm>
#include <array>
#include <deque>
#include <mutex>
#include <utility>

namespace {
    std::mutex g_mutex;
    std::deque<std::pair<std::string, std::array<float, TrackWave::kSlots>>> g_tracks; // последние 20 песен
}

std::string TrackWave::Key(const MediaNow::Track& t) { return t.app + "\n" + t.artist + "\n" + t.title; }

void TrackWave::Feed(const MediaNow::Track& t, double position, float level) {
    if (!t.present || t.duration <= 1 || position < 0) return;
    const int slot = std::clamp(static_cast<int>(position / t.duration * kSlots), 0, kSlots - 1);
    const std::string key = Key(t);
    std::lock_guard lock(g_mutex);
    auto it = std::find_if(g_tracks.begin(), g_tracks.end(), [&](const auto& e) { return e.first == key; });
    if (it == g_tracks.end()) {
        std::array<float, kSlots> fresh;
        fresh.fill(-1.0f);
        g_tracks.emplace_back(key, fresh);
        if (g_tracks.size() > 20) g_tracks.pop_front();
        it = std::prev(g_tracks.end());
    }
    float& v = it->second[slot];
    v = v < 0 ? level : v * 0.9f + level * 0.1f; // среднее за время, пока звучит это место
}

void TrackWave::Levels(const MediaNow::Track& t, float out[kSlots]) {
    std::fill(out, out + kSlots, -1.0f);
    const std::string key = Key(t);
    std::lock_guard lock(g_mutex);
    for (const auto& e : g_tracks)
        if (e.first == key) { std::copy(e.second.begin(), e.second.end(), out); return; }
}
