#pragma once
// Логотип ZAVIRIA: картинка лежит в ресурсах программы.

#include "../ImGui/imgui.h"

#include <string>

namespace Logo {
    void Draw(ImDrawList* dl, ImVec2 min, float size, ImU32 tint = IM_COL32_WHITE);          // главный логотип — белая плитка со знаком
    void DrawPlain(ImDrawList* dl, ImVec2 min, float size);     // знак без плитки (в центре главной)
    bool LoadCustom(const std::string& path);     // своя картинка в центре экрана
    bool HasCustom();
    void DrawCustom(ImDrawList* dl, ImVec2 center, float size);
    void DrawTinted(ImDrawList* dl, ImVec2 center, float size, ImU32 color); // крупно и в любом цвете
    void DrawTintedQuad(ImDrawList* dl, ImVec2 p1, ImVec2 p2, ImVec2 p3, ImVec2 p4, ImU32 color); // то же, но в перспективе (углы по часовой от левого верхнего)
}
