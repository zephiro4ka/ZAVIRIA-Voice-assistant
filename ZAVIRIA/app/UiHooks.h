#pragma once
// Что ядро просит у интерфейса. Раньше это были функции страниц ImGui;
// теперь их реализует интерфейс на Qt (qt/LegacyHooks.cpp). Без ImGui и без Qt в объявлениях.

#include <optional>
#include <string>
#include <vector>

#include "Scenarios.h"

namespace HomeLayout {
    const std::vector<std::string>& Ids();
    void Reload();
}
namespace ProcessesPage { bool IsOpen(); }
namespace ScenariosPage { void Add(const Scenarios::Scenario& scenario); }
namespace SettingsPage {
    struct Found { std::string section, title; };
    std::optional<Found> Reveal(const std::string& question, bool askAi = true);
}
namespace IslandSettings { void Open(); }
namespace Overlay { void Reload(); }
