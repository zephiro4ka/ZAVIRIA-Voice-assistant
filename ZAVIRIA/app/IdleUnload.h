#pragma once
// Сколько минут простоя держать тяжёлые части (нейросеть, голос, распознавание, перевод) в памяти. 0 — не выгружать.
// Одна настройка на всех: «Освобождать память» (ai/idle_minutes). В режиме экономии — минута.
#include "EcoMode.h"
#include "Settings.h"
#include <cstdlib>

namespace IdleUnload {
    inline int Minutes() { return EcoMode::Active() ? 1 : std::atoi(Config::Value("ai", "idle_minutes", "5").c_str()); }
    inline bool Expired(long long idleMs) { const int m = Minutes(); return m > 0 && idleMs >= static_cast<long long>(m) * 60000; }
}
