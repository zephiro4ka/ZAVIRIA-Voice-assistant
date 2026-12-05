#pragma once
// Настройки островка, которым нужна картинка: мини-экран «где островок» и форма глазок.
// Рисуются на странице «Настройки → Поверх экрана → Островок» (отдельного окна больше нет).

#include "../ImGui/imgui.h"
#include <windows.h>

namespace IslandSettings {
    constexpr UINT kOpenPageMessage = WM_APP + 12; // окну Ани: открыть «Настройки → Поверх экрана → Островок»
    void Open();                                   // шестерёнка в островке: страница «Островок» в окне Ани
    void PlacePicker(ImDrawList* dl, float w);     // мини-экран: перетащить островок к краю и на место
    float PlacePickerHeight(float w);
    void EyeShapes(ImDrawList* dl, float w);       // шесть форм глазок в один ряд
    float EyeShapesHeight(float w);
}
