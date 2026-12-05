#include "CozyArt.h"

#include "Logo.h"
#include "Settings.h"
#include "Wallpaper.h"
#include "Theme.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

using Theme::Px;

namespace { constexpr float kPi = 3.14159265f; }

namespace {
    int g_mascot = -1;
    bool g_pickRequested = false, g_customTried = false;

    void EnsureMascot() {
        if (g_mascot >= 0) return;
        g_mascot = std::clamp(std::atoi(Config::Value("cozy", "mascot", "6").c_str()), 0, CozyArt::kMascots - 1); // по умолчанию — логотип
    }

    struct Draw2 {
        ImDrawList* dl; ImVec2 c; float r; ImU32 ink, fill;
        ImVec2 P(float x, float y) const { return ImVec2(c.x + x * r, c.y + y * r); }
        void Circle(float x, float y, float R, ImU32 color) const { dl->AddCircleFilled(P(x, y), R * r, color, 48); }
        void Ring(float x, float y, float R, float w = 2.4f) const { dl->AddCircle(P(x, y), R * r, ink, 64, Px(w)); }
        void Oval(float x, float y, float rx, float ry, ImU32 color) const { dl->AddEllipseFilled(P(x, y), ImVec2(rx * r, ry * r), color, 0.0f, 32); }
        void Poly(std::initializer_list<ImVec2> pts, ImU32 color, bool closed, float w = 2.4f) const {
            std::vector<ImVec2> out;
            for (const auto& p : pts) out.push_back(P(p.x, p.y));
            if (color) dl->AddConvexPolyFilled(out.data(), static_cast<int>(out.size()), color);
            dl->AddPolyline(out.data(), static_cast<int>(out.size()), ink, closed ? ImDrawFlags_Closed : 0, Px(w));
        }
        void Arc(float x, float y, float R, float from, float to, float w = 2.4f) const {
            dl->PathArcTo(P(x, y), R * r, from, to, 28);
            dl->PathStroke(ink, 0, Px(w));
        }
        void Eyes(float x, float y, float blink, float size = 0.085f) const {
            for (float side : { -1.0f, 1.0f }) {
                Oval(side * x, y, size, size * 1.35f * blink, ink);
                if (blink > 0.5f) Circle(side * x + size * 0.3f, y - size * 0.45f, size * 0.32f, IM_COL32(255, 255, 255, 235));
            }
        }
        void Cheeks(float x, float y) const { for (float side : { -1.0f, 1.0f }) Oval(side * x, y, 0.1f, 0.065f, IM_COL32(240, 120, 130, 120)); }
    };

    void DrawCat(const Draw2& d, float time, float blink) {
        const float tail = std::sin(time * 2.2f) * 0.18f; // хвост машет
        std::vector<ImVec2> line;
        for (int i = 0; i <= 24; ++i) { const float k = i / 24.0f; line.push_back(d.P(0.6f + k * 0.42f + tail * k, 0.62f - k * 0.95f + std::sin(k * 5.0f + time * 2.2f) * 0.05f)); }
        d.dl->AddPolyline(line.data(), 25, d.ink, 0, Px(9.0f));
        d.dl->AddPolyline(line.data(), 25, d.fill, 0, Px(5.0f));
        const float twitch = std::fmod(time, 5.1f) < 0.18f ? 0.05f : 0.0f; // ухо дёргается
        d.Poly({ {-0.74f,-0.28f},{-0.68f - twitch,-0.92f},{-0.2f,-0.66f} }, d.fill, true);
        d.Poly({ {0.74f,-0.28f},{0.68f,-0.92f},{0.2f,-0.66f} }, d.fill, true);
        d.Poly({ {-0.62f,-0.42f},{-0.6f,-0.74f},{-0.36f,-0.6f} }, IM_COL32(240, 140, 150, 170), true, 1.0f);
        d.Poly({ {0.62f,-0.42f},{0.6f,-0.74f},{0.36f,-0.6f} }, IM_COL32(240, 140, 150, 170), true, 1.0f);
        d.Circle(0, 0, 0.8f, d.fill);
        d.Ring(0, 0, 0.8f, 3.0f);
        d.Eyes(0.3f, -0.1f, blink, 0.1f);
        d.Poly({ {-0.05f,0.08f},{0.05f,0.08f},{0,0.15f} }, IM_COL32(230, 110, 130, 255), true, 1.2f);
        d.Arc(-0.1f, 0.17f, 0.1f, 0.0f, kPi, 2.6f);
        d.Arc(0.1f, 0.17f, 0.1f, 0.0f, kPi, 2.6f);
        for (float side : { -1.0f, 1.0f }) for (float dy : { -0.06f, 0.08f })
            d.Poly({ {side * 0.42f, 0.12f + dy * 0.3f},{side * 0.98f, 0.06f + dy * 1.6f} }, 0, false, 1.8f);
        d.Cheeks(0.48f, 0.22f);
    }

    void DrawGhost(const Draw2& d, float time, float blink) {
        std::vector<ImVec2> body;
        for (int i = 0; i <= 28; ++i) { const float t = kPi + kPi * i / 28.0f; body.push_back(d.P(std::cos(t) * 0.68f, -0.1f + std::sin(t) * 0.78f)); }
        for (int i = 0; i <= 44; ++i) { const float k = i / 44.0f, x = 0.68f - k * 1.36f; body.push_back(d.P(x, 0.72f + std::sin(k * 18.85f + time * 3.0f) * 0.08f)); }
        d.dl->AddConcavePolyFilled(body.data(), static_cast<int>(body.size()), d.fill);
        d.dl->AddPolyline(body.data(), static_cast<int>(body.size()), d.ink, ImDrawFlags_Closed, Px(3.0f));
        d.Eyes(0.25f, -0.2f, blink, 0.11f);
        d.Oval(0, 0.12f, 0.09f, 0.12f + std::sin(time * 2.0f) * 0.03f, d.ink);
        d.Cheeks(0.43f, 0.04f);
    }

    void Robot(const Draw2& d, float time, float blink) {
        d.Poly({ {0,-0.72f},{0,-0.98f} }, 0, false, 3.0f);
        d.Circle(0, -1.02f, 0.09f, std::fmod(time, 1.4f) < 0.7f ? IM_COL32(255, 90, 90, 255) : IM_COL32(120, 40, 40, 255));
        d.Ring(0, -1.02f, 0.09f);
        for (float side : { -1.0f, 1.0f }) d.dl->AddRectFilled(d.P(side > 0 ? 0.8f : -0.94f, -0.26f), d.P(side > 0 ? 0.94f : -0.8f, 0.26f), d.ink, 0.05f * d.r);
        d.dl->AddRectFilled(d.P(-0.82f, -0.72f), d.P(0.82f, 0.72f), d.fill, 0.24f * d.r);
        d.dl->AddRect(d.P(-0.82f, -0.72f), d.P(0.82f, 0.72f), d.ink, 0.24f * d.r, 0, Px(3.0f));
        for (float side : { -1.0f, 1.0f }) {
            d.Circle(side * 0.34f, -0.2f, 0.19f, IM_COL32(255, 255, 255, 240));
            d.Ring(side * 0.34f, -0.2f, 0.19f);
            d.Oval(side * 0.34f + std::sin(time * 0.8f) * 0.06f, -0.2f, 0.08f, 0.1f * blink, d.ink);
        }
        d.dl->AddRectFilled(d.P(-0.46f, 0.24f), d.P(0.46f, 0.52f), d.ink, 0.08f * d.r);
        for (int i = 0; i < 7; ++i) { // рот — голосовая волна
            const float x = -0.36f + i * 0.12f, h = 0.03f + 0.08f * std::fabs(std::sin(time * 5.0f + i));
            d.dl->AddRectFilled(d.P(x - 0.03f, 0.38f - h), d.P(x + 0.03f, 0.38f + h), d.fill, 0.02f * d.r);
        }
    }

    void Cocoa(const Draw2& d, float time, float blink) {
        for (int s = -1; s <= 1; ++s) { // пар
            std::vector<ImVec2> steam;
            for (int i = 0; i <= 18; ++i) { const float k = i / 18.0f; steam.push_back(d.P(s * 0.3f + std::sin(k * 7.0f + time * 2.0f + s) * 0.07f, -0.56f - k * 0.46f)); }
            d.dl->AddPolyline(steam.data(), 19, d.ink, 0, Px(2.2f));
        }
        d.dl->AddCircle(d.P(0.76f, 0.1f), 0.28f * d.r, d.ink, 40, Px(9.0f));
        d.dl->AddCircle(d.P(0.76f, 0.1f), 0.28f * d.r, d.fill, 40, Px(5.0f));
        d.dl->AddRectFilled(d.P(-0.72f, -0.5f), d.P(0.72f, 0.8f), d.fill, 0.2f * d.r);
        d.dl->AddRect(d.P(-0.72f, -0.5f), d.P(0.72f, 0.8f), d.ink, 0.2f * d.r, 0, Px(3.0f));
        d.Oval(0, -0.5f, 0.72f, 0.13f, IM_COL32(110, 70, 50, 255));
        d.Eyes(0.26f, 0.08f, blink, 0.095f);
        d.Arc(0, 0.26f, 0.14f, 0.2f, kPi - 0.2f, 2.8f);
        d.Cheeks(0.46f, 0.32f);
    }

    void PlanetBuddy(const Draw2& d, float time, float blink) {
        const float co = std::cos(-0.32f), si = std::sin(-0.32f);
        auto ring = [&](float from, float to) {
            std::vector<ImVec2> pts;
            for (int i = 0; i <= 36; ++i) { const float t = from + (to - from) * i / 36.0f, x = std::cos(t) * 1.14f, y = std::sin(t) * 0.3f; pts.push_back(d.P(x * co - y * si, x * si + y * co)); }
            d.dl->AddPolyline(pts.data(), 37, d.ink, 0, Px(3.2f));
        };
        ring(kPi, 2 * kPi);
        d.Circle(0, 0, 0.72f, d.fill);
        d.Ring(0, 0, 0.72f, 3.0f);
        ring(0, kPi);
        d.Eyes(0.27f, -0.12f, blink, 0.095f);
        d.Arc(0, 0.06f, 0.16f, 0.2f, kPi - 0.2f, 2.8f);
        d.Cheeks(0.44f, 0.1f);
        const float a = time * 0.9f, x = std::cos(a) * 1.14f, y = std::sin(a) * 0.3f; // спутник
        d.Circle(x * co - y * si, x * si + y * co, 0.07f, d.ink);
    }

    void DrawSmile(const Draw2& d, float blink) {
        d.Circle(0, 0, 0.84f, d.fill);
        d.Ring(0, 0, 0.84f, 3.0f);
        d.Eyes(0.3f, -0.14f, blink, 0.1f);
        d.Arc(0, 0.02f, 0.36f, 0.3f, kPi - 0.3f, 3.0f);
        d.Cheeks(0.52f, 0.2f);
    }
}

const char* CozyArt::MascotName(int index) {
    static const char* kNames[kMascots] = { "Котик", "Призрак", "Робот", "Кружка какао", "Планетка", "Смайлик", "Логотип ZAVIRIA", "Своя картинка" };
    return kNames[std::clamp(index, 0, kMascots - 1)];
}

int CozyArt::Mascot() { EnsureMascot(); return g_mascot; }

void CozyArt::SetMascot(int index) {
    g_mascot = std::clamp(index, 0, kMascots - 1);
    Config::SetValue("cozy", "mascot", std::to_string(g_mascot));
}

void CozyArt::PickCustom() {
    g_pickRequested = true;
    Wallpaper::PickAsync();
}

bool CozyArt::TakePicked(const std::string& path) {
    if (!g_pickRequested) return false;
    g_pickRequested = false;
    if (Logo::LoadCustom(path)) {
        Config::SetValue("cozy", "mascot_file", path);
        SetMascot(kMascotCustom);
    }
    return true;
}

void CozyArt::Orb(ImDrawList* dl, ImVec2 c, float r, float time) {
    EnsureMascot();
    if (g_mascot == kMascotCustom && !g_customTried) {
        g_customTried = true;
        const std::string file = Config::Value("cozy", "mascot_file", "");
        if (!file.empty()) Logo::LoadCustom(file);
    }
    const bool paper = Theme::Paper();
    const float breathe = 1.0f + std::sin(time * 1.5f) * 0.018f;
    const ImVec2 at(c.x, c.y + std::sin(time * 1.1f) * r * 0.03f); // персонаж чуть покачивается
    const float R = r * 0.98f * breathe;
    const float blink = std::fmod(time, 4.3f) < 0.14f ? 0.12f : 1.0f;

    if (g_mascot == kMascotLogo || (g_mascot == kMascotCustom && !Logo::HasCustom())) {
        const Theme::Color tone = Theme::Palette(0).Mix(paper ? Theme::Color{ 40, 25, 45 } : Theme::Color{ 255, 255, 255 }, paper ? 0.2f : 0.28f);
        Logo::DrawTinted(dl, at, r * 2.75f * breathe, tone.WithAlpha(1.0f));
        return;
    }
    if (g_mascot == kMascotCustom) {
        Logo::DrawCustom(dl, at, r * 2.1f * breathe);
        dl->AddCircle(at, r * 1.05f * breathe, Theme::Palette(0).WithAlpha(0.9f), 96, Px(3.0f));
        return;
    }
    const Draw2 d{ dl, at, R, IM_COL32(52, 40, 36, 240), Theme::Palette(0).Mix({ 255, 236, 214 }, 0.62f).WithAlpha(1.0f) };
    dl->AddEllipseFilled(ImVec2(at.x, c.y + R * 1.02f), ImVec2(R * 0.72f, R * 0.09f), IM_COL32(0, 0, 0, paper ? 45 : 110), 0.0f, 40); // тень
    switch (g_mascot) {
    case 1: DrawGhost(d, time, blink); break;
    case 2: Robot(d, time, blink); break;
    case 3: Cocoa(d, time, blink); break;
    case 4: PlanetBuddy(d, time, blink); break;
    case 5: DrawSmile(d, blink); break;
    default: DrawCat(d, time, blink); break;
    }
}
