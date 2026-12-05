#pragma once
// Волна громкости трека: пока песня играет, запоминаем, насколько громко было в каждом её месте
// (по настоящему звуку из колонок, AudioBands). Заранее весь трек плеер не отдаёт — поэтому
// у ещё не сыгранных мест высоты нет (-1), их рисуют ровными, а не выдумывают.

#include "MediaNow.h"

#include <string>

namespace TrackWave {
    constexpr int kSlots = 48;
    std::string Key(const MediaNow::Track& t);
    void Feed(const MediaNow::Track& t, double position, float level); // level 0…1
    void Levels(const MediaNow::Track& t, float out[kSlots]);           // -1 — место ещё не звучало
}
