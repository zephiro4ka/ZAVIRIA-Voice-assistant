#define NOMINMAX
#include "IslandSettings.h"

#include "Lang.h"
#include "Notch.h"
#include "Settings.h"
#include "Theme.h"
#include "Widgets.h"
#include "../ImGui/imgui.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <windows.h>

using Theme::Px;

namespace {
    // настройку записали — островок перечитывает её сразу (тот же процесс, что и окно Ани)
    void Set(const char* key, const std::string& value) { Config::SetValue("overlay", key, value); Config::ForgetSection("overlay"); Notch::Reload(); }
    std::string Get(const char* key, const char* def) { return Config::Value("overlay", key, def); }
}

void IslandSettings::Open() {
    if (const HWND main = FindWindowW(L"ZaviriaWindow", nullptr)) PostMessageW(main, kOpenPageMessage, 0, 0);
}

float IslandSettings::PlacePickerHeight(float w) {
    MONITORINFO info{ sizeof(info) };
    GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &info);
    const float aspect = static_cast<float>(info.rcMonitor.right - info.rcMonitor.left) / std::max(1.0f, static_cast<float>(info.rcMonitor.bottom - info.rcMonitor.top));
    return std::min(w - Px(20), Px(360)) / aspect + Px(42);
}

float IslandSettings::EyeShapesHeight(float w) { return std::min(Px(78), (w - Px(10) * 5) / 6.0f) * 0.62f + Px(10) + Px(18) + Px(6); }

void IslandSettings::PlacePicker(ImDrawList* dl, float w) {
    MONITORINFO info{ sizeof(info) };
    GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &info);
    const float aspect = static_cast<float>(info.rcMonitor.right - info.rcMonitor.left) / std::max(1.0f, static_cast<float>(info.rcMonitor.bottom - info.rcMonitor.top));
    const float sw = std::min(w - Px(20), Px(360)), sh = sw / aspect;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const ImVec2 a(start.x + (w - sw) * 0.5f, start.y + Px(10)), b(a.x + sw, a.y + sh);
    dl->AddRectFilled(ImVec2(a.x - Px(7), a.y - Px(7)), ImVec2(b.x + Px(7), b.y + Px(7)), Theme::Overlay(26), Px(12));
    dl->AddRectFilledMultiColor(a, b, Theme::Background(0).WithAlpha(1.0f), Theme::Background(0).Mix(Theme::Accent(), 0.12f).WithAlpha(1.0f),
        Theme::Background(1).WithAlpha(1.0f), Theme::Background(1).WithAlpha(1.0f));
    dl->AddRectFilled(ImVec2((a.x + b.x) * 0.5f - Px(24), b.y + Px(7)), ImVec2((a.x + b.x) * 0.5f + Px(24), b.y + Px(24)), Theme::Overlay(20));
    dl->AddRectFilled(ImVec2((a.x + b.x) * 0.5f - Px(56), b.y + Px(24)), ImVec2((a.x + b.x) * 0.5f + Px(56), b.y + Px(30)), Theme::Overlay(26), Px(3));

    // мини-экран должен совпадать с настоящим: островок не подходит к углу ближе, чем на половину раскрытой панели
    // (те же числа, что в Notch.cpp: панель 440×134, «ушки» 18, размер 0,93 × notch_scale), а в покое он размером 172
    const float mw = static_cast<float>(info.rcMonitor.right - info.rcMonitor.left), mh = static_cast<float>(info.rcMonitor.bottom - info.rcMonitor.top);
    const int pct = std::clamp(std::atoi(Get("notch_scale", Get("notch_size", "0") == "1" ? "115" : "100").c_str()), 70, 150);
    const float sc = 0.93f * pct / 100.0f * Theme::dpi;
    const float minAlongH = std::min(0.5f, (172 * 0.5f + 18) * sc / mw), minAlongV = std::min(0.5f, (122 * 0.5f + 18 + 8) * sc / mh); // в покое — до самого угла
    const float idleFracH = 172 * sc / mw, idleFracV = 122 * sc / mh;
    static int s_edge = 0;
    static float s_along = 0.5f;
    static bool s_drag = false;
    if (!s_drag) {
        s_edge = std::clamp(std::atoi(Get("notch_edge", "0").c_str()), 0, 3);
        s_along = std::clamp(std::atoi(Get("notch_along", "500").c_str()) / 1000.0f, 0.0f, 1.0f);
    }
    ImGui::SetCursorScreenPos(a);
    ImGui::InvisibleButton("##place", ImVec2(sw, sh));
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemActive()) {
        s_drag = true;
        const ImVec2 m = ImGui::GetIO().MousePos;
        const float fx = std::clamp((m.x - a.x) / sw, 0.0f, 1.0f), fy = std::clamp((m.y - a.y) / sh, 0.0f, 1.0f);
        const float d[4] = { fy, 1.0f - fy, fx * sw / sh, (1.0f - fx) * sw / sh };
        s_edge = static_cast<int>(std::min_element(d, d + 4) - d);
        s_along = s_edge < 2 ? std::clamp(fx, minAlongH, 1.0f - minAlongH) : std::clamp(fy, minAlongV, 1.0f - minAlongV); // туда, куда он реально встанет
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        static int s_savedEdge = -1, s_savedAlong = -1;
        static double s_savedAt = 0;
        const int along = static_cast<int>(std::lround(s_along * 1000));
        if ((s_edge != s_savedEdge || std::abs(along - s_savedAlong) >= 3) && ImGui::GetTime() - s_savedAt > 0.04) {
            Config::SetValue("overlay", "notch_edge", std::to_string(s_edge));
            Set("notch_along", std::to_string(along));
            s_savedEdge = s_edge; s_savedAlong = along; s_savedAt = ImGui::GetTime();
        }
    } else if (s_drag) {
        s_drag = false;
        Config::SetValue("overlay", "notch_edge", std::to_string(s_edge));
        Set("notch_along", std::to_string(static_cast<int>(std::lround(s_along * 1000))));
    }
    if (hovered && !s_drag) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float thick = Px(11);
    ImVec2 p0, p1;
    if (s_edge < 2) {
        const float len = std::max(Px(18), sw * idleFracH), c = a.x + std::clamp(s_along, minAlongH, 1.0f - minAlongH) * sw;
        p0 = ImVec2(c - len * 0.5f, s_edge == 0 ? a.y : b.y - thick);
        p1 = ImVec2(c + len * 0.5f, s_edge == 0 ? a.y + thick : b.y);
    } else {
        const float l = std::max(Px(18), sh * idleFracV), c = a.y + std::clamp(s_along, minAlongV, 1.0f - minAlongV) * sh;
        p0 = ImVec2(s_edge == 2 ? a.x : b.x - thick, c - l * 0.5f);
        p1 = ImVec2(s_edge == 2 ? a.x + thick : b.x, c + l * 0.5f);
    }
    const ImDrawFlags corners = s_edge == 0 ? ImDrawFlags_RoundCornersBottom : s_edge == 1 ? ImDrawFlags_RoundCornersTop : s_edge == 2 ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersLeft;
    if (s_drag || hovered) dl->AddRectFilled(ImVec2(p0.x - Px(4), p0.y - Px(4)), ImVec2(p1.x + Px(4), p1.y + Px(4)), Theme::Accent().WithAlpha(0.25f), Px(9), corners);
    dl->AddRectFilled(p0, p1, Theme::Accent().Mix({ 20, 14, 30 }, 0.4f).WithAlpha(1.0f), Px(6), corners);
    ImGui::SetCursorScreenPos(ImVec2(start.x, b.y + Px(42)));
}

// Форма глазок: плитки с примером
void IslandSettings::EyeShapes(ImDrawList* dl, float w) {
    static const char* kNames[] = { "овалы", "сердечки", "звёздочки", "стрелочки", "плюсики", "искры" };
    constexpr int kCount = 6;
    const int current = std::clamp(std::atoi(Get("notch_eye_shape", "0").c_str()), 0, kCount - 1);
    const float gap = Px(10), tile = std::min(Px(78), (w - gap * 5) / 6.0f); // все шесть форм в один ряд
    const int perRow = kCount; // ширина плитки уже посчитана так, чтобы влезли все шесть
    const ImVec2 start = ImGui::GetCursorScreenPos();
    for (int i = 0; i < kCount; ++i) {
        const ImVec2 a(start.x + (i % perRow) * (tile + gap), start.y + (i / perRow) * (tile + gap + Px(18)));
        const ImVec2 b(a.x + tile, a.y + tile * 0.62f);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##shape", ImVec2(tile, tile * 0.62f + Px(18)))) Set("notch_eye_shape", std::to_string(i));
        const bool hot = ImGui::IsItemHovered();
        ImGui::PopID();
        dl->AddRectFilled(a, b, IM_COL32(16, 14, 20, 255), Px(12));
        if (i == current) dl->AddRect(a, b, Theme::Accent().WithAlpha(1.0f), Px(12), 0, Px(2));
        else if (hot) dl->AddRect(a, b, Theme::Overlay(60), Px(12), 0, Px(1));
        // пример: два глазка этой формы
        const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        for (int e = 0; e < 2; ++e) {
            const ImVec2 o(c.x + (e ? Px(9) : -Px(9)), c.y);
            const ImU32 col = IM_COL32(255, 255, 255, 255);
            const float r = Px(6);
            switch (i) {
            case 1: { // сердечко
                dl->AddCircleFilled(ImVec2(o.x - r * 0.45f, o.y - r * 0.25f), r * 0.55f, col, 16);
                dl->AddCircleFilled(ImVec2(o.x + r * 0.45f, o.y - r * 0.25f), r * 0.55f, col, 16);
                dl->AddTriangleFilled(ImVec2(o.x - r * 0.98f, o.y - r * 0.05f), ImVec2(o.x + r * 0.98f, o.y - r * 0.05f), ImVec2(o.x, o.y + r * 0.95f), col);
                break;
            }
            case 2: { // звёздочка
                ImVec2 pts[10];
                for (int k = 0; k < 10; ++k) { const float ang = -1.5708f + k * 3.14159f / 5.0f, rr = k % 2 ? r * 0.45f : r; pts[k] = ImVec2(o.x + std::cos(ang) * rr, o.y + std::sin(ang) * rr); }
                dl->AddConcavePolyFilled(pts, 10, col);
                break;
            }
            case 3: { // стрелочка ^
                const ImVec2 p[] = { { o.x - r * 0.8f, o.y + r * 0.35f }, { o.x, o.y - r * 0.5f }, { o.x + r * 0.8f, o.y + r * 0.35f } };
                dl->AddPolyline(p, 3, col, 0, Px(2.4f));
                break;
            }
            case 4: // плюсик
                dl->AddLine(ImVec2(o.x - r * 0.7f, o.y), ImVec2(o.x + r * 0.7f, o.y), col, Px(2.4f));
                dl->AddLine(ImVec2(o.x, o.y - r * 0.7f), ImVec2(o.x, o.y + r * 0.7f), col, Px(2.4f));
                break;
            case 5: { // искра — четыре луча
                const ImVec2 p[] = { { o.x, o.y - r }, { o.x + r * 0.22f, o.y - r * 0.22f }, { o.x + r, o.y }, { o.x + r * 0.22f, o.y + r * 0.22f },
                                     { o.x, o.y + r }, { o.x - r * 0.22f, o.y + r * 0.22f }, { o.x - r, o.y }, { o.x - r * 0.22f, o.y - r * 0.22f } };
                dl->AddConcavePolyFilled(p, 8, col);
                break;
            }
            default: dl->AddEllipseFilled(o, ImVec2(r * 0.55f, r * 0.9f), col, 0.0f, 20); break;
            }
        }
        const char* name = Lang::Tr(kNames[i]);
        const float tw = Widgets::TextSize(Theme::semibold, name).x;
        Widgets::Text(dl, Theme::semibold, ImVec2(a.x + (tile - tw) * 0.5f, b.y + Px(4)), i == current ? Theme::kInk : Theme::kInkMuted, name);
    }
    const int rows = (kCount + perRow - 1) / perRow;
    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + rows * (tile * 0.62f + gap + Px(18)) + Px(6)));
}
