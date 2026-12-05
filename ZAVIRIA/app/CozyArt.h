#pragma once
// Кто в центре главной: персонажи «Уюта», логотип или своя картинка (каракули-фоны удалены вместе со старыми фонами).

#include "../ImGui/imgui.h"

#include <string>

namespace CozyArt {
    // Кто живёт в центре экрана
    constexpr int kMascots = 8, kMascotLogo = 6, kMascotCustom = 7;
    const char* MascotName(int index);
    int Mascot();
    void SetMascot(int index);
    void PickCustom();                        // открыть выбор файла
    bool TakePicked(const std::string& path); // файл выбран для персонажа?
    void Orb(ImDrawList* dl, ImVec2 center, float radius, float time);
}
