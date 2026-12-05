#pragma once

#include "Weather.h"
// Погода слева от сферы.
//   Маленькая карточка: сейчас + 4 часа (час назад, сейчас, через час, через два).
//   Навёл мышь — плавно раскрывается: восход и закат, совет, ветер, влажность, осадки, лента часов и дни.

#include "../ImGui/imgui.h"

namespace WeatherWidget {
    // left/centerY — куда прижать карточку; top/bottom — свободная полоса по высоте; hover — можно ли раскрываться
    void Draw(ImDrawList* dl, float left, float centerY, float top, float bottom, bool hover, float dt);
    // значок неба (солнце, тучи, дождь, снег…): c — середина, s — размер, a — прозрачность; для плиток главной
    void SkyIcon(ImDrawList* dl, Weather::Sky sky, bool night, ImVec2 c, float s, float a);
    void ForceOpen(bool open, float maxBottom = 0); // раскрыть полностью, даже если мышь не над карточкой (наведена таблетка «погода»); maxBottom — нижняя граница
    float MiniWidth();
    void Bounds(ImVec2& min, ImVec2& max); // где карточка нарисована в последнем кадре
    void FullBounds(ImVec2& min, ImVec2& max); // весь прямоугольник, и раскрытый
}
