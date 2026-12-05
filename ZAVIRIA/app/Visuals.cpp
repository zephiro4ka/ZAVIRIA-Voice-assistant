#include "Visuals.h"
#include "ShaderBackdrop.h"
#include "Settings.h"
#include "CozyArt.h"
#include "Logo.h"

#include "Graphics.h"
#include "Wallpaper.h"
#include "State.h"

#include "../ImGui/imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <vector>

using Theme::Mood;
using Theme::Palette;
using Theme::Px;

namespace {
    struct Dust { float angle, radius, speed, depth; };

    std::vector<Dust> g_dust;
    float g_backdropTime = 0.0f; // своё время фона: с учётом скорости и паузы

    float g_energy = 0.0f;     // насколько «возбуждена» сфера, 0..1
    float g_spin = 0.0f;       // общий поворот
    float g_raysAlpha = 0.0f;  // видимость звуковых лучей
    float g_rays[AppState::kLevelHistory] = {};

    float Random01() { return static_cast<float>(std::rand()) / RAND_MAX; }

    ImVec2 OnCircle(ImVec2 c, float r, float angle) { return ImVec2(c.x + std::cos(angle) * r, c.y + std::sin(angle) * r); }

    float TargetEnergy(Mood mood, float t) {
        switch (mood) {
        case Mood::Listening: return 0.18f + std::min(1.0f, g_app.micLevel.load() * 1.3f) * 0.82f;
        case Mood::Thinking:  return 0.32f + std::sin(t * 4.0f) * 0.06f;
        case Mood::Speaking:  return 0.30f + g_app.mouth.load() * 0.55f + 0.08f * std::sin(t * 9.0f);
        default:              return 0.10f + std::sin(t * 0.8f) * 0.03f;
        }
    }

    // Мягкое свечение вокруг: «дышит» и разгорается, когда Аня слушает или говорит
    void DrawHalo(ImDrawList* dl, ImVec2 c, float r, float e, float t) {
        const float breath = 1.0f + 0.04f * std::sin(t * 1.1f);
        const float radii[] = { r * 0.6f, r * 1.25f, r * 2.1f * breath, r * 3.4f * breath };
        const ImU32 colors[] = { Palette(0).WithAlpha(0.22f + e * 0.2f), Palette(0).WithAlpha(0.12f + e * 0.12f),
                                 Palette(2).WithAlpha(0.05f + e * 0.04f), Palette(2).WithAlpha(0.0f) };
        Visuals::RadialGradient(dl, c, radii, colors, 4, 72);
    }

    // Объём шара: свет сверху-слева, к краю — глубокий цвет
    void DrawBody(ImDrawList* dl, ImVec2 c, float r, float e) {
        const ImVec2 light(c.x - r * 0.22f, c.y - r * 0.26f);
        const float radii[] = { 0.0f, r * 0.55f, r * 1.02f };
        const ImU32 colors[] = { Palette(0).Mix({ 255, 255, 255 }, 0.35f).WithAlpha(0.34f + e * 0.12f), Palette(1).WithAlpha(0.20f),
                                 Palette(2).WithAlpha(0.10f) };
        Visuals::RadialGradient(dl, light, radii, colors, 3, 64);
    }

    // «Плазма» внутри: слои, которые медленно перетекают; при голосе — живее
    void DrawPlasma(ImDrawList* dl, ImVec2 c, float r, float e, float t) {
        constexpr int kPoints = 128;
        ImVec2 points[kPoints];
        for (int layer = 0; layer < 5; ++layer) {
            const Theme::Color& color = Palette(layer);
            const float phase = layer * 1.37f;
            const float amplitude = 0.04f + e * 0.13f;
            const float direction = layer % 2 ? 1.0f : -1.0f;
            const float size = 0.92f - layer * 0.11f;
            for (int k = 0; k < kPoints; ++k) {
                const float a = k * IM_PI * 2.0f / kPoints;
                const float wave = std::sin(a * 3 + t * (0.7f + layer * 0.3f) + phase) * 0.5f +
                                   std::sin(a * 5 - t * (1.1f + layer * 0.17f) + phase * 2) * 0.3f +
                                   std::sin(a * 2 + t * 0.5f * (layer + 1)) * 0.35f;
                points[k] = OnCircle(c, r * (size + wave * amplitude), a + g_spin * 0.22f * direction);
            }
            // центр заливки гуляет внутри шара — свет внутри переливается
            const ImVec2 focus(c.x + std::cos(t * 0.6f + phase) * r * 0.25f, c.y + std::sin(t * 0.47f + phase) * r * 0.22f);
            Visuals::FanFill(dl, focus, points, kPoints, color.WithAlpha(0.26f + e * 0.08f), color.WithAlpha(0.0f));
        }
    }

    // Светящийся ободок по краю (эффект стекла) и тонкая кайма
    void DrawRim(ImDrawList* dl, ImVec2 c, float r, float e) {
        dl->AddCircle(c, r * 1.005f, Palette(0).WithAlpha(0.18f + e * 0.2f), 96, Px(5.0f));
        dl->AddCircle(c, r * 1.005f, IM_COL32(255, 255, 255, static_cast<int>(40 + e * 50)), 96, Px(1.2f));
    }

    void DrawHighlight(ImDrawList* dl, ImVec2 c, float r, float e) {
        const float radii[] = { 0.0f, r * 0.18f, r * 0.5f };
        const ImU32 colors[] = { IM_COL32(255, 255, 255, static_cast<int>(70 + e * 50)), IM_COL32(255, 255, 255, 16), IM_COL32(255, 255, 255, 0) };
        Visuals::RadialGradient(dl, ImVec2(c.x - r * 0.32f, c.y - r * 0.38f), radii, colors, 3, 40);
    }

    // Голос — плавная волна вокруг шара (слушает: громкость микрофона, говорит: её речь)
    void DrawVoiceWave(ImDrawList* dl, ImVec2 c, float r, Mood mood, float e, float t, float dt) {
        if (g_raysAlpha < 0.02f) return;
        constexpr int kCount = AppState::kLevelHistory;
        const int head = g_app.levelIndex.load();
        for (int i = 0; i < kCount; ++i) {
            float value;
            if (mood == Mood::Listening) {
                const int age = i < kCount / 2 ? i : kCount - 1 - i; // зеркально: свежий звук сверху
                value = g_app.levelHistory[(head - 1 - age) & (kCount - 1)].load();
            } else {
                value = e * (0.35f + 0.65f * std::fabs(std::sin(i * 0.7f + t * 6.0f) * std::cos(i * 0.31f - t * 3.7f)));
            }
            g_rays[i] += (value - g_rays[i]) * std::min(1.0f, dt * 14.0f);
        }
        constexpr int kPoints = 160;
        for (int ring = 0; ring < 2; ++ring) {
            ImVec2 points[kPoints];
            for (int k = 0; k < kPoints; ++k) {
                const float f = static_cast<float>(k) / kPoints * kCount;
                const int i0 = static_cast<int>(f) % kCount, i1 = (i0 + 1) % kCount;
                const float v = g_rays[i0] + (g_rays[i1] - g_rays[i0]) * (f - std::floor(f)); // сглаживание между отсчётами
                const float a = k * IM_PI * 2.0f / kPoints - IM_PI / 2.0f;
                const float rr = r * (1.14f + ring * 0.06f) + v * r * (0.22f - ring * 0.08f) * (1.0f + 0.25f * std::sin(a * 3 + t * 2.0f));
                points[k] = OnCircle(c, rr, a);
            }
            dl->AddPolyline(points, kPoints, Palette(ring).WithAlpha((0.55f - ring * 0.25f) * g_raysAlpha), ImDrawFlags_Closed, Px(1.6f - ring * 0.5f));
        }
    }

    // Одно тонкое наклонное кольцо — как у маленькой планеты
    void DrawRing(ImDrawList* dl, ImVec2 c, float r, float e) {
        constexpr int kPoints = 120;
        ImVec2 points[kPoints];
        const float rotation = -0.35f + 0.08f * std::sin(g_spin * 0.3f);
        const float rx = r * 1.62f, ry = rx * 0.24f;
        for (int k = 0; k < kPoints; ++k) {
            const float a = k * IM_PI * 2.0f / kPoints + g_spin * 0.2f;
            const float x = std::cos(a) * rx, y = std::sin(a) * ry;
            points[k] = ImVec2(c.x + x * std::cos(rotation) - y * std::sin(rotation), c.y + x * std::sin(rotation) + y * std::cos(rotation));
        }
        dl->AddPolyline(points, kPoints, Palette(1).WithAlpha(0.16f + e * 0.18f), ImDrawFlags_Closed, Px(1.1f));
    }

    void DrawDust(ImDrawList* dl, ImVec2 c, float r, float e, float t, float dt) {
        for (size_t i = 0; i < g_dust.size(); i += 2) { // реже, чем раньше — спокойнее
            auto& p = g_dust[i];
            p.angle += dt * p.speed * (0.1f + e * 0.9f);
            const float rr = r * (p.radius + e * 0.18f * std::sin(t * 2.2f + p.angle * 4.0f));
            const float twinkle = 0.3f + 0.7f * std::fabs(std::sin(t * 1.2f + p.depth * 12.0f));
            const ImVec2 pos(c.x + std::cos(p.angle) * rr, c.y + std::sin(p.angle) * rr * 0.9f);
            dl->AddCircleFilled(pos, Px(0.6f + p.depth * 1.3f), Palette(static_cast<int>(p.depth * 2.99f)).WithAlpha((0.15f + 0.45f * twinkle) * (0.45f + e)), 8);
        }
    }
}

// ---------------------------------------------------------------------
void Visuals::Init() {
    std::srand(static_cast<unsigned>(std::time(nullptr)));
    for (int i = 0; i < 120; ++i)
        g_dust.push_back({ Random01() * 6.2832f, 1.22f + Random01() * 0.8f, (0.15f + Random01() * 0.7f) * (Random01() < 0.5f ? -1.0f : 1.0f), Random01() });
}

namespace {
    // Настройки «Каракуль» (его просьба 28.11, раздел «Каракули» под стрелочкой): узор-основа, сколько рисунков,
    // размер, яркость, где они, какие и качаются ли. Читаем раз в полсекунды, не каждый кадр.
    struct DoodleOpts { int pattern = 0, amount = 100, size = 100, bright = 100, place = 0, kinds = 63; bool motion = true; };
    const DoodleOpts& ReadDoodleOpts() {
        static DoodleOpts o;
        static double at = -1.0;
        const double now = ImGui::GetTime();
        if (now - at < 0.5) return o;
        at = now;
        const auto num = [](const char* key, const char* def, int lo, int hi) { return std::clamp(std::atoi(Config::Value("doodles", key, def).c_str()), lo, hi); };
        o.pattern = num("pattern", "0", 0, 3);
        o.amount = num("amount", "100", 0, 200);
        o.size = num("size", "100", 50, 200);
        o.bright = num("bright", "100", 30, 250);
        o.place = num("place", "0", 0, 2);
        o.kinds = num("kinds", "63", 0, 63);
        o.motion = Config::Value("doodles", "motion", "1") == "1";
        return o;
    }

    // основа «тетради»: 1 клетка, 2 линейка с полем, 3 точки
    void NotebookPaper(ImDrawList* dl, ImVec2 size, int pattern, ImU32 line, ImU32 margin) {
        const float step = Theme::Px(26.0f), th = Theme::Px(1.0f);
        if (pattern == 1) {
            for (float x = std::fmod(size.x * 0.5f, step); x < size.x; x += step) dl->AddLine(ImVec2(x, 0), ImVec2(x, size.y), line, th);
            for (float y = std::fmod(size.y * 0.5f, step); y < size.y; y += step) dl->AddLine(ImVec2(0, y), ImVec2(size.x, y), line, th);
        } else if (pattern == 2) {
            for (float y = step * 3.0f; y < size.y; y += step * 1.2f) dl->AddLine(ImVec2(0, y), ImVec2(size.x, y), line, th);
            dl->AddLine(ImVec2(Theme::Px(84), 0), ImVec2(Theme::Px(84), size.y), margin, th * 1.4f); // поле, как в школьной тетради
        } else if (pattern == 3) {
            for (float y = std::fmod(size.y * 0.5f, step); y < size.y; y += step)
                for (float x = std::fmod(size.x * 0.5f, step); x < size.x; x += step) dl->AddCircleFilled(ImVec2(x, y), Theme::Px(1.3f), line, 6);
        }
    }

    // «Каракули» (его выбор 27.11, по примеру Astra): тихие рисунки от руки — звёздочки, сердечки, спирали,
    // волны, плюсики, искорки. Под именем и полем ввода — тише. Чуть покачиваются; «меньше движения» — стоят.
    void Doodles(ImDrawList* dl, ImVec2 size, float opacity, float time) {
        const DoodleOpts& op = ReadDoodleOpts();
        const bool light = Theme::Light();
        const Theme::Color ink = light ? Theme::Color{ 60, 40, 120 } : Theme::Color{ 255, 255, 255 };
        const float base = (light ? 0.10f : 0.075f) * opacity * op.bright / 100.0f;
        NotebookPaper(dl, size, op.pattern, ink.WithAlpha(base * 0.55f), Theme::Accent().WithAlpha(std::min(0.6f, base * 2.2f)));
        if (op.amount <= 0 || op.kinds == 0) return;
        int allowed[6], nAllowed = 0;
        for (int k = 0; k < 6; ++k) if (op.kinds & (1 << k)) allowed[nAllowed++] = k;
        const float cell = Theme::Px(150.0f) * std::clamp(std::sqrt(100.0f / op.amount), 0.6f, 2.5f);
        const float th = Theme::Px(1.6f);
        const ImVec2 mid(size.x * 0.5f, size.y * 0.45f);
        const int cols = static_cast<int>(size.x / cell) + 2, rows = static_cast<int>(size.y / cell) + 2;
        for (int j = 0; j < rows; ++j)
            for (int i = 0; i < cols; ++i) {
                const uint32_t h = static_cast<uint32_t>(i) * 73856093u ^ static_cast<uint32_t>(j) * 19349663u;
                const auto rnd = [h](uint32_t k) { uint32_t x = h + k * 0x9E3779B9u; x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return (x & 0xFFFF) / 65535.0f; };
                if (rnd(0) < 0.2f) continue; // пустые клетки — воздух
                const float bob = op.motion ? std::sin(time * 0.35f + rnd(5) * 6.2832f) * Theme::Px(3) : 0.0f;
                const ImVec2 c((i - 0.3f + 0.6f * rnd(1)) * cell, (j - 0.3f + 0.6f * rnd(2)) * cell + bob);
                const float ex = (c.x - mid.x) / (size.x * 0.5f), ey = (c.y - mid.y) / (size.y * 0.5f);
                if (op.place == 1 && ex * ex + ey * ey < 0.55f) continue;                   // только по краям
                if (op.place == 2 && (std::fabs(ex) < 0.6f || std::fabs(ey) < 0.45f)) continue; // только в углах
                const float dx = (c.x - mid.x) / (size.x * 0.3f), dy = (c.y - mid.y) / (size.y * 0.26f);
                const float quiet = std::clamp(std::sqrt(dx * dx + dy * dy), 0.3f, 1.0f);
                const ImU32 col = ink.WithAlpha(base * quiet);
                const float s = Theme::Px(9 + 8 * rnd(3)) * op.size / 100.0f, rot = (rnd(4) - 0.5f) * 0.9f, cs = std::cos(rot), sn = std::sin(rot);
                const auto P = [&](float x, float y) { return ImVec2(c.x + (x * cs - y * sn) * s, c.y + (x * sn + y * cs) * s); };
                switch (allowed[std::min(nAllowed - 1, static_cast<int>(rnd(6) * nAllowed))]) {
                case 0: // звёздочка
                    for (int k = 0; k <= 10; ++k) { const float a = -1.5708f + k * 0.62832f, r = (k & 1) ? 0.45f : 1.0f; dl->PathLineTo(P(std::cos(a) * r, std::sin(a) * r)); }
                    dl->PathStroke(col, ImDrawFlags_None, th); break;
                case 1: // сердечко
                    dl->PathLineTo(P(0, 0.9f));
                    dl->PathBezierCubicCurveTo(P(-1.1f, 0.1f), P(-0.7f, -0.9f), P(0, -0.35f));
                    dl->PathBezierCubicCurveTo(P(0.7f, -0.9f), P(1.1f, 0.1f), P(0, 0.9f));
                    dl->PathStroke(col, ImDrawFlags_None, th); break;
                case 2: // спираль
                    for (int k = 0; k <= 40; ++k) { const float a = k * 0.42f, r = 0.08f + k * 0.024f; dl->PathLineTo(P(std::cos(a) * r, std::sin(a) * r)); }
                    dl->PathStroke(col, ImDrawFlags_None, th); break;
                case 3: // волна
                    for (int k = 0; k <= 24; ++k) { const float x = -1.2f + k * 0.1f; dl->PathLineTo(P(x, std::sin(x * 5.0f) * 0.25f)); }
                    dl->PathStroke(col, ImDrawFlags_None, th); break;
                case 4: // плюсик
                    dl->AddLine(P(-0.6f, 0), P(0.6f, 0), col, th);
                    dl->AddLine(P(0, -0.6f), P(0, 0.6f), col, th); break;
                default: // искорка
                    dl->PathLineTo(P(0, -1));
                    dl->PathBezierQuadraticCurveTo(P(0, 0), P(1, 0));
                    dl->PathBezierQuadraticCurveTo(P(0, 0), P(0, 1));
                    dl->PathBezierQuadraticCurveTo(P(0, 0), P(-1, 0));
                    dl->PathBezierQuadraticCurveTo(P(0, 0), P(0, -1));
                    dl->PathStroke(col, ImDrawFlags_None, th); break;
                }
            }
    }
}

void Visuals::DrawBackground(ImDrawList* dl, ImVec2 size, float dt, const BackdropOptions& o) {
    GImTextHalo = 0; // светлая тема держит читаемость пеленой «слюды», а не ореолом под буквами
    const bool still = ShaderBackdrop::ReducedMotion(); // в Windows выключены анимации — один неподвижный кадр
    if (o.animate && !still) g_backdropTime += dt * o.speed;
    const Theme::Color top = Theme::Background(0), bottom = Theme::Background(1);
    float a = o.opacity;
    if (Wallpaper::Loaded()) { // свои обои, а поверх — затемнение цветом темы, чтобы текст читался
        Wallpaper::Draw(dl, size, o.opacity);
        a = o.opacity * o.wallpaperDim;
        if (Theme::Light()) a = o.opacity * std::clamp(0.70f + o.wallpaperDim * 0.2f, 0.66f, 0.88f);
    }
    dl->AddRectFilledMultiColor(ImVec2(0, 0), size, top.WithAlpha(a), top.Mix(bottom, 0.4f).WithAlpha(a),
        bottom.WithAlpha(a), top.Mix(bottom, 0.6f).WithAlpha(a));
    if (o.style == static_cast<int>(Backdrop::Doodles) && !Wallpaper::Loaded()) { Doodles(dl, size, a, g_backdropTime); return; }
    if (o.style == static_cast<int>(Backdrop::Glow) && !Wallpaper::Loaded()) { // «Свечение» (его выбор 27.11): мягкий свет акцента за капсулой, медленно дышит
        const Theme::Color acc = o.customColor ? o.color : Theme::Accent();
        const float k = (Theme::Light() ? 0.13f : 0.20f) * (0.9f + 0.1f * std::sin(g_backdropTime * 0.5f)) * a;
        const float r = std::max(size.x, size.y) * 0.42f;
        const ImVec2 at(size.x * 0.5f, size.y * 0.44f);
        const float radii[3] = { 0.0f, r * 0.45f, r };
        const ImU32 colors[3] = { acc.WithAlpha(k), acc.WithAlpha(k * 0.45f), acc.WithAlpha(0.0f) };
        RadialGradient(dl, at, radii, colors, 3, 64);
        return;
    }
    if (!ShaderBackdrop::Supports(o.style) || Wallpaper::Loaded()) return; // фон выключен, обои или шейдер не собрался — ровный цвет темы
    ShaderBackdrop::Params sp;
    sp.style = o.style;
    sp.time = g_backdropTime;
    sp.opacity = a;
    sp.light = Theme::Light();
    sp.level = std::max(g_app.micLevel.load() * (g_app.capturing ? 1.0f : 0.0f), g_app.mouth.load() * (g_app.speaking ? 1.0f : 0.0f)); // «Голос» качается, когда Ави слушает или говорит
    const Theme::Color bg = top.Mix(bottom, 0.5f);
    const Theme::Color accent = o.customColor ? o.color : Theme::Accent(); // любимый цвет
    const Theme::Color tones[4] = { accent, Theme::Tone(Theme::ToneId::Blu), Theme::Tone(Theme::ToneId::Ros), Theme::Tone(Theme::ToneId::Tea) };
    const auto put = [](float* d, const Theme::Color& c) { d[0] = c.r / 255.0f; d[1] = c.g / 255.0f; d[2] = c.b / 255.0f; };
    put(sp.bg, bg);
    for (int i = 0; i < 4; ++i) put(sp.c[i], tones[i]);
    ShaderBackdrop::Draw(dl, size, sp);
}

void Visuals::DrawOrb(ImDrawList* dl, ImVec2 center, float radius, Mood mood, float t, float dt) {
    if (Theme::Cozy()) { CozyArt::Orb(dl, center, radius, t); return; }
    const float target = TargetEnergy(mood, t);
    g_energy += (target - g_energy) * std::min(1.0f, dt * (target > g_energy ? 14.0f : 5.0f));
    g_spin += dt * (mood == Mood::Thinking ? 2.4f : 0.3f + g_energy * 0.6f);
    const float raysTarget = (mood == Mood::Listening || mood == Mood::Speaking) ? 1.0f : 0.0f;
    g_raysAlpha += (raysTarget - g_raysAlpha) * std::min(1.0f, dt * 5.0f);

    const float e = g_energy;
    const float r = radius * (1.0f + e * 0.08f + 0.012f * std::sin(t * 1.3f)); // лёгкое «дыхание»

    // в центре — логотип приложения (или своя картинка из «Кто в центре»), а не абстрактный шар
    if (CozyArt::Mascot() == CozyArt::kMascotLogo && !Theme::CozyAtmosphere()) return; // её выбор: в центре ничего, только имя
    {
        const ImVec2 at(center.x, center.y + std::sin(t * 1.1f) * radius * 0.025f);
        Graphics::BeginAdditive(dl);
        { // мягкое свечение под логотипом: ярче, когда Аня слушает или говорит
            const float radii[3] = { 0.0f, r * 0.9f, r * 1.75f };
            const ImU32 colors[3] = { Palette(0).WithAlpha(0.20f + 0.22f * e), Palette(1).WithAlpha(0.07f + 0.08f * e), Palette(1).WithAlpha(0.0f) };
            RadialGradient(dl, at, radii, colors, 3, 64);
        }
        if (g_raysAlpha > 0.01f) { // слушает или говорит — от логотипа расходятся тонкие кольца
            for (int i = 0; i < 2; ++i) {
                const float k = std::fmod(t * 0.8f + i * 0.5f, 1.0f);
                dl->AddCircle(at, r * (1.05f + 0.55f * k), Palette(i).WithAlpha(0.35f * g_raysAlpha * (1.0f - k)), 96, Theme::Px(1.5f));
            }
        }
        Graphics::EndAdditive(dl);
        if (CozyArt::Mascot() == CozyArt::kMascotCustom && Logo::HasCustom()) {
            Logo::DrawCustom(dl, at, r * 2.1f);
            dl->AddCircle(at, r * 1.05f, Palette(0).WithAlpha(0.9f), 96, Theme::Px(2.5f));
        } else {
            const float size = r * 2.75f;
            if (Theme::CozyAtmosphere()) Logo::DrawTinted(dl, at, size, Theme::Accent().Mix(Theme::Light() ? Theme::Color{ 90, 60, 45 } : Theme::Color{ 250, 236, 214 }, 0.25f).WithAlpha(1.0f));
            else Logo::Draw(dl, ImVec2(at.x - size * 0.5f, at.y - size * 0.5f), size);
        }
        return;
    }

    Graphics::BeginAdditive(dl);
    DrawHalo(dl, center, r, e, t);
    DrawRing(dl, center, r, e);
    DrawBody(dl, center, r, e);
    DrawPlasma(dl, center, r, e, t);
    DrawRim(dl, center, r, e);
    DrawHighlight(dl, center, r, e);
    DrawVoiceWave(dl, center, r, mood, e, t, dt);
    DrawDust(dl, center, r, e, t, dt);
    Graphics::EndAdditive(dl);
}

// ---------------------------------------------------------------------
void Visuals::FanFill(ImDrawList* dl, ImVec2 focus, const ImVec2* points, int count, ImU32 inner, ImU32 outer) {
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve(count * 3, count + 1);
    const auto base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(focus, uv, inner);
    for (int i = 0; i < count; ++i) dl->PrimWriteVtx(points[i], uv, outer);
    for (int i = 0; i < count; ++i) {
        dl->PrimWriteIdx(base);
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + i));
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + (i + 1) % count));
    }
}

void Visuals::GradientRoundRect(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, ImVec2 focus, ImU32 inner, ImU32 outer) {
    dl->PathRect(min, max, rounding);
    const std::vector<ImVec2> points(dl->_Path.Data, dl->_Path.Data + dl->_Path.Size);
    dl->PathClear();
    if (points.size() >= 3) FanFill(dl, focus, points.data(), static_cast<int>(points.size()), inner, outer);
}

void Visuals::RadialGradient(ImDrawList* dl, ImVec2 c, const float* radii, const ImU32* colors, int stops, int segments) {
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    auto ring = [&](float r, float a) { return OnCircle(c, r, a); };

    // центральный диск
    dl->PrimReserve(segments * 3, segments + 1);
    auto base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(c, uv, colors[0]);
    for (int i = 0; i < segments; ++i) dl->PrimWriteVtx(ring(radii[0], i * IM_PI * 2.0f / segments), uv, colors[0]);
    for (int i = 0; i < segments; ++i) {
        dl->PrimWriteIdx(base);
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + i));
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + (i + 1) % segments));
    }

    // кольца между соседними радиусами
    for (int s = 1; s < stops; ++s) {
        dl->PrimReserve(segments * 6, segments * 2);
        base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
        for (int i = 0; i < segments; ++i) {
            const float a = i * IM_PI * 2.0f / segments;
            dl->PrimWriteVtx(ring(radii[s - 1], a), uv, colors[s - 1]);
            dl->PrimWriteVtx(ring(radii[s], a), uv, colors[s]);
        }
        for (int i = 0; i < segments; ++i) {
            const int j = (i + 1) % segments;
            const auto in0 = static_cast<ImDrawIdx>(base + i * 2), out0 = static_cast<ImDrawIdx>(in0 + 1);
            const auto in1 = static_cast<ImDrawIdx>(base + j * 2), out1 = static_cast<ImDrawIdx>(in1 + 1);
            dl->PrimWriteIdx(in0); dl->PrimWriteIdx(out0); dl->PrimWriteIdx(out1);
            dl->PrimWriteIdx(in0); dl->PrimWriteIdx(out1); dl->PrimWriteIdx(in1);
        }
    }
}
