#include "Ui.h"

#include "Lang.h"
#include "ChatHistory.h"
#include "EcoMode.h"
#include "Brain.h"
#include "LocalAi.h"
#include "Settings.h"
#include "State.h"
#include "TextUtils.h"
#include "Theme.h"
#include "HomeLayout.h"
#include "../ImGui/imgui_internal.h"
#include "CozyArt.h"
#include "Logo.h"
#include "Tour.h"
#include "SetupWizard.h"
#include "Visuals.h"
#include "Voice.h"
#include "Graphics.h"
#include "HomeWidgets.h"
#include "Log.h"
#include "Notifications.h"
#include "ProcessesPage.h"
#include "ScenariosPage.h"
#include "SettingsPage.h"
#include "Toast.h"
#include "Wallpaper.h"
#include "WeatherWidget.h"
#include "Widgets.h"
#include "MediaNow.h"
#include "Screen.h"
#include "SystemMonitor.h"
#include "Weather.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <cfloat>
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include <dwmapi.h>
#include <shobjidl.h>

#pragma comment(lib, "dwmapi.lib")

using Theme::Mood;
using Theme::Palette;
using Theme::Px;
using Widgets::Icon;

#include "LogoOutline.inc"

namespace {
    HWND g_window = nullptr;
    float g_titleHeight = 56.0f;
    float g_titleButtonsLeft = 1e9f;
    constexpr float kCapsuleInput = 48.0f, kCapsuleRow = 40.0f;
    float g_capsuleMedia = 0; // 0…1 — видна ли строка музыки в капсуле // «капсула» главной: строка поля и строка погоды и музыки (логические px)
    ImVec2 g_quickMin(0, 0), g_quickMax(0, 0), g_heroMin(0, 0), g_heroMax(0, 0); // минимализм: подсказки под полем и имя — виджеты их не задевают
    ImVec2 g_navMin(0, 0), g_navMax(0, 0); // меню по центру шапки — за него окно не тянем
    float g_navX = -1.0f, g_navW = 0.0f;   // подсветка выбранной вкладки (едет плавно)

    bool g_historyOpen = false;
    float g_historyAnim = 0.0f;
    bool g_focusInput = false;
    char g_input[1024] = "";
    float g_time = 0.0f;
    float g_intro = 0.0f; // появление главного экрана при запуске: 0 → 1

    // Плавное «появление» элемента с задержкой (секунды от запуска)
    float Intro(float delay) {
        const float t = std::clamp((g_intro * 1.1f - delay) / 0.55f, 0.0f, 1.0f);
        return 1.0f - std::pow(1.0f - t, 3.0f);
    }

    // ---------------------------------------------------------------- заставка при запуске (его раскадровка 28.11, вторая правка)
    // Анимация идёт по своей плавной шкале (~4,6 с), этапы перекрываются, без остановок: звёзды появляются уже в движении
    // (треугольник медленно вращается, мерцает), по спирали уходят — две к концам кольца, третья к центру; из третьей
    // вспыхивает Луна, две прочерчивают кольцо; свет выходит из-за Луны; «ZAVIRIA» по буквам, A и I — тихий акцент (AI);
    // искра. Полоска показывает настоящую загрузку (не быстрее анимации). Загрузка дольше анимации — ждёт уже готовый
    // знак, по кольцу бегут огоньки. Полоска — тонкая, со звездой-ползунком и шлейфом.
    // [look] splash=0 — без заставки.
    float g_winT = 1.0f; // появление окна: 0 → 1; при сворачивании — обратно
    int g_winDir = 0;    // 1 — проявляемся, −1 — уходим перед сворачиванием, 0 — покой
    float g_splash = 0.0f;
    bool g_splashFrozen = false; // DevProbe снимает заставку по кадрам
    bool g_splashOff = false;    // заставку выключили в настройках
    float g_splashOut = -1.0f;   // когда начали растворяться (−1 — ещё нет)
    float g_splashP = 0.0f;      // показанный прогресс загрузки
    float g_splashDoneAt = -1.0f;
    constexpr float kSplashFade = 0.9f, kSplashMinTotal = 4.6f, kSplashMax = 6.0f; // голос (ESpeech) грузится ~35 с — ждать его на заставке не нужно
    bool SplashActive() { return !g_splashOff && (g_splashOut < 0.0f || g_splash < g_splashOut + kSplashFade); }
    bool SplashLeaving() { return g_splashOff || g_splashOut >= 0.0f; }
    int SplashStage() { // 0 просыпаюсь, 1 слух, 2 голос, 3 почти готово
        if (g_splash < 0.7f) return 0;
        if (g_app.micEnabled && !g_app.audioReady) return 1;
        if (!g_app.ttsReady) return 2;
        return 3;
    }

    // Луна заставки: альбедо и рельеф (моря, ~90 кратеров с валами, светлые лучи от крупных) считаются один раз в фоне —
    // заставка не дёргается; освещение пересчитывается, когда меняется угол света (терминатор показывает рельеф)
    constexpr int kMoonTex = 384;
    std::vector<float> g_moonAlbedo, g_moonHeight, g_moonNormal; // нормаль (x, y, z) и потемнение к краю — на пиксель
    std::atomic<bool> g_moonReady{ false }, g_moonStarted{ false };
    void* g_moonTex = nullptr;
    float g_moonLit = -1.0f;
    float Hash2(float x, float y) { const float v = std::sin(x * 127.1f + y * 311.7f) * 43758.5453f; return v - std::floor(v); }
    float ValueNoise(float x, float y) {
        const float xi = std::floor(x), yi = std::floor(y), xf = x - xi, yf = y - yi, u = xf * xf * (3 - 2 * xf), v = yf * yf * (3 - 2 * yf);
        return (Hash2(xi, yi) * (1 - u) + Hash2(xi + 1, yi) * u) * (1 - v) + (Hash2(xi, yi + 1) * (1 - u) + Hash2(xi + 1, yi + 1) * u) * v;
    }
    float Fbm2(float x, float y) { float s = 0, a = 0.5f; for (int i = 0; i < 6; ++i) { s += a * ValueNoise(x, y); x = x * 2.03f + 7.1f; y = y * 2.03f + 3.3f; a *= 0.5f; } return s; }
    void BuildMoon() { // в фоновом потоке
        std::vector<float> alb(kMoonTex * kMoonTex), hgt(kMoonTex * kMoonTex);
        struct Crater { float x, y, r; bool rays; };
        std::vector<Crater> cr;
        for (int i = 0; i < 90; ++i) { // размеры по степенному закону: много мелких, мало крупных
            const float u = Hash2(i, 3.0f);
            cr.push_back({ Hash2(i, 1.0f) * 2 - 1, Hash2(i, 2.0f) * 2 - 1, 0.015f + 0.16f * u * u * u, i % 23 == 0 });
        }
        for (int j = 0; j < kMoonTex; ++j)
            for (int i = 0; i < kMoonTex; ++i) {
                const float x = i * 2.0f / kMoonTex - 1, y = j * 2.0f / kMoonTex - 1;
                float a = 0.64f + 0.36f * Fbm2(x * 3 + 10, y * 3 + 4);
                const float mare = std::clamp((Fbm2(x * 1.5f + 2, y * 1.5f - 1) - 0.48f) * 4.0f, 0.0f, 1.0f);
                a -= 0.34f * mare;                                                     // тёмные моря
                float h = 0.06f * Fbm2(x * 8, y * 8) - 0.03f * mare;
                for (const Crater& c : cr) {
                    const float dx = x - c.x, dy = y - c.y, d = std::sqrt(dx * dx + dy * dy) / c.r;
                    if (d < 1.0f) { h -= c.r * 0.5f * (1 - d * d); a -= 0.05f * (1 - d); }          // чаша
                    else if (d < 1.35f) { const float k = 1 - (d - 1) / 0.35f; h += c.r * 0.18f * k; a += 0.06f * k; } // вал
                    if (c.rays && d > 1.0f && d < 7.0f) {                              // светлые лучи от молодых кратеров
                        const float ang = std::atan2(dy, dx), ray = std::pow(std::max(0.0f, std::sin(ang * 9.0f + Hash2(c.x, c.y) * 6) * 0.5f + 0.5f), 18.0f);
                        a += 0.18f * ray * (1 - (d - 1) / 6.0f);
                    }
                }
                alb[j * kMoonTex + i] = a;
                hgt[j * kMoonTex + i] = h;
            }
        std::vector<float> nrm(kMoonTex * kMoonTex * 4, 0.0f);
        const float bump = 22.0f;
        for (int j = 1; j < kMoonTex - 1; ++j)
            for (int i = 1; i < kMoonTex - 1; ++i) {
                const float x = (i + 0.5f) * 2.0f / kMoonTex - 1, y = (j + 0.5f) * 2.0f / kMoonTex - 1, r2 = x * x + y * y;
                if (r2 > 1) continue;
                const int k = j * kMoonTex + i;
                const float z = std::sqrt(1 - r2);
                const float hx = (hgt[k + 1] - hgt[k - 1]) * bump, hy = (hgt[k + kMoonTex] - hgt[k - kMoonTex]) * bump;
                float n[3] = { x - hx * z, y - hy * z, z };
                const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                nrm[k * 4 + 0] = n[0] / nl; nrm[k * 4 + 1] = n[1] / nl; nrm[k * 4 + 2] = n[2] / nl; nrm[k * 4 + 3] = std::pow(z, 0.3f);
            }
        g_moonAlbedo.swap(alb);
        g_moonHeight.swap(hgt);
        g_moonNormal.swap(nrm);
        g_moonReady = true;
    }
    void MoonTexture(float lightAng) { // освещение: свет выходит из-за Луны справа (0 — полностью сзади)
        if (!g_moonReady || g_moonNormal.empty()) return;
        if (std::fabs(lightAng - g_moonLit) < 0.012f && g_moonTex) return;
        g_moonLit = lightAng;
        float L[3] = { std::sin(lightAng) * 0.95f, -0.32f * std::sin(lightAng), -std::cos(lightAng) };
        const float ln = std::sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
        for (float& v : L) v /= ln;
        const Theme::Color acc = Theme::Accent();
        std::vector<unsigned char> px(kMoonTex * kMoonTex * 4, 0);
        for (int j = 1; j < kMoonTex - 1; ++j)
            for (int i = 1; i < kMoonTex - 1; ++i) {
                const float x = (i + 0.5f) * 2.0f / kMoonTex - 1, y = (j + 0.5f) * 2.0f / kMoonTex - 1, r2 = x * x + y * y;
                if (r2 > 1) continue;
                unsigned char* o = &px[(j * kMoonTex + i) * 4];
                const int k = j * kMoonTex + i;
                const float z = std::sqrt(1 - r2), al = g_moonAlbedo[k];
                const float* n = &g_moonNormal[k * 4];                                    // нормаль сферы + рельеф (посчитана заранее)
                const float lam = std::max(0.0f, n[0] * L[0] + n[1] * L[1] + n[2] * L[2]);
                const float limb = n[3];                                                 // к краю темнее
                const float lit = std::min(1.0f, al * (lam * 1.75f * limb + 0.045f * limb)); // + пепельный свет
                const float rim = std::pow(1 - z, 6.0f) * std::max(0.0f, -L[2]) * std::max(0.0f, x) * 0.9f; // обод в контровом свете
                float c[3] = { 20 + (236 - 20) * lit, 17 + (232 - 17) * lit, 31 + (250 - 31) * lit };
                c[0] += (acc.r * 0.6f + 120 - c[0]) * std::min(1.0f, rim); c[1] += (acc.g * 0.6f + 110 - c[1]) * std::min(1.0f, rim); c[2] += (255 - c[2]) * std::min(1.0f, rim);
                const float edge = std::clamp((1 - std::sqrt(r2)) * kMoonTex * 0.75f, 0.0f, 1.0f);
                o[0] = static_cast<unsigned char>(std::clamp(c[2], 0.0f, 255.0f)); // BGRA
                o[1] = static_cast<unsigned char>(std::clamp(c[1], 0.0f, 255.0f));
                o[2] = static_cast<unsigned char>(std::clamp(c[0], 0.0f, 255.0f));
                o[3] = static_cast<unsigned char>(255 * edge);
            }
        if (g_moonTex) static_cast<IUnknown*>(g_moonTex)->Release();
        g_moonTex = Graphics::CreateTexture(px.data(), kMoonTex, kMoonTex);
    }

    void SplashStar(ImDrawList* dl, ImVec2 c, float r, float alpha, float rot, Theme::Color tint) { // 4-лучевая звезда с ореолом
        if (r < 0.3f || alpha <= 0.0f) return;
        Theme::SoftBlob(dl, c, ImVec2(r * 2.6f, r * 2.6f), tint.WithAlpha(0.45f * alpha), 12);
        const float cr = std::cos(rot), sr = std::sin(rot);
        for (int i = 0; i < 64; ++i) { // астроида: лучи тонкие, стороны вогнутые
            const float a = 6.2831853f * i / 64.0f, ca = std::cos(a), sa = std::sin(a);
            const float x = r * ca * ca * ca, y = r * sa * sa * sa;
            dl->PathLineTo(ImVec2(c.x + x * cr - y * sr, c.y + x * sr + y * cr));
        }
        dl->PathFillConcave(Theme::Color{ 250, 246, 255 }.WithAlpha(alpha));
        if (r > Theme::Px(4)) { // тонкие лучи-блики по диагоналям и горячее ядро
            for (int k = 0; k < 2; ++k) {
                const float a = rot + 0.785398f + k * 1.5708f, ca = std::cos(a), sa = std::sin(a), L = r * 1.9f;
                dl->AddLine(ImVec2(c.x - ca * L, c.y - sa * L), ImVec2(c.x + ca * L, c.y + sa * L), tint.WithAlpha(0.22f * alpha), Theme::Px(1.0f));
            }
            Theme::SoftBlob(dl, c, ImVec2(r * 0.55f, r * 0.55f), Theme::Color{ 255, 255, 255 }.WithAlpha(0.6f * alpha), 8);
        }
    }

    void DrawSplash(ImVec2 screen, float dt) {
        if (!g_splashFrozen) g_splash += std::min(dt, 0.05f);
        if (!g_moonStarted.exchange(true)) std::thread(BuildMoon).detach(); // рельеф Луны — в фоне, пока летят звёзды
        const float t = g_splash;
        const auto clamp01 = [](float x) { return std::clamp(x, 0.0f, 1.0f); };
        const auto seg = [&](float x, float a, float b) { return clamp01((x - a) / (b - a)); };
        const auto eio = [&](float x) { x = clamp01(x); return x < 0.5f ? 16 * x * x * x * x * x : 1 - std::pow(-2 * x + 2, 5.0f) / 2; };
        const auto eo = [&](float x) { return 1 - std::pow(1 - clamp01(x), 4.0f); };
        const auto smooth = [&](float x) { x = clamp01(x); return x * x * (3.0f - 2.0f * x); };
        const int stage = SplashStage();
        // прогресс: не обгоняет время и настоящую загрузку
        const float real = (stage == 3 || t > kSplashMax - 1.2f) ? 1.0f : stage == 2 ? 0.8f : stage == 1 ? 0.55f : 0.35f; // голос догрузится уже на главной — полоску дотягиваем до конца
        const float goal = std::min(real, t / kSplashMinTotal); // полоска: не быстрее анимации и не быстрее загрузки
        if (g_splashFrozen) g_splashP = clamp01(t / kSplashMinTotal);
        else g_splashP += (goal - g_splashP) * Theme::Ease(std::min(dt, 0.05f), 6.0f);
        if (!g_splashFrozen && g_splashP > 0.995f && g_splashDoneAt < 0.0f) g_splashDoneAt = t;
        if (!g_splashFrozen && g_splashOut < 0.0f && ((g_splashDoneAt >= 0.0f && t > g_splashDoneAt + 0.35f) || t >= kSplashMax)) g_splashOut = t;
        const float out = g_splashOut < 0.0f ? 0.0f : smooth((t - g_splashOut) / kSplashFade), fade = 1.0f - out;
        if (fade <= 0.0f) { // заставка ушла: освобождаем Луну (было: освобождали, пока она ещё догасала, и следующий кадр читал пустой массив — падение)
            if (g_moonReady.exchange(false)) {
                if (g_moonTex) static_cast<IUnknown*>(g_moonTex)->Release();
                g_moonTex = nullptr;
                std::vector<float>().swap(g_moonAlbedo); std::vector<float>().swap(g_moonHeight); std::vector<float>().swap(g_moonNormal);
            }
            return;
        }
        const float P = g_splashP;

        ImDrawList* dl = ImGui::GetForegroundDrawList();
        const Theme::Color bgColor = Theme::Background(1).Mix(Theme::Background(0), 0.5f), accent = Theme::Accent();
        const Theme::Color blu = Theme::Tone(Theme::ToneId::Blu), ros = Theme::Tone(Theme::ToneId::Ros);
        const auto pal = [&](float u) { // перелив по кольцу: акцент → голубой → розовый → акцент
            u = u - std::floor(u);
            const float k = u * 3.0f; const int i = static_cast<int>(k); const float f = k - i, e = f * f * (3 - 2 * f);
            const Theme::Color cs[4] = { accent, blu, ros, accent };
            return cs[i].Mix(cs[i + 1], e);
        };
        const auto ink = [&](float a) { return (Theme::kInk & ~IM_COL32_A_MASK) | (static_cast<ImU32>(clamp01(a) * ((Theme::kInk >> IM_COL32_A_SHIFT) & 0xFF)) << IM_COL32_A_SHIFT); };
        dl->AddRectFilled(ImVec2(0, 0), screen, bgColor.WithAlpha(fade)); // ровный фон темы закрывает главную
        const int v0 = dl->VtxBuffer.Size;

        const float S = std::min(screen.y * 0.42f, Px(300));
        const ImVec2 c(std::round(screen.x * 0.5f), std::round(screen.y * 0.42f));
        const float R = S * 0.26f, rx = S * 0.44f, ry = S * 0.115f, tilt = -0.34f, ct = std::cos(tilt), st = std::sin(tilt);
        const auto ring = [&](float u) { const float a = u * 6.2831853f, x = std::cos(a) * rx, y = std::sin(a) * ry; return ImVec2(c.x + x * ct - y * st, c.y + x * st + y * ct); };
        const float hue = t * 0.05f;
        const float breathe = 0.5f + 0.5f * std::sin(t * 2.2f); // ждём загрузку — тихое «дыхание»

        // своя шкала анимации (по времени): этапы внахлёст, мягкие кривые (smootherstep) — без рывков
        const auto sm = [&](float x) { x = clamp01(x); return x * x * x * (x * (x * 6 - 15) + 10); };
        const float A = t;
        const float pStars = sm(seg(A, 0.05f, 1.0f));
        const float pMove = sm(seg(A, 0.7f, 1.95f));   // звёзды долетают до мест…
        const float pRing = sm(seg(A, 1.95f, 2.95f));  // …и только потом прочерчивают кольцо (раньше начинали раньше — был рывок)
        const float pMoon = sm(seg(A, 1.9f, 2.7f));
        const float pLight = sm(seg(A, 2.35f, 3.8f));
        const float pText = seg(A, 3.2f, 4.3f);
        const float pEnd = sm(seg(A, 3.95f, 4.6f));
        const float idle = std::max(0.0f, A - 4.6f); // ждём загрузку — по кольцу бегут огоньки

        // мягкое свечение фона и корона Луны
        Theme::SoftBlob(dl, c, ImVec2(screen.x * 0.42f, screen.y * 0.42f), accent.WithAlpha((Theme::Light() ? 0.08f : 0.13f) * pStars), 16);
        if (pMoon > 0.0f) Theme::SoftBlob(dl, ImVec2(c.x + R * 0.2f, c.y - R * 0.15f), ImVec2(R * 2.3f, R * 2.3f), pal(hue).WithAlpha((0.22f + 0.12f * pLight) * pMoon), 16);

        // звёзды: старт — треугольник над центром; две летят к концам кольца (u = 0 и 0.5), третья — в центр
        const float spin = 0.35f * A * (1.0f - pMove) + 0.35f * 0.7f * pMove; // вращение плавно затихает, когда звёзды трогаются
        const float startR = S * (0.30f + 0.06f * (1.0f - pStars));
        const auto polar = [&](float ang, float rad) { return ImVec2(c.x + std::cos(ang) * rad, c.y + std::sin(ang) * rad); };
        const auto spiral = [&](float a0, float r0, ImVec2 target, float k) { // по спирали: угол и радиус меняются вместе
            const float a1 = std::atan2(target.y - c.y, target.x - c.x), r1 = std::hypot(target.x - c.x, target.y - c.y);
            const float ref = a0 - spin + 0.35f * 0.7f;       // угол на момент старта — постоянный, дуга не перескакивает
            float da = a1 - ref; while (da > 3.14159265f) da -= 6.2831853f; while (da < -3.14159265f) da += 6.2831853f;
            if (da < 0.0f) da += 6.2831853f;                  // всегда против часовой — в ту же сторону, куда вращались
            da = da * 0.5f + 6.2831853f * 0.2f;               // мягкая дуга, а не прямая
            const float fix = a1 - (a0 + da), wrap = fix - std::round(fix / 6.2831853f) * 6.2831853f; // к концу — точно в цель
            return polar(a0 + (da + wrap) * k, r0 + (r1 - r0) * k);
        };
        const float angA = spin + 2.6180f, angB = spin + 0.5236f, angC = spin - 1.5708f; // 150°, 30°, −90°
        const ImVec2 endA = ring(0.0f), endB = ring(0.5f);
        const auto pathA = [&](float k) { return spiral(angA, startR, endA, k); };
        const auto pathB = [&](float k) { return spiral(angB, startR, endB, k); };
        // кольцо: две звезды прочерчивают по половине, спереди толще и ярче
        const auto ringK = [&](float u, float k) { const float a = u * 6.2831853f, x = std::cos(a) * rx * k, y = std::sin(a) * ry * k; return ImVec2(c.x + x * ct - y * st, c.y + x * st + y * ct); };
        // Кольцо (его просьба: лучше и красивее появление): плоское кольцо как у Сатурна — плотные и прозрачные полосы,
        // щель Кассини и узкая щель у края; сторона к свету (справа) ярче, часть за Луной — в её тени.
        // Появление: две звезды прочерчивают тонкую линию орбиты, потом из неё кольцо раскрывается вширь (внутрь и наружу),
        // по нему проходит волна света; линия остаётся яркой кромкой.
        const float pBand = sm(seg(A, 2.55f, 3.5f));
        const auto profile = [](float r) { // плотность кольца поперёк, r: 0 — внутренний край, 1 — внешний
            float d = 0.0f;
            if (r < 0.14f) d = 0.22f + 0.1f * std::sin(r * 140.0f);                                  // тонкое внутреннее (C)
            else if (r < 0.56f) d = 0.78f + 0.16f * std::sin(r * 95.0f) + 0.06f * std::sin(r * 310.0f); // плотное (B) с ринглетами
            else if (r < 0.62f) d = 0.05f;                                                           // щель Кассини
            else if (r < 0.96f) d = (std::fabs(r - 0.86f) < 0.012f ? 0.08f : 0.55f + 0.08f * std::sin(r * 120.0f)); // внешнее (A) и щель Энке
            else d = 0.85f;                                                                          // яркий тонкий край
            return d;
        };
        const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
        const auto band = [&](float u0, float u1, bool front) {
            if (pBand <= 0.0f || u1 <= u0) return;
            const float kIn = 1.0f - 0.22f * pBand, kOut = 1.0f + 0.10f * pBand;          // раскрывается из линии орбиты
            const int nu = std::max(2, static_cast<int>((u1 - u0) * 180)), nr = 26;
            const int base = static_cast<int>(dl->_VtxCurrentIdx);
            dl->PrimReserve(nu * nr * 6, (nu + 1) * (nr + 1));
            for (int i = 0; i <= nu; ++i) {
                const float u = u0 + (u1 - u0) * i / nu, ang = u * 6.2831853f;
                const ImVec2 dir = ImVec2(std::cos(ang) * ct - std::sin(ang) * 0.26f * st, std::cos(ang) * st + std::sin(ang) * 0.26f * ct);
                const float lit = 0.55f + 0.45f * std::max(0.0f, dir.x);                      // справа свет
                const bool shadow = !front && dir.x < 0.0f && std::fabs(std::sin(ang)) > 0.2f;   // за Луной слева — её тень
                const float wave = 1.0f + 0.9f * std::exp(-std::pow((u - pBand * 1.1f) * 7.0f, 2.0f)) * (1.0f - pBand * pBand); // волна света при раскрытии
                for (int j = 0; j <= nr; ++j) {
                    const float r = j / static_cast<float>(nr), k = kIn + (kOut - kIn) * r;
                    const float dens = profile(r) * (front ? 1.0f : 0.55f) * lit * wave * (shadow ? 0.35f : 1.0f);
                    const Theme::Color col = Theme::Color{ 236, 232, 255 }.Mix(pal(u * 0.5f + r * 0.25f + hue), 0.35f + 0.4f * std::fabs(r - 0.35f));
                    dl->PrimWriteVtx(ringK(u, k), white, col.WithAlpha(std::min(1.0f, dens * 0.85f) * std::sqrt(pBand)));
                }
            }
            for (int i = 0; i < nu; ++i)
                for (int j = 0; j < nr; ++j) {
                    const int a0 = base + i * (nr + 1) + j, a1 = a0 + 1, b0 = a0 + nr + 1, b1 = b0 + 1;
                    dl->PrimWriteIdx(static_cast<ImDrawIdx>(a0)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(b0)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(b1));
                    dl->PrimWriteIdx(static_cast<ImDrawIdx>(a0)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(b1)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(a1));
                }
        };
        const auto arc = [&](float u0, float u1, bool front) { // линия орбиты, которую прочерчивают звёзды; после раскрытия — тонкая кромка
            if (u1 <= u0) return;
            band(u0, u1, front);
            const int n = std::max(2, static_cast<int>((u1 - u0) * 200));
            const float keep = 1.0f - 0.55f * pBand;
            for (int i = 0; i < n; ++i) {
                const float a0 = u0 + (u1 - u0) * i / n, a1 = u0 + (u1 - u0) * (i + 1) / n;
                const Theme::Color col = pal(a0 * 0.5f + hue).Mix(Theme::Color{ 255, 255, 255 }, 0.35f);
                const float w = front ? Px(1.8f) : Px(1.1f);
                dl->AddLine(ring(a0), ring(a1), col.WithAlpha((front ? 0.16f : 0.06f) * keep), w * 5.0f);
                dl->AddLine(ring(a0), ring(a1), col.WithAlpha((front ? 0.95f : 0.45f) * keep), w);
            }
            if (front && pBand > 0.5f) for (int k = 0; k < 18; ++k) { // искры в кольце
                const float u = u0 + std::fmod(Hash2(k, 7.0f) + t * (0.02f + 0.02f * Hash2(k, 8.0f)), 1.0f) * (u1 - u0);
                const float tw = 0.5f + 0.5f * std::sin(t * (3 + k) + k);
                dl->AddCircleFilled(ringK(u, 0.8f + 0.3f * Hash2(k, 9.0f)), Px(1.0f), Theme::Color{ 255, 255, 255 }.WithAlpha(0.5f * tw * (pBand - 0.5f) * 2.0f), 6);
            }
        };
        const float trA = 0.5f * pRing, trB = 0.5f + 0.5f * pRing;
        arc(0.5f, trB, false); // задняя половина — под Луной
        // Луна вспыхивает из третьей звезды
        if (pMoon > 0.0f) {
            MoonTexture(0.15f + 1.25f * pLight);
            const float r = R * sm(seg(A, 1.95f, 2.7f));
            if (g_moonTex && r > 1.0f) dl->AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(g_moonTex))), ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r),
                                                    ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, static_cast<int>(255 * pMoon)));
            if (pLight > 0.0f) { // тень кольца на Луне — тонкая тёмная полоса под передней дугой
                dl->PushClipRect(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), true);
                for (int i = 0; i < 40; ++i) {
                    const ImVec2 p0 = ring(i / 80.0f), p1 = ring((i + 1) / 80.0f);
                    const float d0 = std::hypot(p0.x - c.x, p0.y + S * 0.02f - c.y), d1 = std::hypot(p1.x - c.x, p1.y + S * 0.02f - c.y);
                    if (d0 < r && d1 < r) dl->AddLine(ImVec2(p0.x, p0.y + S * 0.02f), ImVec2(p1.x, p1.y + S * 0.02f), IM_COL32(4, 3, 10, static_cast<int>(110 * pLight)), S * 0.018f);
                }
                dl->PopClipRect();
            }
        }
        { // третья звезда — по спирали в центр, вспыхивает, из вспышки — Луна
            const float a1 = angC, r1 = startR * (1.0f - pMove);
            const ImVec2 p = polar(a1 + 6.2831853f * 0.35f * pMove, r1);
            const float flash = std::exp(-std::pow((A - 2.0f) / 0.16f, 2.0f));
            const float twinkle = 0.85f + 0.15f * std::sin(A * 7.0f + 1.0f);
            const float a = pStars * twinkle * (1.0f - sm(seg(A, 1.95f, 2.3f))) + flash * 0.9f;
            SplashStar(dl, p, S * (0.055f * (0.5f + 0.5f * pStars) + 0.035f * pMove + 0.13f * flash), a, spin + pMove * 1.5708f, pal(0.66f + hue));
        }
        arc(0.0f, trA, true); // передняя половина — поверх Луны
        { // звёзды-кометы: шлейф по пути
            const float fadeS = 1.0f - sm(seg(A, 2.8f, 3.4f));
            const float tw = 0.85f + 0.15f * std::sin(A * 6.0f);
            const ImVec2 posA = pRing > 0.0f ? ring(trA) : pathA(pMove);
            const ImVec2 posB = pRing > 0.0f ? ring(trB) : pathB(pMove);
            for (int k = 8; k >= 1; --k) { // шлейф: точки по уже пройденному пути
                const float back = k * 0.018f;
                const ImVec2 ta = pRing > 0.0f ? ring(std::max(0.0f, trA - back)) : pathA(std::max(0.0f, pMove - back * 1.5f));
                const ImVec2 tb = pRing > 0.0f ? ring(std::max(0.5f, trB - back)) : pathB(std::max(0.0f, pMove - back * 1.5f));
                const float tail = pMove > 0.01f ? 1.0f : 0.0f;
                SplashStar(dl, ta, S * 0.018f * (1 - k / 9.0f), tail * pStars * fadeS * 0.35f * (1 - k / 9.0f), 0, pal(hue));
                SplashStar(dl, tb, S * 0.018f * (1 - k / 9.0f), tail * pStars * fadeS * 0.35f * (1 - k / 9.0f), 0, pal(0.33f + hue));
            }
            const float grow = 0.5f + 0.5f * pStars;
            SplashStar(dl, posA, S * 0.045f * grow, pStars * fadeS * tw, spin + trA * 6.0f, pal(hue));
            SplashStar(dl, posB, S * 0.045f * grow, pStars * fadeS * (1.7f - tw), spin + trB * 6.0f, pal(0.33f + hue));
        }
        { // искра на кольце в конце
            const float glint = std::exp(-std::pow((A - 4.2f) / 0.22f, 2.0f));
            SplashStar(dl, ring(0.06f), S * (0.035f * pEnd + 0.08f * glint), std::max(pEnd, glint), 0, pal(0.15f + hue));
            if (idle > 0.0f) for (int k = 0; k < 2; ++k) { // ждём загрузку: два огонька бегут по передней дуге
                const float u = std::fmod(idle * 0.18f + k * 0.5f, 1.0f) * 0.5f;
                SplashStar(dl, ring(u), S * 0.022f, std::min(1.0f, idle * 2.0f) * std::sin(u * 6.2831853f), 0, pal(u + hue));
            }
        }

        // «ZAVIRIA»: буквы по очереди снизу вверх; A и I — переливом и тонкой чертой (тихий акцент на AI)
        const char* word = "ZAVIRIA";
        const bool accentLetter[7] = { false, true, false, true, false, false, false };
        const float fs = std::max(Px(18), S * 0.11f), track = fs * 0.32f, ty = c.y + S * 0.48f;
        float tw = 0;
        for (int i = 0; i < 7; ++i) { const char ch[2] = { word[i], 0 }; tw += Theme::semibold->CalcTextSizeA(fs, FLT_MAX, 0.0f, ch).x + (i < 6 ? track : 0.0f); }
        float x = c.x - tw * 0.5f;
        for (int i = 0; i < 7; ++i) {
            const char ch[2] = { word[i], 0 };
            const float cw = Theme::semibold->CalcTextSizeA(fs, FLT_MAX, 0.0f, ch).x;
            const float k = eio(seg(pText, i * 0.08f, 0.5f + i * 0.08f));
            if (k > 0.0f) {
                const ImVec2 at(x, ty + (1.0f - k) * Px(10));
                if (accentLetter[i]) {
                    const int s0 = dl->VtxBuffer.Size;
                    dl->AddText(Theme::semibold, fs, at, IM_COL32(255, 255, 255, static_cast<int>(255 * k)), ch); // прозрачность — как у соседних букв (градиент её сохраняет)
                    const Theme::Color base = Theme::Light() ? Theme::Color{ 30, 28, 40 } : Theme::Color{ 238, 236, 245 }; // тихий акцент: лишь оттенок
                    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, s0, dl->VtxBuffer.Size, at, ImVec2(at.x + cw, at.y + fs), base.Mix(pal(hue), 0.45f).WithAlpha(k), base.Mix(pal(0.33f + hue), 0.45f).WithAlpha(k));
                    const float u = eo(seg(pText, 0.6f, 1.0f));
                    const float ux = at.x + cw * 0.2f, uw = cw * 0.6f;
                    dl->AddRectFilled(ImVec2(ux, ty + fs * 1.14f), ImVec2(ux + uw * u, ty + fs * 1.14f + Px(1.0f)), pal(0.2f + hue).WithAlpha(0.45f * u), Px(1));
                } else dl->AddText(Theme::semibold, fs, at, ink(k), ch);
            }
            x += cw + track;
        }

        // полоска загрузки: тонкий трек с отметками этапов, заливка переливом, ползунок — звезда со шлейфом
        {
            const float w = std::min(Px(240), screen.x * 0.5f), h = Px(2);
            const ImVec2 a(std::round(c.x - w * 0.5f), std::round(ty + fs * 1.6f + Px(26))), b(a.x + w, a.y + h);
            const float show = smooth(t / 0.5f);
            dl->AddRectFilled(a, b, ink(0.10f * show), h);
            const float marks[5] = { 0.10f, 0.30f, 0.40f, 0.70f, 0.85f };  // этапы его раскадровки
            for (float m : marks) {
                const bool passed = P >= m;
                dl->AddCircleFilled(ImVec2(a.x + w * m, a.y + h * 0.5f), Px(passed ? 2.0f : 1.4f), passed ? pal(m + hue).WithAlpha(show) : ink(0.25f * show), 10);
            }
            const float fx = a.x + w * P;
            if (P > 0.002f) {
                const int n = 24; // перелив по длине заливки
                for (int i = 0; i < n; ++i) {
                    const float x0 = a.x + (fx - a.x) * i / n, x1 = a.x + (fx - a.x) * (i + 1) / n;
                    dl->AddRectFilledMultiColor(ImVec2(x0, a.y), ImVec2(x1, b.y), pal(i / float(n) * 0.6f + hue).WithAlpha(show), pal((i + 1) / float(n) * 0.6f + hue).WithAlpha(show),
                                                pal((i + 1) / float(n) * 0.6f + hue).WithAlpha(show), pal(i / float(n) * 0.6f + hue).WithAlpha(show));
                }
                dl->AddRectFilledMultiColor(ImVec2(std::max(a.x, fx - Px(46)), a.y - Px(1)), ImVec2(fx, b.y + Px(1)), pal(hue).WithAlpha(0.0f), pal(0.6f + hue).WithAlpha(0.6f * show),
                                            pal(0.6f + hue).WithAlpha(0.6f * show), pal(hue).WithAlpha(0.0f)); // шлейф
            }
            SplashStar(dl, ImVec2(fx, a.y + h * 0.5f), Px(6.5f) * (1.0f + 0.1f * breathe), show, t * 0.8f, pal(0.6f + hue));
            static const char* kStage[] = { "Просыпаюсь…", "Включаю слух…", "Загружаю голос…", "Почти готово…" };
            const char* label = Lang::Tr(P > 0.99f ? "Готово" : kStage[stage]);
            const float ls = Px(12.5f), lw = Theme::body->CalcTextSizeA(ls, FLT_MAX, 0.0f, label).x;
            dl->AddText(Theme::body, ls, ImVec2(c.x - lw * 0.5f, b.y + Px(14)), ink(0.55f * show), label);
        }

        // уход на главную: всё мягко растворяется и чуть приближается
        if (out > 0.0f) {
            const float zoom = 1.0f + 0.08f * out;
            for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
                ImDrawVert& v = dl->VtxBuffer[i];
                v.pos = ImVec2(c.x + (v.pos.x - c.x) * zoom, c.y + (v.pos.y - c.y) * zoom);
                v.col = (v.col & 0x00FFFFFFu) | (static_cast<ImU32>((v.col >> 24) * fade) << 24);
            }
        }

    }

    struct Layout {
        ImVec2 screen;
        ImVec2 orbCenter;
        float orbRadius;
        float dockTop;
        float dockHeight;
        float dockCenterX = 0; // середина поля ввода (его можно сдвинуть)
        float dockScale = 1;
        float heroY = 0;       // середина крупной надписи
    };

    Mood CurrentMood() {
        if (g_app.speaking) return Mood::Speaking;
        if (g_app.thinking || g_app.transcribing) return Mood::Thinking;
        if (g_app.capturing || g_app.pttArmed) return Mood::Listening;
        return Mood::Idle;
    }

    std::string IdleHint(bool wakeWord) {
        return wakeWord ? "скажи «" + Config::Get().assistant + "» и вопрос — или нажми на сферу" : std::string("нажми на сферу или пробел — и говори");
    }

    // «Поверх всех окон» из настроек → окну (меняем, только когда переключили)
    void ApplyWindowOptions(const Settings& s) {
        static int s_onTop = -1, s_effect = -1;
        if (!g_window) return;
        const int onTop = 0; // главное окно ведёт себя как обычное; поверх других — только оверлеи
        if (onTop != s_onTop) {
            s_onTop = onTop;
            SetWindowPos(g_window, onTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        if (s.windowEffect != s_effect) { // акрил / Mica Windows 11 под прозрачными местами окна
            s_effect = s.windowEffect;
            const int kBackdrop[] = { 1 /* нет */, 2 /* Mica */, 3 /* акрил */ };
            DwmSetWindowAttribute(g_window, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &kBackdrop[std::clamp(s_effect, 0, 2)], sizeof(int));
        }
    }

    // ---------------------------------------------------------------- свои обои
    void SyncWallpaper(const Settings& s) {
        static std::string s_loaded;
        static bool s_first = true;
        if (s_first || s.wallpaper != s_loaded) {
            s_first = false;
            s_loaded = s.wallpaper;
            if (s.wallpaper.empty()) Wallpaper::Unload();
            else Wallpaper::Load(s.wallpaper);
        }
        std::string picked;
        if (!Wallpaper::Picked(picked)) return;
        if (CozyArt::TakePicked(picked)) return; // картинку выбирали для персонажа, а не для обоев
        if (!Wallpaper::Load(picked)) { Caption::Set("не получилось открыть эту картинку"); return; }
        s_loaded = picked;
        Config::Update([&](Settings& x) { x.wallpaper = picked; });
        if (s.autoColors) Wallpaper::ApplyAutoColors(true); // уже включено — просто подстраиваемся под новую картинку
        else Toast::Ask("Поставить автоматическое подстраивание под цвет обоев? (РАБОТАЕТ ТОЛЬКО В АНЕ!)", [] { Wallpaper::ApplyAutoColors(true); });
    }

    // ---------------------------------------------------------------- шапка
    // Логотип и настроение слева
    void DrawBrand(ImDrawList* dl, Mood mood) {
        if (Theme::Aurora()) { // его просьба 28.11: знак и «ZAVIRIA» в углу окна убраны
            (void)mood;
            if (true) return;
            const float logo = Px(20), fs = Px(12.5f);
            const ImVec2 lp(Px(18), std::round((g_titleHeight - logo) * 0.5f));
            const Theme::Color tint = Theme::Light() ? Theme::Color{ 91, 69, 214 } : Theme::Color{ 200, 186, 255 };
            Logo::DrawTintedQuad(dl, lp, ImVec2(lp.x + logo, lp.y), ImVec2(lp.x + logo, lp.y + logo), ImVec2(lp.x, lp.y + logo), tint.WithAlpha(0.9f));
            Theme::TrackedText(dl, Theme::semibold, fs, ImVec2(lp.x + logo + Px(9), lp.y + (logo - fs) * 0.5f - Px(1)), Theme::InkSoft2(), "ZAVIRIA", fs * 0.16f);
            (void)mood;
            return;
        }
        const float pad = Px(22);
        const ImVec2 brand(pad, Px(14));
        const float logoSize = Px(32), logoGap = Px(8);
        const ImVec2 lmin(brand.x - Px(4), brand.y + (Theme::display->LegacySize - logoSize) * 0.5f);
        { // живой 3D-знак вместо плитки (её просьба): медленно поворачивается в пространстве, светится, по поясу бежит огонёк
            const float t = static_cast<float>(ImGui::GetTime());
            const ImVec2 lc(lmin.x + logoSize * 0.5f, lmin.y + logoSize * 0.5f);
            const float S = logoSize * 1.25f; // знак занимает ~0,93 стороны logo-mask — чуть крупнее места плитки
            const float spd = mood == Mood::Idle ? 1.0f : 1.8f; // когда слушает/говорит — живее
            const float yaw = 0.42f * std::sin(t * 0.55f * spd), pitch = 0.18f * std::sin(t * 0.43f * spd + 1.1f), D = S * 3.2f;
            auto P = [&](float u, float v, float w = 0.0f) {
                const float X = (u - 0.5f) * S, Y = (v - 0.5f) * S, Z = w * S;
                const float x1 = X * std::cos(yaw) + Z * std::sin(yaw), z1 = -X * std::sin(yaw) + Z * std::cos(yaw);
                const float y1 = Y * std::cos(pitch) - z1 * std::sin(pitch), z2 = Y * std::sin(pitch) + z1 * std::cos(pitch);
                const float k = D / (D + z2);
                return ImVec2(lc.x + x1 * k, lc.y + y1 * k);
            };
            const Theme::Color lav{ 196, 168, 255 }, pink{ 255, 160, 210 }, blue{ 130, 160, 255 }, white{ 255, 255, 255 };
            const float active = mood == Mood::Idle ? 0.0f : 1.0f;
            const Theme::Color glowCol = lav.Mix(pink, 0.5f + 0.5f * std::sin(t * 0.7f));
            const float breathe = 0.12f + 0.10f * active + 0.05f * std::sin(t * 1.6f);
            const float radii[3] = { 0.0f, logoSize * 0.4f, logoSize * 0.9f };
            const ImU32 cols[3] = { glowCol.WithAlpha(breathe), glowCol.WithAlpha(breathe * 0.45f), glowCol.WithAlpha(0.0f) };
            Visuals::RadialGradient(dl, lc, radii, cols, 3, 32);
            // объём: несколько слоёв знака позади (глубина), спереди — светлый знак
            for (int i = 4; i >= 1; --i) {
                const float w = 0.022f * i;
                const Theme::Color c = blue.Mix(lav, 1.0f - i / 4.0f);
                Logo::DrawTintedQuad(dl, P(0, 0, w), P(1, 0, w), P(1, 1, w), P(0, 1, w), c.WithAlpha(0.55f - 0.08f * i));
            }
            Logo::DrawTintedQuad(dl, P(0, 0), P(1, 0), P(1, 1), P(0, 1), lav.Mix(white, 0.62f + 0.2f * (0.5f + 0.5f * std::sin(t * 1.9f))).WithAlpha(1.0f));
            for (int j = 0; j < 3; ++j) { // три пылинки кружат вокруг знака в 3D
                const float th = t * (0.9f + 0.25f * j) * spd + j * 2.1f, rr = 0.55f + 0.06f * j;
                const ImVec2 q = P(0.5f + rr * std::cos(th), 0.5f + 0.12f * std::sin(th * 1.3f), rr * std::sin(th));
                const float front = std::sin(th) < 0.0f ? 1.0f : 0.4f;
                dl->AddCircleFilled(q, Px(0.9f + 0.3f * front), lav.Mix(white, 0.6f).WithAlpha(0.75f * front), 6);
            }
            // огонёк бежит по поясу (эллипс пояса по logo-mask: центр 0,517/0,506, полуоси 0,466/0,106, наклон −25°)
            const float eu = 0.517f, ev = 0.506f, ea = 0.466f, eb = 0.106f, er = -0.436f;
            for (int j = 0; j < 10; ++j) {
                const float th = t * 1.3f * spd - j * 0.07f, x = ea * std::cos(th), y = eb * std::sin(th);
                const ImVec2 p = P(eu + x * std::cos(er) - y * std::sin(er), ev + x * std::sin(er) + y * std::cos(er), -0.01f);
                const float a = (1.0f - j / 10.0f) * (std::sin(th) > 0.0f ? 1.0f : 0.35f); // за звездой — тусклее
                dl->AddCircleFilled(p, Px(1.6f) * (1.0f - j * 0.07f), pink.Mix(white, 0.6f).WithAlpha(0.9f * a), 8);
            }
        }
        const char* title = "ZAVIRIA";
        Widgets::Text(dl, Theme::display, ImVec2(brand.x + logoSize - Px(4) + logoGap, brand.y), Theme::kInk, title);
        const float brandWidth = logoSize - Px(4) + logoGap + Widgets::TextSize(Theme::display, title).x;

        static const char* kMoodText[] = { "отдыхаю", "слушаю", "думаю", "говорю" };
        const char* label = kMoodText[static_cast<int>(mood)];
        if (mood == Mood::Idle && !g_app.micEnabled) label = "микрофон выключен";
        if (mood == Mood::Thinking && g_app.transcribing) label = "разбираю речь";
        const float pulse = mood == Mood::Idle ? 1.0f : 1.0f + 0.5f * std::fabs(std::sin(g_time * (mood == Mood::Thinking ? 7.0f : 3.5f)));
        const ImVec2 led(brand.x + brandWidth + Px(30), brand.y + Theme::display->LegacySize * 0.55f);
        dl->AddCircleFilled(led, Px(6) * pulse, Palette(0).WithAlpha(0.18f), 16);
        dl->AddCircleFilled(led, Px(3.5f), Palette(0).WithAlpha(1.0f), 16);
        Widgets::Text(dl, Theme::semibold, ImVec2(led.x + Px(10), led.y - Theme::semibold->LegacySize * 0.55f), Theme::kInkMuted, label);
    }

    // ---------------------------------------------------------------- меню в шапке: порядок, названия, что показывать
    // [layout] nav_order=0,1,2,3 · nav_label_N · nav_hide_N · nav_style (0 — значок и текст, 1 — только значки, 2 — только текст)
    struct NavTab { Icon icon; const char* label; };
    const NavTab kNavTabs[] = { { Icon::Home, "Главная" }, { Icon::Flow, "Сценарии" }, { Icon::Grid, "Процессы" }, { Icon::Gear, "Настройки" } };
    constexpr int kNavCount = 4;
    struct NavConfig { int order[kNavCount] = { 0, 1, 2, 3 }; bool hidden[kNavCount] = {}; std::string labels[kNavCount]; int style = 0; char edit[64] = ""; bool loaded = false; };
    NavConfig g_nav;

    void LoadNav() {
        if (g_nav.loaded) return;
        g_nav.loaded = true;
        const std::string order = Config::Value("layout", "nav_order", "0,1,2,3");
        int used[kNavCount] = {}, n = 0;
        for (size_t i = 0; i < order.size() && n < kNavCount; ++i)
            if (order[i] >= '0' && order[i] < '0' + kNavCount && !used[order[i] - '0']) { used[order[i] - '0'] = 1; g_nav.order[n++] = order[i] - '0'; }
        for (int t = 0; t < kNavCount && n < kNavCount; ++t) if (!used[t]) g_nav.order[n++] = t; // забытые — в конец
        for (int t = 0; t < kNavCount; ++t) {
            g_nav.labels[t] = Config::Value("layout", ("nav_label_" + std::to_string(t)).c_str(), "");
            g_nav.hidden[t] = t != 3 && Config::Value("layout", ("nav_hide_" + std::to_string(t)).c_str(), "0") == "1"; // настройки не прячем
        }
        g_nav.style = std::clamp(std::atoi(Config::Value("layout", "nav_style", "0").c_str()), 0, 2);
    }

    void SaveNav() {
        std::string order;
        for (int i = 0; i < kNavCount; ++i) order += (i ? "," : "") + std::to_string(g_nav.order[i]);
        Config::SetValue("layout", "nav_order", order);
        for (int t = 0; t < kNavCount; ++t) {
            Config::SetValue("layout", ("nav_label_" + std::to_string(t)).c_str(), g_nav.labels[t]);
            Config::SetValue("layout", ("nav_hide_" + std::to_string(t)).c_str(), g_nav.hidden[t] ? "1" : "0");
        }
        Config::SetValue("layout", "nav_style", std::to_string(g_nav.style));
    }

    std::string NavLabel(int tab) { return g_nav.labels[tab].empty() ? kNavTabs[tab].label : g_nav.labels[tab]; }

    std::vector<int> g_navVisible; // какие вкладки нарисованы (номера вкладок по порядку) — для правки

    void MoveNavTab(int from, int to) { // from/to — места среди видимых
        if (from < 0 || to < 0 || from >= static_cast<int>(g_navVisible.size()) || to >= static_cast<int>(g_navVisible.size())) return;
        std::vector<int> order(g_nav.order, g_nav.order + kNavCount);
        const int tab = g_navVisible[from], other = g_navVisible[to];
        order.erase(std::find(order.begin(), order.end(), tab));
        auto at = std::find(order.begin(), order.end(), other);
        order.insert(to > from ? at + 1 : at, tab);
        std::copy(order.begin(), order.end(), g_nav.order);
        SaveNav();
    }

    int OpenTab() { return SettingsPage::IsOpen() ? 3 : ProcessesPage::IsOpen() ? 2 : ScenariosPage::IsOpen() ? 1 : 0; }
    void OpenNavTab(int place); // ниже: тот же переход, что и по щелчку по вкладке

    void NavTabMenu(int place) {
        if (place < 0 || place >= static_cast<int>(g_navVisible.size())) return;
        const int tab = g_navVisible[place];
        if (ImGui::IsWindowAppearing()) snprintf(g_nav.edit, sizeof(g_nav.edit), "%s", NavLabel(tab).c_str());
        ImGui::TextDisabled("название вкладки");
        ImGui::SetNextItemWidth(Px(200));
        if (ImGui::InputTextWithHint("##navLabel", kNavTabs[tab].label, g_nav.edit, sizeof(g_nav.edit))) {
            const std::string text = Text::Trim(g_nav.edit);
            g_nav.labels[tab] = text == kNavTabs[tab].label ? std::string() : text;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) SaveNav();
        if (tab != 3) {
            bool shown = !g_nav.hidden[tab];
            if (Widgets::Check("показывать вкладку", &shown)) { g_nav.hidden[tab] = !shown; SaveNav(); ImGui::CloseCurrentPopup(); }
        } else {
            ImGui::TextDisabled("«Настройки» не прячется — иначе не выключить правку");
        }
        ImGui::Separator();
        ImGui::TextDisabled("все вкладки");
        static const char* kStyles[] = { "значок и текст", "только значки", "только текст" };
        for (int s = 0; s < 3; ++s)
            if (Widgets::Radio(kStyles[s], g_nav.style == s)) { g_nav.style = s; SaveNav(); }
        ImGui::Separator();
        if (ImGui::Button("вернуть меню как было")) {
            for (int t = 0; t < kNavCount; ++t) { g_nav.order[t] = t; g_nav.hidden[t] = false; g_nav.labels[t].clear(); }
            g_nav.style = 0;
            SaveNav();
            ImGui::CloseCurrentPopup();
        }
    }

    // Меню по центру: Главная · Сценарии · Процессы · Настройки, выбранная вкладка подсвечена и подсветка плавно переезжает.
    // В «Полной кастомизации» остров двигается и растягивается, вкладки переставляются и переименовываются.
    std::string FitText(ImFont* font, float size, const std::string& text, float width) {
        if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x <= width) return text;
        std::string out = text;
        while (!out.empty() && font->CalcTextSizeA(size, FLT_MAX, 0.0f, (out + "…").c_str()).x > width) {
            while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) out.pop_back(); // байты продолжения
            if (!out.empty()) out.pop_back(); // и сам символ
        }
        return out + "…";
    }

    void DrawNavigation(ImDrawList* dl, const Layout& L, float dt) {
        LoadNav();
        const int open = OpenTab();
        struct Tab { Icon icon; std::string label; int id; };
        std::vector<Tab> tabs;
        for (int i = 0; i < kNavCount; ++i) {
            const int id = g_nav.order[i];
            if (!g_nav.hidden[id] || id == open) tabs.push_back({ kNavTabs[id].icon, NavLabel(id), id });
        }
        g_navVisible.clear();
        for (const Tab& t : tabs) g_navVisible.push_back(t.id);
        const int kCount = static_cast<int>(tabs.size());
        int selected = 0;
        for (int i = 0; i < kCount; ++i) if (tabs[i].id == open) selected = i;
        const float scale = HomeLayout::Scale("nav");
        const ImVec2 shift = HomeLayout::Shift("nav", L.screen);
        const bool minimal = Theme::Aurora();
        ImFont* navFont = minimal ? Theme::semibold : Theme::title;
        const float fontSize = minimal ? Px(14) * scale : Theme::title->LegacySize * 0.92f * scale;
        auto textWidth = [&](const std::string& t) { return navFont->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, t.c_str()).x; };

        // меню — таблетка по центру шапки: значок и жирная подпись, выбранная вкладка — на светлой подложке
        Theme::railWidth = 0.0f;
        const bool showIcon = g_nav.style != 2, showText = g_nav.style != 1;
        const float iconSize = (minimal ? Px(14) : Px(16)) * scale, gap = Px(8) * scale, padX = (minimal ? Px(13) : Px(16)) * scale, height = (minimal ? Px(32) : Px(36)) * scale; // по его примеру: просторнее, значки крупнее
        auto tabWidth = [&](const Tab& t, bool compact) {
            if (compact || !showText) return height;
            return padX * 2 + (showIcon ? iconSize + gap : 0.0f) + textWidth(Lang::Tr(t.label.c_str()));
        };
        float full = 0.0f;
        for (const Tab& t : tabs) full += tabWidth(t, false);
        const bool compact = showText && showIcon && full + Px(8) > L.screen.x - Px(520) && !HomeLayout::Moved("nav");
        std::vector<float> widths(kCount);
        float total = Px(10) * scale;
        for (int i = 0; i < kCount; ++i) { widths[i] = tabWidth(tabs[i], compact); total += widths[i]; }
        const ImVec2 pos(std::round(L.screen.x * 0.5f - total * 0.5f + shift.x), std::round((g_titleHeight - height - Px(10) * scale) * 0.5f + Px(6) + shift.y));
        g_navMin = pos;
        g_navMax = ImVec2(pos.x + total, pos.y + height + Px(8) * scale);
        const float margin = Px(14);
        ImGui::SetNextWindowPos(ImVec2(g_navMin.x - margin, g_navMin.y - margin));
        ImGui::SetNextWindowSize(ImVec2(g_navMax.x - g_navMin.x + margin * 2, g_navMax.y - g_navMin.y + margin * 2));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##navBar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleVar();
        // меню всегда поверх страницы: иначе окно главной его накрывает и кнопки не нажимаются
        if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        dl = ImGui::GetWindowDrawList();
        if (minimal) { // тихая капсула: дымка 5 % и тонкая линия (светлая — плотная серая поверхность)
            dl->AddRectFilled(g_navMin, g_navMax, Theme::Light() ? IM_COL32(250, 250, 251, 255) : IM_COL32(255, 255, 255, 13), (g_navMax.y - g_navMin.y) * 0.5f);
            dl->AddRect(g_navMin, g_navMax, Theme::Line(), (g_navMax.y - g_navMin.y) * 0.5f, 0, Px(1));
        } else {
        Theme::Plate(dl, g_navMin, g_navMax, Theme::Surface(0.55f), (g_navMax.y - g_navMin.y) * 0.5f);
        dl->AddRect(g_navMin, g_navMax, Theme::Overlay(16), (g_navMax.y - g_navMin.y) * 0.5f, 0, Px(1)); // тонкая светлая кромка, как у примера
        }
        HomeLayout::Report("nav", "меню", ImVec2(g_navMin.x - Px(6), g_navMin.y - Px(4)), ImVec2(g_navMax.x + Px(6), g_navMax.y + Px(4)), HomeLayout::kBoth);

        float x = pos.x + Px(5) * scale;
        float selectedX = x;
        for (int i = 0; i < selected; ++i) selectedX += widths[i];
        if (g_navX < 0) g_navX = selectedX, g_navW = widths[selected];
        const float k = Theme::Ease(dt, 9.0f);
        g_navX += (selectedX - g_navX) * k;
        g_navW += (widths[selected] - g_navW) * k;
        const ImVec2 hiMin(g_navX, pos.y + Px(5) * scale), hiMax(g_navX + g_navW, pos.y + Px(5) * scale + height);
        if (minimal && Theme::Light()) { // светлая: выбранная — плотная поверхность с тенью
            Theme::SoftShadow(dl, hiMin, hiMax, height * 0.5f, Px(1), Px(6), Theme::ShadowColor(1.6f));
            dl->AddRectFilled(hiMin, hiMax, IM_COL32(250, 250, 251, 255), height * 0.5f);
            dl->AddRect(hiMin, hiMax, Theme::Line(), height * 0.5f, 0, Px(1));
        } else if (minimal) dl->AddRectFilled(hiMin, hiMax, Theme::AccentSoft(), height * 0.5f); // тёмная: мягкая подложка акцента
        else {
        dl->AddRectFilled(hiMin, hiMax, Theme::Overlay(16), height * 0.5f); // выбранная — мягкая светлая таблетка с кромкой
        dl->AddRect(hiMin, hiMax, Theme::Overlay(22), height * 0.5f, 0, Px(1));
        }

        static float s_hover[kNavCount] = {};
        for (int i = 0; i < kCount; ++i) {
            const ImVec2 a(x, pos.y + Px(5) * scale), b(x + widths[i], pos.y + Px(5) * scale + height);
            HomeLayout::ReportChild("nav", i, a, b, { MoveNavTab, NavTabMenu, OpenNavTab });
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(i);
            const bool clicked = ImGui::InvisibleButton("##tab", ImVec2(widths[i], height));
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            s_hover[i] += ((hovered ? 1.0f : 0.0f) - s_hover[i]) * Theme::Ease(dt, 9.9f);
            if (s_hover[i] > 0.01f && i != selected) dl->AddRectFilled(a, b, Theme::Overlay(static_cast<int>(12 * s_hover[i])), height * 0.5f);
            if ((compact || !showText) && hovered) Widgets::Tooltip("%s", Lang::Tr(tabs[i].label.c_str()));
            const bool on = i == selected;
            const ImU32 color = on ? Theme::kInk : (s_hover[i] > 0.5f ? Theme::kInkSoft : Theme::kInkMuted);
            const bool iconOnly = compact || !showText;
            if (showIcon || iconOnly) Widgets::DrawIcon(dl, tabs[i].icon, ImVec2(iconOnly ? (a.x + b.x) * 0.5f : a.x + padX + iconSize * 0.5f, (a.y + b.y) * 0.5f), iconSize, color);
            if (!iconOnly)
                dl->AddText(navFont, fontSize, ImVec2(a.x + padX + (showIcon ? iconSize + gap : 0.0f), (a.y + b.y) * 0.5f - fontSize * 0.6f), color, Lang::Tr(tabs[i].label.c_str()));
            if (clicked) OpenNavTab(i);
            x += widths[i];
        }
        ImGui::End();
    }

    void OpenNavTab(int place) {
        if (place < 0 || place >= static_cast<int>(g_navVisible.size())) return;
        g_historyOpen = false;
        // открыта только одна страница; повторный клик по своей вкладке — назад на главную
        const int open = OpenTab(), id = g_navVisible[place];
        const bool again = id == open;
        { // экран уезжает в сторону, где стоит новая вкладка
            int from = 0, to = place;
            for (int j = 0; j < static_cast<int>(g_navVisible.size()); ++j) {
                if (g_navVisible[j] == open) from = j;
                if (again && g_navVisible[j] == 0) to = j;
            }
            Theme::pageDirection = to >= from ? 1 : -1;
        }
        if (SettingsPage::IsOpen() && (id != 3 || again)) SettingsPage::Close();
        if (ScenariosPage::IsOpen() && (id != 1 || again)) ScenariosPage::Close();
        if (ProcessesPage::IsOpen() && (id != 2 || again)) ProcessesPage::Close();
        if (!again && id == 1) ScenariosPage::Open();
        if (!again && id == 2) ProcessesPage::Open();
        if (!again && id == 3) SettingsPage::Open();
    }

    // Кнопки окна справа
    void DrawWindowButtons(const Layout& L) {
        const float size = Px(30), gap = Px(4), y = Px(8);
        const bool plates = Theme::ButtonPlates();
        float x = L.screen.x - Px(18) - size;
        if (Widgets::IconButton("##close", ImVec2(x, y), size, Icon::Close, true, plates)) PostMessageW(g_window, WM_CLOSE, 0, 0);
        x -= size + gap;
        if (Widgets::IconButton("##maximize", ImVec2(x, y), size, Icon::Maximize, false, plates))
            ShowWindow(g_window, IsZoomed(g_window) ? SW_RESTORE : SW_MAXIMIZE);
        x -= size + gap;
        if (Widgets::IconButton("##minimize", ImVec2(x, y), size, Icon::Minimize, false, plates)) g_winDir = -1; // сначала мягко уходим, потом сворачиваемся
        g_titleButtonsLeft = x;
    }

    void DrawHeader(ImDrawList* dl, const Layout& L, Mood mood, float dt) {
        DrawBrand(dl, mood);
        DrawNavigation(dl, L, dt);
        DrawWindowButtons(L);
    }

    // ---------------------------------------------------------------- сфера и приветствие
    void DrawOrbButton(const Layout& L) {
        ImGui::SetCursorScreenPos(ImVec2(L.orbCenter.x - L.orbRadius, L.orbCenter.y - L.orbRadius));
        if (ImGui::InvisibleButton("##orb", ImVec2(L.orbRadius * 2, L.orbRadius * 2))) Brain::ToggleListening();
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    // Главная по образцу Astra: крупная плакатная надпись «твоя Аня» с логотипом вместо звёздочки и живая подпись под ней
    std::string HeroCaption() { // подпись под именем: живая фраза или короткая фраза дня
        std::string caption;
        bool live = false;
        Caption::Get(caption, live);
        if (g_app.transcribing) { caption = "секундочку…"; live = true; }
        if (!live && (caption.empty() || caption == IdleHint(Config::Get().wakeWord))) {
            static const char* kLines[] = { "Дела или прокрастинация?", "Чем займёмся?", "Я рядом, если что", "Спроси что угодно", "Как настроение?" };
            SYSTEMTIME now{};
            GetLocalTime(&now);
            caption = kLines[(now.wDay + now.wHour / 6) % IM_ARRAYSIZE(kLines)];
        }
        return caption;
    }

    // «компактный минимализм»: 0 — маленькое окно (~660 логических px высотой), 1 — во весь экран (~860)
    float MinimalK(ImVec2 screen) { return std::clamp((screen.y / std::max(Theme::dpi, 0.5f) - 660.0f) / 200.0f, 0.0f, 1.0f); }
    float MinimalLerp(ImVec2 screen, float lo, float hi) { return Px(lo + (hi - lo) * MinimalK(screen)); }

    std::string Greeting() { // «доброй ночи, Зефир» — по времени суток и имени из настроек
        SYSTEMTIME now{};
        GetLocalTime(&now);
        const int h = now.wHour;
        const char* g = h >= 5 && h < 12 ? "доброе утро" : h >= 12 && h < 17 ? "добрый день" : h >= 17 && h < 23 ? "добрый вечер" : "доброй ночи";
        std::string s = Lang::Tr(g);
        if (!Config::Get().name.empty()) s += ", " + Config::Get().name;
        return s;
    }
    std::string LowerFirst(const std::string& text) {
        std::wstring w = Text::ToWide(text);
        if (!w.empty()) CharLowerBuffW(&w[0], 1);
        return Text::ToUtf8(w);
    }

    // его выбор 27.11 — «капсула»: «доброй ночи, Зефир — чем займёмся?»; пока Ави слушает или отвечает — живая подпись
    void DrawHeroAurora(ImDrawList* dl, const Layout& L) { // над капсулой — одна тихая строка (имени крупно больше нет)
        std::string cap;
        bool live = false;
        Caption::Get(cap, live);
        if (g_app.transcribing) { cap = "секундочку…"; live = true; }
        const std::string caption = live ? std::string(Lang::Tr(cap.c_str())) : Greeting() + " — " + LowerFirst(Lang::Tr(HeroCaption().c_str()));
        const float cs = Px(15);
        const ImVec2 cw = Theme::body->CalcTextSizeA(cs, FLT_MAX, 0.0f, caption.c_str());
        const float x = std::round(L.screen.x * 0.5f - cw.x * 0.5f), y = std::round(L.heroY - cw.y);
        dl->AddText(Theme::body, cs, ImVec2(x, y), live ? Theme::kInk : Theme::InkSoft2(), caption.c_str());
        { // над приветствием — крупное время (его схема 28.11)
            SYSTEMTIME now{};
            GetLocalTime(&now);
            char clock[8];
            snprintf(clock, sizeof(clock), "%02d:%02d", now.wHour, now.wMinute);
            ImFont* f = Theme::hero;
            const float ts = Px(64);
            const ImVec2 tw = f->CalcTextSizeA(ts, FLT_MAX, 0.0f, clock);
            dl->AddText(f, ts, ImVec2(std::round(L.screen.x * 0.5f - tw.x * 0.5f), std::round(y - Px(4) - tw.y)), Theme::kInk, clock);
        }
        g_heroMin = ImVec2(x, y);
        g_heroMax = ImVec2(x + cw.x, y + cw.y);
    }

    void DrawHero(ImDrawList* dl, const Layout& L) {
        if (Theme::Aurora()) { DrawHeroAurora(dl, L); return; }
        const std::string name = Config::Get().assistant.empty() ? std::string("Ави") : Config::Get().assistant; // просто имя помощницы
        ImFont* font = Theme::nameFont ? Theme::nameFont : Theme::poster;
        const float size = font->LegacySize;
        const float w2 = font->CalcTextSizeA(size, FLT_MAX, 0.0f, name.c_str()).x;
        const float x = std::round(L.screen.x * 0.5f - w2 * 0.5f), y = std::round(L.heroY - size * 0.5f);
        { // мягкое свечение цветом акцента — несколько бледных копий вокруг
            const Theme::Color acc = Theme::Accent();
            for (int ring = 0; ring < 2; ++ring) {
                const float r = Px(ring ? 7.0f : 3.0f);
                const ImU32 glow = acc.WithAlpha(ring ? 0.025f : 0.05f);
                for (int i = 0; i < 12; ++i) {
                    const float ang = i * 3.14159265f / 6.0f;
                    dl->AddText(font, size, ImVec2(x + std::cos(ang) * r, y + std::sin(ang) * r), glow, name.c_str());
                }
            }
        }
        { // сами буквы: сверху светлые, книзу — с оттенком акцента
            const int start = dl->VtxBuffer.Size;
            dl->AddText(font, size, ImVec2(x, y), Theme::kInk, name.c_str());
            const Theme::Color acc = Theme::Accent(), ink = Theme::Light() ? Theme::Color{ 30, 26, 34 } : Theme::Color{ 255, 248, 242 };
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, start, dl->VtxBuffer.Size, ImVec2(x, y + size * 0.2f), ImVec2(x, y + size * 0.95f),
                                                          ink.WithAlpha(1.0f), ink.Mix(acc, 0.45f).WithAlpha(1.0f));
        }

        std::string caption;
        bool live = false;
        Caption::Get(caption, live);
        if (g_app.transcribing) { caption = "секундочку…"; live = true; }
        if (!live && (caption.empty() || caption == IdleHint(Config::Get().wakeWord))) { // в покое — короткая живая фраза дня вместо инструкции
            static const char* kLines[] = { "Дела или прокрастинация?", "Чем займёмся?", "Я рядом, если что", "Спроси что угодно", "Как настроение?" };
            SYSTEMTIME now{};
            GetLocalTime(&now);
            caption = kLines[(now.wDay + now.wHour / 6) % IM_ARRAYSIZE(kLines)];
        }
        Widgets::TextWrappedCentered(dl, Theme::title, L.screen.x * 0.5f, y + size * 1.12f, std::min(L.screen.x - Px(80), Px(760)), live ? Theme::kInk : Theme::kInkSoft, Lang::Tr(caption.c_str()), 3);
    }

    // ---------------------------------------------------------------- видимый чат
    // Пока разговора нет — надпись «твоя Аня»; как только что-то спросили — по центру лента сообщений, поле ввода уезжает вниз
    float ComposerWidth(ImVec2 screen, float scale);
    float g_chatAnim = 0;
    bool g_composerOpen = false; float g_composerAnim = 0; // стрелка вниз у поля: вторая строка (слушать всегда, нейросеть) и быстрые действия
    float g_idleTimer = 0, g_idle = 0; // «только фон при бездействии»: секунды без мыши и клавиш, 0…1 — насколько спрятан интерфейс
    void UpdateIdle(float dt, bool active) {
        ImGuiIO& io = ImGui::GetIO();
        bool input = io.MouseDelta.x != 0 || io.MouseDelta.y != 0 || io.MouseWheel != 0 || io.MouseWheelH != 0 || io.InputQueueCharacters.Size > 0;
        for (int b = 0; b < 5 && !input; ++b) input = io.MouseDown[b];
        for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END && !input; ++k) input = ImGui::IsKeyDown(static_cast<ImGuiKey>(k));
        static float s_check = 0;
        static bool s_on = true;
        static int s_sec = 10;
        if ((s_check -= dt) <= 0) { // Внешний вид → «Только фон при бездействии»: [look] idle_backdrop, idle_sec
            s_check = 0.5f;
            s_on = Config::Value("look", "idle_backdrop", "1") == "1";
            s_sec = std::clamp(std::atoi(Config::Value("look", "idle_sec", "10").c_str()), 3, 600);
        }
        const bool busy = !active || !s_on || SplashActive() || SetupWizard::IsOpen() || Tour::Active() || HomeLayout::Editing()
            || g_app.capturing || g_app.speaking || ImGui::IsAnyItemActive();
        if (g_idle > 0.15f && input) // интерфейса не видно — первый щелчок только будит, а не нажимает невидимую кнопку
            for (int b = 0; b < 5; ++b) if (io.MouseClicked[b]) { io.MouseClicked[b] = false; io.MouseDown[b] = false; }
        g_idleTimer = input || busy ? 0.0f : g_idleTimer + dt;
        const bool idle = g_idleTimer >= s_sec;
        g_idle += ((idle ? 1.0f : 0.0f) - g_idle) * Theme::Ease(dt, idle ? 1.4f : 10.0f);
        if (g_idle < 0.002f) g_idle = 0;
        if (g_idle > 0.995f) g_idle = 1;
    }
    void ScaleAlpha(ImDrawList* dl, int from, float k) {
        for (int i = from; i < dl->VtxBuffer.Size; ++i) {
            ImU32& c = dl->VtxBuffer[i].col;
            c = (c & 0x00FFFFFFu) | (static_cast<ImU32>((c >> 24) * k) << 24);
        }
    }
    bool g_chatsOpen = false;    // список «прошлые чаты»
    bool g_chatsToggled = false; // в этом кадре нажали саму кнопку — не закрывать «щелчком мимо»
    bool g_chatFolded = false; // чат свёрнут стрелкой — видна надпись, над полем ввода стрелка «развернуть»
    int UserMessages() {
        int n = 0;
        for (const auto& m : Chat::Snapshot()) if (m.role == Role::User) ++n;
        return n;
    }
    bool HasConversation() {
        static int s_seen = 0;
        const int n = UserMessages();
        if (n > s_seen) g_chatFolded = false; // спросили что-то новое — чат раскрывается сам
        s_seen = n;
        return n > 0 && !g_chatFolded;
    }

    // Кнопка-стрелка: up — «⌃», иначе «⌄»; рядом подпись
    bool ArrowButton(const char* id, ImVec2 pos, bool up, const char* label) {
        const float h = Px(28);
        const float tw = Widgets::TextSize(Theme::semibold, label).x;
        const ImVec2 size(Px(34) + tw + Px(12), h);
        ImGui::SetCursorScreenPos(pos);
        const bool pressed = ImGui::InvisibleButton(id, size);
        const bool hover = ImGui::IsItemHovered();
        if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), Theme::Overlay(hover ? 26 : 14), h * 0.5f);
        const ImVec2 c(pos.x + Px(17), pos.y + h * 0.5f);
        const float d = Px(5), dy = up ? -Px(2.5f) : Px(2.5f);
        const ImVec2 pts[3] = { ImVec2(c.x - d, c.y - dy), ImVec2(c.x, c.y + dy), ImVec2(c.x + d, c.y - dy) };
        dl->AddPolyline(pts, 3, hover ? Theme::kInk : Theme::kInkSoft, 0, Px(1.8f));
        Widgets::Text(dl, Theme::semibold, ImVec2(pos.x + Px(30), pos.y + (h - Theme::semibold->LegacySize) * 0.5f - Px(1)), hover ? Theme::kInk : Theme::kInkSoft, label);
        return pressed;
    }

    void DrawFeed(const Layout& L, float anim) {
        const float width = std::min(ComposerWidth(L.screen, L.dockScale), Px(780));
        const float top = g_titleHeight + Px(10), bottom = L.dockTop - Px(12);
        if (bottom - top < Px(90)) return;
        const float x = L.dockCenterX - width * 0.5f;
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, anim);
        ImGui::PushFont(Theme::semibold, Theme::semibold->LegacySize);
        const char* fresh = Lang::Tr("+ новый разговор");
        ImGui::SetCursorScreenPos(ImVec2(x + width - ImGui::CalcTextSize(fresh).x - Px(18), top));
        if (ImGui::SmallButton((std::string(fresh) + "##feedNew").c_str())) ChatHistory::NewChat(); // прежний сохраняется в «прошлые чаты»
        ImGui::PopFont();
        if (ArrowButton("##feedFold", ImVec2(x, top - Px(2)), false, Lang::Tr("свернуть"))) g_chatFolded = true;
        ImGui::SetCursorScreenPos(ImVec2(x, top + Px(34)));
        ImGui::BeginChild("##feed", ImVec2(width, bottom - top - Px(34)), 0, ImGuiWindowFlags_NoBackground);
        const auto messages = Chat::Snapshot();
        const float contentWidth = ImGui::GetContentRegionAvail().x;
        ImGui::Dummy(ImVec2(1, Px(4)));
        static std::vector<float> s_appear; // появление каждого сообщения: проявляется и чуть подъезжает снизу
        if (s_appear.size() > messages.size()) s_appear.clear();
        const size_t old = s_appear.size();
        s_appear.resize(messages.size(), old == 0 && messages.size() > 1 ? 1.0f : 0.0f); // при открытии старые — сразу на месте
        for (size_t i = 0; i < messages.size(); ++i) {
            float& t = s_appear[i];
            t = std::min(1.0f, t + ImGui::GetIO().DeltaTime * 3.2f);
            const float e = 1.0f - std::pow(1.0f - t, 3.0f);
            if (e < 1.0f) ImGui::Dummy(ImVec2(1, (1.0f - e) * Px(14)));
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * e);
            Widgets::ChatBubble(messages[i], contentWidth);
            ImGui::PopStyleVar();
        }
        if (g_app.speaking.load() || (!messages.empty() && messages.back().role == Role::User)) { // Аня думает — три точки
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float t = static_cast<float>(ImGui::GetTime());
            if (!messages.empty() && messages.back().role == Role::User)
                for (int i = 0; i < 3; ++i)
                    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + Px(16) + i * Px(12), p.y + Px(12) - std::max(0.0f, std::sin(t * 6.0f - i * 0.8f)) * Px(4)), Px(3.5f), Theme::kInkMuted, 12);
            ImGui::Dummy(ImVec2(1, Px(26)));
        }
        static size_t s_count = 0, s_length = 0; // новое сообщение или дописывается ответ — прокрутка вниз
        const size_t length = messages.empty() ? 0 : messages.back().text.size();
        if (messages.size() != s_count || length != s_length) ImGui::SetScrollHereY(1.0f);
        s_count = messages.size();
        s_length = length;
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    // слева — маленькая колонка: новый разговор, весь разговор, правка главного экрана
    void DrawSideTools(const Layout& L) {
        const float size = Px(38), gapY = Px(10), x = Px(22);
        float y = g_titleHeight + Px(40);
        struct T { const char* id; Icon icon; const char* tip; };
        const T tools[] = { { "##newChat", Icon::Spark, "новый разговор" }, { "##history", Icon::Book, "весь разговор" }, { "##editHome", Icon::Layers, "переставить блоки на главной" } };
        for (int i = 0; i < 3; ++i) {
            if (i == 0) Theme::Plate(ImGui::GetWindowDrawList(), ImVec2(x, y), ImVec2(x + size, y + size), Theme::Surface(0.9f), Px(10), 0.4f);
            const bool pressed = Widgets::IconButton(tools[i].id, ImVec2(x, y), size, tools[i].icon, false, false);
            if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr(tools[i].tip));
            if (pressed) {
                if (i == 0) { ChatHistory::NewChat(); Caption::Set(IdleHint(Config::Get().wakeWord)); }
                if (i == 1) g_chatFolded = !g_chatFolded; // разговор — только по центру, без шторки справа
                if (i == 2) HomeLayout::SetEditing(!HomeLayout::Editing());
            }
            y += size + gapY;
        }
        (void)L;
    }

    void DrawGreeting(ImDrawList* dl, const Layout& L) {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        const char* hello = now.wHour < 5 ? "не спится" : now.wHour < 12 ? "доброе утро" : now.wHour < 18 ? "привет" : "добрый вечер";
        const std::string first = std::string(Lang::Tr(hello)) + ", ";
        const std::string name = Config::Get().name;

        const float y = L.orbCenter.y + L.orbRadius * 1.75f;
        const float w1 = Widgets::TextSize(Theme::hero, first.c_str()).x;
        const float w2 = Widgets::TextSize(Theme::hero, name.c_str()).x;
        const float x = L.screen.x * 0.5f - (w1 + w2) * 0.5f;
        Widgets::Text(dl, Theme::hero, ImVec2(x, y), Theme::kInkSoft, first.c_str());
        Widgets::Text(dl, Theme::hero, ImVec2(x + w1, y), Theme::kInk, name.c_str());

        std::string caption;
        bool live = false;
        Caption::Get(caption, live);
        if (g_app.transcribing) {
            caption = "секундочку…";
            live = true;
        }
        Widgets::TextWrappedCentered(dl, Theme::body, L.screen.x * 0.5f, y + Theme::hero->LegacySize * 1.6f,
            std::min(L.screen.x - Px(80), Px(720)), live ? Theme::kInk : Theme::kInkMuted, caption, 3);
    }

    // ---------------------------------------------------------------- снимок к вопросу
    // «+» → «снимок экрана» (окно ZAVIRIA на миг прячется) или Ctrl+V с картинкой — прикрепить; вопрос уходит нейросети вместе с ним
    std::mutex g_shotMutex;
    std::vector<uint8_t> g_shot;
    std::string g_attachText, g_attachName; // не картинка: текст файла или список папки
    std::atomic<bool> g_shotBusy{ false };
    bool HasShot() { std::lock_guard lock(g_shotMutex); return !g_shot.empty() || !g_attachName.empty(); }
    void SetShot(std::vector<uint8_t> jpeg) { std::lock_guard lock(g_shotMutex); g_shot = std::move(jpeg); g_attachText.clear(); g_attachName = g_shot.empty() ? "" : "снимок"; }

    // «+» → любой файл или папка: картинка уйдёт нейросети как картинка, текстовый файл — содержимым, папка — списком
    void AttachPath(const std::wstring& path) {
        const std::wstring name = path.substr(path.find_last_of(L"\\/") + 1);
        const DWORD attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) return;
        std::string text;
        std::vector<uint8_t> jpeg;
        std::wstring ext = name.find(L'.') != std::wstring::npos ? Text::LowerRu(name.substr(name.find_last_of(L'.'))) : L"";
        if (attr & FILE_ATTRIBUTE_DIRECTORY) {
            text = "Папка «" + Text::ToUtf8(name) + "», внутри:\n";
            WIN32_FIND_DATAW d;
            HANDLE f = FindFirstFileW((path + L"\\*").c_str(), &d);
            int count = 0;
            if (f != INVALID_HANDLE_VALUE) {
                do {
                    if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
                    if (++count > 200) { text += "…и ещё файлы\n"; break; }
                    text += (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? "[папка] " : "") + Text::ToUtf8(d.cFileName) + "\n";
                } while (FindNextFileW(f, &d));
                FindClose(f);
            }
        } else if (ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" || ext == L".gif" || ext == L".webp" || ext == L".tif" || ext == L".tiff") {
            jpeg = Screen::FileJpeg(path);
            if (jpeg.empty()) text = "Картинка «" + Text::ToUtf8(name) + "» — не получилось открыть";
        } else {
            WIN32_FILE_ATTRIBUTE_DATA info{};
            GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info);
            const unsigned long long size = (static_cast<unsigned long long>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
            std::string content;
            if (size < 200 * 1024) {
                if (FILE* fp = _wfopen(path.c_str(), L"rb")) { content.resize(static_cast<size_t>(size)); content.resize(fread(content.data(), 1, content.size(), fp)); fclose(fp); }
            }
            const bool binary = content.find('\0') != std::string::npos;
            if (!content.empty() && !binary) text = "Файл «" + Text::ToUtf8(name) + "»:\n" + content;
            else text = "Файл «" + Text::ToUtf8(name) + "», " + std::to_string(size / 1024) + " КБ (содержимое не текстовое)";
        }
        std::lock_guard lock(g_shotMutex);
        g_shot = std::move(jpeg);
        g_attachText = std::move(text);
        g_attachName = Text::ToUtf8(name);
    }

    void PickAttachment(bool folder) {
        if (g_shotBusy.exchange(true)) return;
        std::thread([folder] {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            IFileOpenDialog* dialog = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
                if (folder) { DWORD o = 0; dialog->GetOptions(&o); dialog->SetOptions(o | FOS_PICKFOLDERS); }
                IShellItem* item = nullptr;
                PWSTR path = nullptr;
                if (SUCCEEDED(dialog->Show(g_window)) && SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    AttachPath(path);
                    CoTaskMemFree(path);
                }
                if (item) item->Release();
                dialog->Release();
            }
            CoUninitialize();
            g_focusInput = true;
            g_shotBusy = false;
        }).detach();
    }

    void TakeScreenShot() {
        if (g_shotBusy.exchange(true)) return;
        std::thread([] {
            const HWND window = g_window;
            ShowWindow(window, SW_MINIMIZE);
            Sleep(450); // окно успело уйти — снимаем то, что под ним
            auto jpeg = Screen::CaptureJpeg(1600, 85);
            ShowWindow(window, SW_RESTORE);
            SetForegroundWindow(window);
            if (!jpeg.empty()) SetShot(std::move(jpeg));
            g_focusInput = true;
            g_shotBusy = false;
        }).detach();
    }

    void AskAboutShot(std::string question) {
        std::vector<uint8_t> jpeg;
        std::string text, name;
        { std::lock_guard lock(g_shotMutex); jpeg.swap(g_shot); text.swap(g_attachText); name.swap(g_attachName); }
        if (jpeg.empty()) { // файл или папка — содержимым в вопросе
            if (question.empty()) question = "Что это? Расскажи коротко.";
            Chat::Add(Role::User, "📎 " + name + " · " + question);
            const size_t at = Chat::Add(Role::Assistant, Lang::Tr("смотрю…"));
            std::thread([at, question, text] {
                const std::string answer = Ai::Quiet(question + "\n\n" + text, "", false);
                Chat::Update(at, answer.empty() ? Lang::Tr("Не получилось — нейросеть не ответила") : answer);
            }).detach();
            return;
        }
        if (question.empty()) question = "Что на этом снимке? Опиши коротко.";
        Chat::Add(Role::User, "🖼 " + question);
        if (!Ai::CanSee()) {
            Chat::Add(Role::Assistant, Lang::Tr("Чтобы смотреть на картинки, нужна модель с «глазами» (файл mmproj рядом с моделью) или облачный ИИ."));
            return;
        }
        const size_t at = Chat::Add(Role::Assistant, Lang::Tr("смотрю на снимок…"));
        std::thread([at, question, jpeg = std::move(jpeg)] {
            const std::string answer = Ai::Quiet(question, Screen::Base64(jpeg), false);
            Chat::Update(at, answer.empty() ? Lang::Tr("Не получилось — нейросеть не ответила") : answer);
        }).detach();
    }

    // ---------------------------------------------------------------- поле ввода
    void SubmitInput() {
        if (HasShot()) { AskAboutShot(Text::Trim(g_input)); g_input[0] = '\0'; g_focusInput = true; return; }
        if (Text::Trim(g_input).empty()) return;
        Brain::Interrupt();
        Brain::Submit(g_input);
        g_input[0] = '\0';
        g_focusInput = true;
    }

    // ширина поля ввода: в узком окне поле сужается, чтобы по бокам остались погода и «Система»
    float ComposerWidth(ImVec2 screen, float scale) {
        if (Theme::Aurora()) return std::min(screen.x - Px(130), MinimalLerp(screen, 600, 760) * scale); // минимализм: 600 в маленьком окне, 760 во весь экран
        float w = std::min(screen.x - Px(48), Px(820) * scale);
        const float side = std::max(WeatherWidget::MiniWidth(), HomeWidgets::Width()) + Px(48);
        if (screen.x - side * 2 >= Px(440)) w = std::min(w, screen.x - side * 2);
        return w;
    }

    // текстовая кнопка-ссылка (значок + подпись), как в строке настроек под полем Astra
    bool LinkButton(const char* id, ImVec2 pos, Icon icon, const char* label, ImU32 ink, ImFont* font, float* width = nullptr) {
        const char* shown = Lang::Tr(label);
        const float icon_ = icon == Icon::Plus ? 0.0f : Px(14), gap = icon_ > 0 ? Px(7) : 0.0f;
        const ImVec2 t = Widgets::TextSize(font, shown);
        const ImVec2 size(icon_ + gap + t.x + Px(16), std::max(Px(30), t.y + Px(10)));
        if (width) *width = size.x;
        ImGui::SetCursorScreenPos(pos);
        const bool pressed = ImGui::InvisibleButton(id, size);
        const bool hovered = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (hovered) { dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), Theme::Overlay(14), Px(8)); ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); }
        const float cy = pos.y + size.y * 0.5f;
        if (icon_ > 0) Widgets::DrawIcon(dl, icon, ImVec2(pos.x + Px(8) + icon_ * 0.5f, cy), icon_, ink);
        Widgets::Text(dl, font, ImVec2(pos.x + Px(8) + icon_ + gap, cy - font->LegacySize * 0.55f), ink, shown);
        return pressed;
    }

    // Поле ввода по образцу Astra: большое, в две строки. Сверху — «+», текст моноширинным шрифтом, микрофон и отправка;
    // снизу — «слушать всегда», «говорить» и какая нейросеть отвечает (нажми — откроются её настройки)
    // «Аврора»: текстовая ссылка со значком, без рамки (под полем ввода); размер текста — свой
    bool AuroraLink(const char* id, ImVec2 pos, Icon icon, const char* label, ImU32 ink, float* width = nullptr) {
        const char* shown = Lang::Tr(label);
        const float fs = Theme::Mk(13), icon_ = Theme::Mk(14), gap = Theme::Mk(7);
        const ImVec2 t = Theme::body->CalcTextSizeA(fs, FLT_MAX, 0.0f, shown);
        const ImVec2 size(icon_ + gap + t.x + Px(12), std::max(Px(28), t.y + Px(10)));
        if (width) *width = size.x;
        ImGui::SetCursorScreenPos(pos);
        const bool pressed = ImGui::InvisibleButton(id, size);
        const bool hovered = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (hovered) { dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), Theme::Line(), Px(10)); ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); }
        const float cy = pos.y + size.y * 0.5f;
        Widgets::DrawIcon(dl, icon, ImVec2(pos.x + Px(6) + icon_ * 0.5f, cy), icon_, hovered ? Theme::kInk : ink);
        dl->AddText(Theme::body, fs, ImVec2(pos.x + Px(6) + icon_ + gap, cy - t.y * 0.5f), hovered ? Theme::kInk : ink, shown);
        return pressed;
    }

    // «компактный минимализм»: одно поле (600/760 × 56/64, радиус 20) — «+», подсказка, скрепка и микрофон, залитый акцентом
    void DrawComposerAurora(ImDrawList* dl, const Layout& L, Mood mood) { // «капсула»: поле, черта, строка погоды и музыки
        const float width = ComposerWidth(L.screen, L.dockScale);
        const ImVec2 p(std::round(L.dockCenterX - width * 0.5f), std::round(L.dockTop));
        const ImVec2 max(p.x + width, p.y + L.dockHeight);
        const bool typing = ImGui::GetIO().WantTextInput;
        Theme::Glass(dl, p, max, Px(20), typing ? 0.35f : 0.0f); // матовое стекло с тонким светлым краем (его вариант 1), без радуги
        const float rowH = kCapsuleInput * Theme::dpi, cy = p.y + rowH * 0.5f; // строка поля
        const float btn = Px(32), smallBtn = Px(30);

        // «+» — снимок экрана или папка
        const ImVec2 plusPos(p.x + Px(11), cy - smallBtn * 0.5f);
        if (Widgets::IconButton("##composerPlus", plusPos, smallBtn, Icon::Plus, false, false)) ImGui::OpenPopup("##quickMenu");
        if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("ещё: новый чат, прошлые чаты, снимок экрана, папка"));
        if (Widgets::BeginPopupAnimated("##quickMenu")) { // быстрые действия — здесь, под полем их больше нет (меньше мусора)
            const bool wake = Config::Get().wakeWord;
            if (Widgets::ComboItem(Lang::Tr("новый чат"), false)) { ImGui::CloseCurrentPopup(); ChatHistory::NewChat(); Caption::Set(IdleHint(wake)); g_chatsOpen = false; }
            if (Widgets::ComboItem(Lang::Tr("прошлые чаты"), g_chatsOpen)) { ImGui::CloseCurrentPopup(); g_chatsOpen = !g_chatsOpen; g_chatsToggled = true; }
            if (Widgets::ComboItem(Lang::Tr("слушать всегда"), wake)) { ImGui::CloseCurrentPopup(); Config::Update([&](Settings& x) { x.wakeWord = !wake; }); Caption::Set(IdleHint(!wake)); }
            if (Widgets::ComboItem(Lang::Tr("что ты умеешь?"), false)) { ImGui::CloseCurrentPopup(); Brain::Interrupt(); Brain::Submit("что ты умеешь?"); }
            if (Widgets::ComboItem(Lang::Tr("снимок экрана"), false)) { ImGui::CloseCurrentPopup(); TakeScreenShot(); }
            if (Widgets::ComboItem(Lang::Tr("папка…"), false)) { ImGui::CloseCurrentPopup(); PickAttachment(true); }
            Widgets::EndPopupAnimated();
        }

        // справа: микрофон (есть текст — отправить, идёт ответ — «стоп»), левее — скрепка
        const bool busy = mood == Mood::Speaking || mood == Mood::Thinking;
        const bool hasText = !Text::Trim(g_input).empty() || HasShot();
        const ImVec2 micPos(max.x - Px(11) - btn, cy - btn * 0.5f);
        const ImVec2 micC(micPos.x + btn * 0.5f, micPos.y + btn * 0.5f);
        if (mood == Mood::Listening) {
            const float wave = std::fmod(g_time * 1.2f, 1.0f);
            dl->AddCircle(micC, btn * 0.5f + wave * Px(7), Theme::Accent().WithAlpha(0.6f * (1.0f - wave)), 48, Px(1.5f));
        }
        ImGui::SetCursorScreenPos(micPos);
        const bool micClicked = ImGui::InvisibleButton("##mic", ImVec2(btn, btn));
        const bool micHover = ImGui::IsItemHovered();
        dl->AddCircleFilled(micC, btn * (micHover ? 0.5f : 0.47f), Theme::kInk, 48); // круг цвета текста — спокойно, один акцент на экране
        if (micHover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const Icon micIcon = busy ? Icon::Stop : hasText ? Icon::Send : Icon::Mic;
        Widgets::DrawIcon(dl, micIcon, micC, btn * 0.4f, Theme::Background(0).WithAlpha(1.0f));
        if (micHover) Widgets::Tooltip("%s", Lang::Tr(busy ? "остановить" : hasText ? "отправить" : "говорить голосом (пробел)"));
        bool clicked = false;
        if (micClicked) { if (hasText && !busy) clicked = true; else Brain::ToggleListening(); }
        const ImVec2 clipPos(micPos.x - Px(6) - smallBtn, cy - smallBtn * 0.5f);
        if (Widgets::IconButton("##attach", clipPos, smallBtn, Icon::Clip, false, false)) PickAttachment(false);
        if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("прикрепить файл или картинку (Ctrl+V — из буфера)"));

        // текст — без рамки
        const float left = plusPos.x + smallBtn + Px(8), right = clipPos.x - Px(8);
        const float fs = MinimalLerp(L.screen, 15, 16);
        ImGui::PushFont(Theme::body, fs);
        ImGui::SetCursorScreenPos(ImVec2(left, cy - ImGui::GetFrameHeight() * 0.5f));
        ImGui::PushItemWidth(std::max(Px(40), right - left));
        for (ImGuiCol col : { ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_Border })
            ImGui::PushStyleColor(col, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, Theme::InkFaint());
        if (g_focusInput) { ImGui::SetKeyboardFocusHere(); g_focusInput = false; }
        const std::string hint = HasShot() ? std::string(Lang::Tr("Что спросить про файл? (Enter — «что это»)"))
                                           : std::string(Lang::Tr("Напиши или скажи")) + " «" + (Config::Get().assistant.empty() ? std::string("Ави") : Config::Get().assistant) + "…»";
        const bool enter = ImGui::InputTextWithHint("##input", hint.c_str(), g_input, sizeof(g_input), ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemActive() && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false) && Screen::ClipboardHasImage()) {
            auto jpeg = Screen::ClipboardJpeg();
            if (!jpeg.empty()) SetShot(std::move(jpeg));
        }
        ImGui::PopStyleColor(5);
        ImGui::PopItemWidth();
        ImGui::PopFont();
        if (enter || clicked) SubmitInput();

        // черта и строка музыки (если играет); погода — строкой под капсулой
        const float rowTop = p.y + rowH;
        if (g_capsuleMedia > 0.6f) {
            const int v0 = dl->VtxBuffer.Size;
            dl->AddLine(ImVec2(p.x + Px(16), rowTop), ImVec2(max.x - Px(16), rowTop), Theme::Light() ? IM_COL32(20, 20, 40, 22) : IM_COL32(255, 255, 255, 22), Px(1));
            HomeWidgets::DrawCapsuleRow(dl, ImVec2(p.x + Px(14), rowTop), ImVec2(max.x - Px(12), rowTop + kCapsuleRow * Theme::dpi), ImGui::GetIO().DeltaTime);
            ScaleAlpha(dl, v0, (g_capsuleMedia - 0.6f) / 0.4f);
        }
        if (g_chatAnim < 0.5f) HomeWidgets::DrawWeatherWidget(dl, L.dockCenterX, max.y + Px(12), width, L.screen.y - Px(16), ImGui::GetIO().DeltaTime);

        // прикреплённый файл — второй строкой (поле само растёт): нажми — убрать
        if (g_composerAnim < 0.6f || !(HasShot() || g_shotBusy)) return;
        std::string chip;
        { std::lock_guard lock(g_shotMutex); chip = g_attachName; }
        if (chip.size() > 28) chip = chip.substr(0, 26) + "…";
        chip = g_shotBusy ? std::string(Lang::Tr("выбираю…")) : chip + "  ✕";
        if (AuroraLink("##shotChip", ImVec2(p.x + Px(14), max.y - Px(38)), Icon::Clip, chip.c_str(), Theme::Accent().WithAlpha(1.0f)) && !g_shotBusy) {
            std::lock_guard lock(g_shotMutex); g_shot.clear(); g_attachText.clear(); g_attachName.clear();
        }
        if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("уйдёт вместе с вопросом — нажми, чтобы убрать"));
    }

    void DrawComposer(ImDrawList* dl, const Layout& L, Mood mood) {
        if (Theme::Aurora()) { DrawComposerAurora(dl, L, mood); return; }
        const float width = ComposerWidth(L.screen, L.dockScale);
        const ImVec2 p(std::round(L.dockCenterX - width * 0.5f), std::round(L.dockTop));
        const ImVec2 max(p.x + width, p.y + L.dockHeight);
        const bool typing = ImGui::GetIO().WantTextInput;
        Theme::Plate(dl, p, max, Theme::Surface(0.94f), Px(24), typing ? 0.8f : 0.0f);
        const float row1 = p.y + Px(30), row2 = max.y - Px(26);

        // стрелка вниз — раскрыть вторую строку (слушать всегда, выбор нейросети) и быстрые действия
        if (Widgets::IconButton("##composerMore", ImVec2(p.x + Px(10), row1 - Px(18)), Px(36), Icon::Chevron, false, false)) g_composerOpen = !g_composerOpen;
        if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr(g_composerOpen ? "свернуть" : "ещё: слушать всегда, нейросеть, прошлые чаты"));
        // «+» — отправить файл
        if (Widgets::IconButton("##composerPlus", ImVec2(p.x + Px(46), row1 - Px(18)), Px(36), Icon::Plus, false, false)) ImGui::OpenPopup("##quickMenu");
        if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("отправить файл (Ctrl+V — картинку)"));
        if (Widgets::BeginPopupAnimated("##quickMenu")) { // «+» — только отправить Ане файл: картинку, документ или папку
            if (Widgets::ComboItem(Lang::Tr("файл или картинка…"), false)) { ImGui::CloseCurrentPopup(); PickAttachment(false); }
            if (Widgets::ComboItem(Lang::Tr("папка…"), false)) { ImGui::CloseCurrentPopup(); PickAttachment(true); }
            Widgets::EndPopupAnimated();
        }

        // справа: микрофон (идёт разговор — «стоп») и отправка
        const float btn = Px(40);
        const bool busy = mood == Mood::Speaking || mood == Mood::Thinking;
        const ImVec2 micPos(max.x - Px(12) - btn, row1 - btn * 0.5f);
        if (mood == Mood::Listening) {
            const float wave = std::fmod(g_time * 1.2f, 1.0f);
            dl->AddCircle(ImVec2(micPos.x + btn * 0.5f, micPos.y + btn * 0.5f), btn * (0.5f + wave * 0.4f), Palette(0).WithAlpha(0.8f * (1.0f - wave)), 32, Px(2));
        }
        if (mood == Mood::Listening || busy)
            dl->AddRectFilled(micPos, ImVec2(micPos.x + btn, micPos.y + btn), Palette(0).WithAlpha(0.9f), Px(12));
        if (Widgets::IconButton("##mic", micPos, btn, busy ? Icon::Stop : Icon::Mic, false, false)) Brain::ToggleListening();
        if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr(busy ? "остановить" : "говорить голосом (пробел)"));
        const bool hasText = !Text::Trim(g_input).empty() || HasShot();
        const ImVec2 sendPos(micPos.x - Px(6) - btn, micPos.y);
        bool clicked = false;
        if (hasText) {
            dl->AddRectFilled(sendPos, ImVec2(sendPos.x + btn, sendPos.y + btn), Theme::Accent().WithAlpha(1.0f), Px(12));
            clicked = Widgets::IconButton("##send", sendPos, btn, Icon::Send, false, false);
        }

        // текст — моноширинным шрифтом, без рамки
        const float left = p.x + Px(90), right = (hasText ? sendPos.x : micPos.x) - Px(10);
        ImGui::PushFont(Theme::mono, Theme::mono->LegacySize);
        ImGui::SetCursorScreenPos(ImVec2(left, row1 - ImGui::GetFrameHeight() * 0.5f));
        ImGui::PushItemWidth(right - left);
        for (ImGuiCol col : { ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_Border })
            ImGui::PushStyleColor(col, IM_COL32(0, 0, 0, 0));
        if (g_focusInput) { ImGui::SetKeyboardFocusHere(); g_focusInput = false; }
        const bool enter = ImGui::InputTextWithHint("##input", HasShot() ? "Что спросить про файл? (Enter — «что это»)" : "Пиши~", g_input, sizeof(g_input), ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemActive() && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false) && Screen::ClipboardHasImage()) { // Ctrl+V с картинкой — прикрепить
            auto jpeg = Screen::ClipboardJpeg();
            if (!jpeg.empty()) SetShot(std::move(jpeg));
        }
        ImGui::PopStyleColor(4);
        ImGui::PopItemWidth();
        ImGui::PopFont();
        if (enter || clicked) SubmitInput();

        // нижняя строка поля — только когда раскрыто стрелкой
        if (g_composerAnim < 0.6f) return;
        ImFont* f = Theme::mono;
        float w = 0;
        bool wake = Config::Get().wakeWord;
        const std::string wakeLabel = std::string(Lang::Tr("слушать всегда")) + (wake ? " · " + Config::Get().assistant : std::string());
        if (LinkButton("##wakeChip", ImVec2(p.x + Px(14), row2 - Px(15)), Icon::Wave, wakeLabel.c_str(), wake ? Theme::Accent().Mix(Theme::Light() ? Theme::Color{ 40, 20, 60 } : Theme::Color{ 255, 255, 255 }, 0.25f).WithAlpha(1.0f) : Theme::kInkMuted, f, &w)) {
            wake = !wake;
            Config::Update([&](Settings& x) { x.wakeWord = wake; });
            Caption::Set(IdleHint(wake));
        }
        if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr(wake ? "Аня ждёт своё имя — нажми, чтобы выключить" : "включить: Аня будет ждать своё имя"));
        float cx = p.x + Px(14) + w + Px(6);
        if (UserMessages() > 0) { // чат: стрелка вверх — показать, вниз — свернуть
            const bool shown = !g_chatFolded;
            float cw = 0;
            if (LinkButton("##chatChip", ImVec2(cx, row2 - Px(15)), Icon::Chat, "чат    ", shown ? Theme::kInkSoft : Theme::kInkMuted, f, &cw)) g_chatFolded = shown;
            if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr(shown ? "свернуть разговор" : "показать разговор"));
            const ImVec2 r1 = ImGui::GetItemRectMax();
            const ImVec2 c(r1.x - Px(16), (ImGui::GetItemRectMin().y + r1.y) * 0.5f);
            const float d = Px(4), dy = shown ? Px(2) : -Px(2);
            const ImVec2 pts[3] = { ImVec2(c.x - d, c.y - dy), ImVec2(c.x, c.y + dy), ImVec2(c.x + d, c.y - dy) };
            dl->AddPolyline(pts, 3, Theme::kInkSoft, 0, Px(1.6f));
            cx += cw + Px(6);
        }
        if (HasShot() || g_shotBusy) { // прикреплённый снимок: нажми — убрать
            std::string chip;
            { std::lock_guard lock(g_shotMutex); chip = g_attachName; }
            if (chip.size() > 28) chip = chip.substr(0, 26) + "…";
            chip = g_shotBusy ? std::string(Lang::Tr("выбираю…")) : "📎 " + chip + " ✕";
            if (LinkButton("##shotChip", ImVec2(cx, row2 - Px(15)), Icon::Layers, chip.c_str(), Theme::Accent().WithAlpha(1.0f), f) && !g_shotBusy) { std::lock_guard lock(g_shotMutex); g_shot.clear(); g_attachText.clear(); g_attachName.clear(); }
            if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("снимок уйдёт вместе с вопросом — нажми, чтобы убрать"));
        }
        { // справа: какая нейросеть отвечает
            std::string model = Ai::ActiveModel();
            if (const size_t dot = model.rfind('.'); dot != std::string::npos && dot > 0) model = model.substr(0, dot);
            if (model.empty()) model = Lang::Tr("нейросеть не выбрана");
            model = FitText(f, f->LegacySize, model, Px(220));
            const std::string label = std::string(Lang::Tr("ИИ")) + " · " + model;
            const float lw = Widgets::TextSize(f, label.c_str()).x + Px(16) + Px(21);
            if (LinkButton("##modelChip", ImVec2(max.x - Px(14) - lw, row2 - Px(15)), Icon::Spark, label.c_str(), Theme::kInkSoft, f))
                SettingsPage::Open(3);
            if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("настройки нейросети"));
        }
    }

    // под полем — быстрые действия (настоящие): весь разговор, микрофон, «что ты умеешь?»
    // под полем четыре текстовые подсказки со значками: новый чат, прошлые чаты, слушать всегда, что ты умеешь
    void DrawQuickLinksAurora(const Layout& L) {
        const bool wake = Config::Get().wakeWord;
        struct Q { const char* id; Icon icon; const char* label; ImU32 ink; };
        const Q items[] = { { "##qNew", Icon::Chat, "Новый чат", Theme::InkSoft2() },
                            { "##qChats", Icon::History, "Прошлые чаты", g_chatsOpen ? Theme::Accent().WithAlpha(1.0f) : Theme::InkSoft2() },
                            { "##qWake", Icon::Wave, "Слушать всегда", wake ? Theme::Accent().WithAlpha(1.0f) : Theme::InkSoft2() },
                            { "##qSkills", Icon::Spark, "Что ты умеешь?", Theme::InkSoft2() } };
        constexpr int kCount = 4;
        const float fs = Theme::Mk(13), gap = Px(10);
        float total = -gap, widths[kCount];
        for (int i = 0; i < kCount; ++i) { widths[i] = Theme::Mk(14) + Theme::Mk(7) + Theme::body->CalcTextSizeA(fs, FLT_MAX, 0.0f, Lang::Tr(items[i].label)).x + Px(12); total += widths[i] + gap; }
        float x = std::round(L.dockCenterX - total * 0.5f);
        const float y = L.dockTop + L.dockHeight + Px(12);
        g_quickMin = ImVec2(x, y);
        g_quickMax = ImVec2(x + total, y + Px(28));
        for (int i = 0; i < kCount; ++i) {
            if (AuroraLink(items[i].id, ImVec2(x, y), items[i].icon, items[i].label, items[i].ink)) {
                if (i == 0) { ChatHistory::NewChat(); Caption::Set(IdleHint(wake)); g_chatsOpen = false; }
                if (i == 1) { g_chatsOpen = !g_chatsOpen; g_chatsToggled = true; }
                if (i == 2) { Config::Update([&](Settings& s) { s.wakeWord = !wake; }); Caption::Set(IdleHint(!wake)); }
                if (i == 3) { Brain::Interrupt(); Brain::Submit("что ты умеешь?"); }
            }
            if (i == 2 && ImGui::IsItemHovered())
                Widgets::Tooltip("%s", Lang::Tr(wake ? "Ави ждёт своё имя — нажми, чтобы выключить" : "включить: Ави будет ждать своё имя"));
            x += widths[i] + gap;
        }
    }

    void DrawQuickLinks(const Layout& L) {
        if (Theme::Aurora()) { DrawQuickLinksAurora(L); return; }
        const bool mic = g_app.micEnabled;
        struct Q { const char* id; Icon icon; const char* label; };
        (void)mic;
        const Q items[] = { { "##qHistory", Icon::Chevron, "весь разговор" }, { "##qChats", Icon::Book, "прошлые чаты" }, { "##qSkills", Icon::Spark, "что ты умеешь?" } };
        constexpr int kItems = 3;
        float total = 0, widths[kItems];
        for (int i = 0; i < kItems; ++i) { widths[i] = Px(14) + Px(7) + Widgets::TextSize(Theme::mono, Lang::Tr(items[i].label)).x + Px(16); total += widths[i]; }
        total += Px(40) * (kItems - 1);
        float x = std::round(L.dockCenterX - total * 0.5f);
        const float y = L.dockTop + L.dockHeight + Px(14);
        for (int i = 0; i < kItems; ++i) {
            if (LinkButton(items[i].id, ImVec2(x, y), items[i].icon, items[i].label, i == 0 ? Theme::kInkMuted : Theme::kInkSoft, Theme::mono)) {
                if (i == 0) g_chatFolded = false;
                if (i == 1) { g_chatsOpen = !g_chatsOpen; g_chatsToggled = true; }
                if (i == 2) { Brain::Interrupt(); Brain::Submit("что ты умеешь?"); }
            }
            x += widths[i] + Px(40);
        }
    }

    // ---------------------------------------------------------------- прошлые чаты (её просьба): открыть, переименовать, удалить
    void DrawPencil(ImDrawList* dl, ImVec2 c, float s, ImU32 col) {
        const ImVec2 a(c.x - s * 0.45f, c.y + s * 0.45f), b(c.x + s * 0.3f, c.y - s * 0.3f);
        dl->AddLine(a, b, col, Px(1.6f));
        dl->AddLine(ImVec2(b.x - s * 0.12f, b.y - s * 0.12f), ImVec2(b.x + s * 0.12f, b.y + s * 0.12f), col, Px(1.6f));
        dl->AddLine(ImVec2(a.x, a.y), ImVec2(a.x + s * 0.22f, a.y), col, Px(1.6f));
    }
    void DrawPastChats(const Layout& L) {
        if (!g_chatsOpen) return;
        static std::vector<ChatHistory::Item> s_items;
        static double s_listedAt = -10;
        static std::string s_renaming, s_confirm;
        static char s_name[160] = {};
        const double now = ImGui::GetTime();
        if (now - s_listedAt > 1.0) { s_items = ChatHistory::List(); s_listedAt = now; }

        const float width = std::min(Px(440), L.screen.x - Px(32)), rowH = Px(46);
        const float bottom = L.dockTop - Px(14);
        const float listH = std::clamp(rowH * std::max<size_t>(1, s_items.size()), rowH, std::max(rowH, bottom - g_titleHeight - Px(80)));
        const float height = listH + Px(62);
        const ImVec2 pos(std::round(L.dockCenterX - width * 0.5f), std::round(bottom - height));
        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(ImVec2(width, height));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##pastChats", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar();
        // всегда поверх главной: иначе её окно перехватывало мышь — строки не открывались и не удалялись
        if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        ImDrawList* dl = ImGui::GetWindowDrawList();
        Theme::Plate(dl, pos, ImVec2(pos.x + width, pos.y + height), Theme::SurfaceSolid(), Px(16), 0.4f);
        Widgets::Text(dl, Theme::semibold, ImVec2(pos.x + Px(18), pos.y + Px(16)), Theme::kInk, Lang::Tr("прошлые чаты"));
        if (Widgets::IconButton("##chatsClose", ImVec2(pos.x + width - Px(42), pos.y + Px(10)), Px(30), Icon::Close, false, false)) g_chatsOpen = false;
        if (Widgets::IconButton("##chatsNew", ImVec2(pos.x + width - Px(76), pos.y + Px(10)), Px(30), Icon::Plus, false, false)) { ChatHistory::NewChat(); g_chatsOpen = false; }
        if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("новый разговор"));

        ImGui::SetCursorScreenPos(ImVec2(pos.x + Px(8), pos.y + Px(50)));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
        ImGui::BeginChild("##chatsList", ImVec2(width - Px(16), listH), 0, ImGuiWindowFlags_NoBackground);
        if (s_items.empty()) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            Widgets::Text(dl, Theme::mono, ImVec2(p.x + Px(10), p.y + Px(12)), Theme::kInkMuted, Lang::Tr("пока пусто — чаты сохранятся сами"));
            ImGui::Dummy(ImVec2(1, rowH));
        }
        ImDrawList* ld = ImGui::GetWindowDrawList();
        const float w = ImGui::GetContentRegionAvail().x;
        std::string open, remove;
        for (const auto& it : s_items) {
            ImGui::PushID(it.id.c_str());
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 q(p.x + w, p.y + rowH - Px(4));
            const bool hover = ImGui::IsMouseHoveringRect(p, q) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem); // иначе в кадре нажатия кнопки пропадали
            if (hover || it.current) ld->AddRectFilled(p, q, Theme::Overlay(it.current ? 22 : 14), Px(10));
            const float bs = Px(28), by = p.y + (rowH - Px(4) - bs) * 0.5f;
            if (s_renaming == it.id) {
                ImGui::SetCursorScreenPos(ImVec2(p.x + Px(8), p.y + Px(6)));
                ImGui::SetNextItemWidth(w - Px(16));
                if (ImGui::IsWindowAppearing() || !ImGui::IsAnyItemActive()) ImGui::SetKeyboardFocusHere();
                const bool enter = ImGui::InputText("##rename", s_name, sizeof(s_name), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
                if (enter || (ImGui::IsItemDeactivated() && !ImGui::IsKeyPressed(ImGuiKey_Escape))) { ChatHistory::Rename(it.id, s_name); s_renaming.clear(); s_listedAt = -10; }
                else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) s_renaming.clear();
            } else {
                // название и дата; щелчок по строке — открыть
                ImGui::SetCursorScreenPos(p);
                if (ImGui::InvisibleButton("##row", ImVec2(w - (hover ? bs * 2 + Px(14) : 0), rowH - Px(4)))) open = it.id;
                if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ld->PushClipRect(p, ImVec2(q.x - (hover ? bs * 2 + Px(18) : Px(8)), q.y), true);
                Widgets::Text(ld, Theme::semibold, ImVec2(p.x + Px(12), p.y + Px(5)), it.current || hover ? Theme::kInk : Theme::kInkSoft, it.title.c_str());
                char sub[64];
                snprintf(sub, sizeof(sub), "%s · %d", it.when.c_str(), it.messages);
                Widgets::Text(ld, Theme::mono, ImVec2(p.x + Px(12), p.y + Px(23)), Theme::kInkMuted, sub);
                ld->PopClipRect();
                if (hover) { // кнопки видны у строки под мышкой: переименовать и удалить (второе нажатие — подтвердить)
                    const ImVec2 rp(q.x - bs * 2 - Px(10), by), dp(q.x - bs - Px(4), by);
                    ImGui::SetCursorScreenPos(rp);
                    if (ImGui::InvisibleButton("##ren", ImVec2(bs, bs))) { s_renaming = it.id; snprintf(s_name, sizeof(s_name), "%s", it.title.c_str()); s_confirm.clear(); }
                    const bool rh = ImGui::IsItemHovered();
                    if (rh) { ld->AddRectFilled(rp, ImVec2(rp.x + bs, rp.y + bs), Theme::Overlay(20), Px(8)); Widgets::Tooltip("%s", Lang::Tr("переименовать")); }
                    DrawPencil(ld, ImVec2(rp.x + bs * 0.5f, rp.y + bs * 0.5f), Px(12), rh ? Theme::kInk : Theme::kInkSoft);
                    const bool sure = s_confirm == it.id;
                    ImGui::SetCursorScreenPos(dp);
                    if (ImGui::InvisibleButton("##del", ImVec2(bs, bs))) { if (sure) remove = it.id; else s_confirm = it.id; }
                    const bool dh = ImGui::IsItemHovered();
                    if (dh || sure) ld->AddRectFilled(dp, ImVec2(dp.x + bs, dp.y + bs), sure ? IM_COL32(220, 70, 90, 200) : Theme::Overlay(20), Px(8));
                    if (dh) Widgets::Tooltip("%s", Lang::Tr(sure ? "нажми ещё раз — удалить насовсем" : "удалить"));
                    Widgets::DrawIcon(ld, Icon::Trash, ImVec2(dp.x + bs * 0.5f, dp.y + bs * 0.5f), Px(14), sure ? IM_COL32(255, 255, 255, 255) : dh ? Theme::kInk : Theme::kInkSoft);
                } else if (s_confirm == it.id) s_confirm.clear();
            }
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
            ImGui::Dummy(ImVec2(1, 0));
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        // по рамке, а не IsWindowHovered: в кадре нажатия кнопка становится активной, и окно «не под мышкой» — любой щелчок внутри закрывал список
        const bool inside = ImGui::IsMouseHoveringRect(pos, ImVec2(pos.x + width, pos.y + height), false);
        ImGui::End();
        if (!open.empty()) { ChatHistory::Open(open); g_chatFolded = false; g_chatsOpen = false; }
        if (!remove.empty()) { ChatHistory::Remove(remove); s_confirm.clear(); s_listedAt = -10; }
        if (!g_chatsToggled && !inside && s_renaming.empty() && (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1))) g_chatsOpen = false;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && s_renaming.empty()) g_chatsOpen = false;
        g_chatsToggled = false;
    }

    void DrawQuickPhrases(const Layout& L) {
        if (!Config::Get().quickPhrases) return;
        static const char* kPhrases[] = { "который час?", "скажи что-нибудь милое", "открой стим", "что ты умеешь?" };
        const float gap = Px(8);
        float total = -gap;
        for (const char* phrase : kPhrases) total += Widgets::TextSize(Theme::semibold, phrase).x + Px(28) + gap;
        if (total > L.screen.x - Px(32)) return; // окно слишком узкое — прячем подсказки

        float x = L.dockCenterX - total * 0.5f;
        const float y = L.dockTop + L.dockHeight + Px(14);
        for (int i = 0; i < IM_ARRAYSIZE(kPhrases); ++i) {
            ImGui::PushID(i);
            ImVec2 size;
            if (Widgets::Chip("##chip", ImVec2(x, y), kPhrases[i], &size)) {
                Brain::Interrupt();
                Brain::Submit(kPhrases[i]);
            }
            ImGui::PopID();
            x += size.x + gap;
        }
    }

    // ---------------------------------------------------------------- нижняя строка
    // Строка статуса: имя слева, «таблетки» AI · STT · TTS по центру (подсвечены, когда готовы), время ответа рядом
    void DrawFooter(ImDrawList* dl, const Layout& L) {
        const ImVec2 shift = HomeLayout::Shift("footer", L.screen); // строку можно поднять наверх — двигается целиком
        const float y = L.screen.y - Px(30) + shift.y;
        const float left = Px(22) + shift.x, right = L.screen.x + shift.x;
        (void)left; // ник слева убран по просьбе владелицы
        if (true) { (void)y; (void)right; return; } // «таблетки» AI · STT · TTS убраны — ей не нужны

        struct Chip { Icon icon; const char* label; int state; };
        const Chip chips[] = { { Icon::Spark, "AI", g_app.aiChecked ? (g_app.aiReady ? 1 : 2) : 0 },
                               { Icon::Mic, "STT", g_app.audioReady && g_app.micEnabled ? 1 : 0 },
                               { Icon::Wave, "TTS", g_app.ttsReady ? 1 : 0 } };
        const float chipH = Px(26), gap = Px(6);
        float total = -gap;
        for (const Chip& c : chips) total += Px(34) + Widgets::TextSize(Theme::semibold, c.label).x + gap;
        float x = L.screen.x * 0.5f - total * 0.5f + shift.x;
        for (const Chip& c : chips) {
            const float w = Px(34) + Widgets::TextSize(Theme::semibold, c.label).x;
            const ImVec2 a(x, y - Px(5)), b(x + w, y - Px(5) + chipH);
            const bool on = c.state == 1;
            dl->AddRectFilled(a, b, on ? Theme::Accent().WithAlpha(0.16f) : Theme::Overlay(8), chipH * 0.5f);
            dl->AddRect(a, b, on ? Theme::Accent().WithAlpha(0.35f) : Theme::Overlay(18), chipH * 0.5f);
            const ImU32 color = c.state == 2 ? Theme::kBad : on ? Theme::kInk : Theme::kInkMuted;
            Widgets::DrawIcon(dl, c.icon, ImVec2(a.x + Px(14), (a.y + b.y) * 0.5f), Px(12), color);
            Widgets::Text(dl, Theme::semibold, ImVec2(a.x + Px(24), (a.y + b.y) * 0.5f - Theme::semibold->LegacySize * 0.5f), color, c.label);
            x += w + gap;
        }
        if (const int latency = g_app.lastLatencyMs.load(); latency >= 0) {
            char text[48];
            sprintf_s(text, "%.1f с", latency / 1000.0f);
            Widgets::Text(dl, Theme::semibold, ImVec2(x + Px(8), y), Theme::kInkMuted, text);
        }

        // «слушать всегда» теперь в поле ввода — здесь остаётся только «экономия», у правого края
        const float toggleX = right - Px(12);
        // «экономия» — левее; если окно узкое и место занято таблетками по центру, не показываем
        const char* ecoLabel = Lang::Tr("игровой режим");
        const float ecoX = toggleX - Px(40) - Widgets::TextSize(Theme::semibold, ecoLabel).x;
        if (EcoMode::Active() && ecoX > x + Px(70)) { // игровой режим убран: переключатель виден, только если он остался включённым — чтобы выключить
            bool eco = EcoMode::Active();
            if (Widgets::Toggle("##ecomode", ImVec2(ecoX, y - Px(1)), &eco, Theme::Accent().WithAlpha(1.0f))) EcoMode::RequestToggle();
            if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr(EcoMode::Busy() ? "переключаю…" : "Игровой режим: фоновые программы притихнут, все ресурсы — игре"));
            Widgets::Text(dl, Theme::semibold, ImVec2(ecoX + Px(40), y), EcoMode::Active() ? Theme::kInk : Theme::kInkMuted, ecoLabel);
        }
        HomeLayout::Report("footer", "нижняя строка", ImVec2(left - Px(10), y - Px(10)), ImVec2(right - Px(12), y + Px(26)), HomeLayout::kFixed);
    }

    // «Назад» / «вперёд» боковыми кнопками мыши: история вкладок и разделов настроек, как в браузере
    struct Place { int tab, page; bool operator==(const Place& o) const { return tab == o.tab && page == o.page; } };
    std::vector<Place> g_trail;
    int g_trailAt = -1;
    Place Here() { return { OpenTab(), SettingsPage::IsOpen() ? SettingsPage::Page() : -1 }; }
    void RememberPlace() {
        const Place now = Here();
        if (g_trailAt >= 0 && g_trail[g_trailAt] == now) return;
        g_trail.resize(g_trailAt + 1); // ушли куда-то новое — «вперёд» больше некуда
        g_trail.push_back(now);
        if (g_trail.size() > 60) g_trail.erase(g_trail.begin());
        g_trailAt = static_cast<int>(g_trail.size()) - 1;
    }
    void GoTrail(int step) {
        const int to = g_trailAt + step;
        if (to < 0 || to >= static_cast<int>(g_trail.size())) return;
        g_trailAt = to;
        const Place p = g_trail[to];
        if (OpenTab() != p.tab)
            for (int i = 0; i < static_cast<int>(g_navVisible.size()); ++i) if (g_navVisible[i] == p.tab) { OpenNavTab(i); break; }
        if (p.tab == 3) SettingsPage::SetPage(p.page);
    }

    void HandleHotkeys() {
        const ImGuiIO& io = ImGui::GetIO();
        if (!HomeLayout::Editing()) {
            // боковая кнопка «назад»: сначала шаг назад внутри открытого раздела (подстраница настроек → список настроек,
            // в «Процессах» — свернуть раскрытое), и только потом — на прошлую вкладку
            if (ImGui::IsMouseClicked(3)) {
                if (SettingsPage::IsOpen() ? !SettingsPage::Back() : ProcessesPage::IsOpen() ? !ProcessesPage::Back() : true) {
                    // со списка настроек — на прошлую вкладку, а не обратно в раздел, из которого только что вышли
                    int to = g_trailAt - 1;
                    if (OpenTab() == 3) while (to >= 0 && g_trail[to].tab == 3) --to;
                    if (to >= 0) GoTrail(to - g_trailAt);
                }
            }
            else if (ImGui::IsMouseClicked(4)) GoTrail(1);  // «вперёд»
        }
        RememberPlace();
        // Ctrl+Q / Ctrl+E — соседняя вкладка сверху (назад / вперёд, по кругу)
        if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && !g_navVisible.empty() && !HomeLayout::Editing()) {
            const int step = ImGui::IsKeyPressed(ImGuiKey_Q, false) ? -1 : ImGui::IsKeyPressed(ImGuiKey_E, false) ? 1 : 0;
            if (step) {
                const int count = static_cast<int>(g_navVisible.size());
                int place = 0;
                for (int i = 0; i < count; ++i) if (g_navVisible[i] == OpenTab()) place = i;
                OpenNavTab(((place + step) % count + count) % count);
            }
        }
        // стрелки: вверх/вниз — листать, влево/вправо — двигать вбок (на холсте сценариев — двигают сам холст)
        if (!io.WantTextInput && !io.KeyCtrl && !io.KeyAlt) {
            const float x = (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) ? 1.0f : 0.0f) - (ImGui::IsKeyPressed(ImGuiKey_RightArrow) ? 1.0f : 0.0f);
            const float y = (ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? 1.0f : 0.0f) - (ImGui::IsKeyPressed(ImGuiKey_DownArrow) ? 1.0f : 0.0f);
            if (x != 0.0f || y != 0.0f) {
                if (ScenariosPage::IsOpen()) ScenariosPage::Pan(x * Px(80), y * Px(80));
                else ImGui::GetIO().AddMouseWheelEvent(x, y); // как колёсико: страница листается плавно, как обычно
            }
        }
        if (!io.WantTextInput && !SettingsPage::IsOpen() && !ScenariosPage::IsOpen() && !ProcessesPage::IsOpen()) {
            if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) Brain::ToggleListening();
            if (ImGui::IsKeyPressed(ImGuiKey_H, false)) g_chatFolded = !g_chatFolded;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !HomeLayout::Editing()) { // в редактировании Esc только выходит из него
            if (SettingsPage::IsOpen()) SettingsPage::Close();
            else if (ScenariosPage::IsOpen()) { if (!ScenariosPage::KeepsEscape()) ScenariosPage::Close(); } // в «Рисую сама» Esc выходит из рисования
            else if (ProcessesPage::IsOpen()) ProcessesPage::Close();
            else if (g_historyOpen) g_historyOpen = false;
            else {
                Brain::Interrupt();
                g_app.pttArmed = false;
            }
        }
    }

    // ---------------------------------------------------------------- история
    void DrawHistory(const Layout& L, float dt) {
        g_historyAnim += ((g_historyOpen ? 1.0f : 0.0f) - g_historyAnim) * Theme::Ease(dt, 7.4f);
        if (g_historyAnim < 0.01f) return;

        const float width = std::min(Px(400) * HomeLayout::Scale("history"), L.screen.x - Px(24));
        const float ease = 1.0f - std::pow(1.0f - g_historyAnim, 3.0f);
        const float shiftX = std::min(0.0f, HomeLayout::Shift("history", L.screen).x); // шторку можно отодвинуть от правого края
        const float panelX = std::max(Px(12), L.screen.x - Px(12) - width * ease + (1.0f - ease) * Px(24) + shiftX);
        ImGui::SetNextWindowPos(ImVec2(panelX, g_titleHeight + Px(4)));
        HomeLayout::Report("history", "шторка разговора", ImVec2(panelX, g_titleHeight + Px(4)), ImVec2(panelX + width, L.screen.y - Px(12)), HomeLayout::kBoth);
        ImGui::SetNextWindowSize(ImVec2(width, L.screen.y - g_titleHeight - Px(16)));

        ImGui::Begin("##history", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetWindowPos();
        Widgets::Text(dl, Theme::display, ImVec2(origin.x + Px(20), origin.y + Px(18)), Theme::kInk, "разговор");

        ImGui::SetCursorPos(ImVec2(width - Px(150), Px(18)));
        ImGui::PushFont(Theme::semibold, Theme::semibold->LegacySize);
        if (ImGui::Button("очистить")) ChatHistory::NewChat();
        ImGui::PopFont();
        if (Widgets::IconButton("##historyClose", ImVec2(origin.x + width - Px(48), origin.y + Px(14)), Px(32), Icon::Close)) g_historyOpen = false;

        ImGui::SetCursorPos(ImVec2(Px(16), Px(64)));
        ImGui::BeginChild("##messages", ImVec2(width - Px(32), 0));
        const auto messages = Chat::Snapshot();
        const float contentWidth = ImGui::GetContentRegionAvail().x;
        if (messages.empty()) {
            const char* empty = "тут будет наш разговор ✦";
            ImGui::SetCursorPos(ImVec2((contentWidth - Widgets::TextSize(Theme::body, empty).x) * 0.5f, Px(120)));
            ImGui::TextDisabled("%s", empty);
        }
        for (const auto& message : messages) Widgets::ChatBubble(message, contentWidth);

        // прокрутка вниз, когда появилось новое или дописывается ответ
        static size_t s_lastCount = 0, s_lastLength = 0;
        const size_t length = messages.empty() ? 0 : messages.back().text.size();
        if (messages.size() != s_lastCount || length != s_lastLength) ImGui::SetScrollHereY(1.0f);
        s_lastCount = messages.size();
        s_lastLength = length;

        ImGui::EndChild();
        ImGui::End();
    }

}

// ---------------------------------------------------------------------
void Ui::Init(HWND window) {
    g_window = window;
    g_titleHeight = Px(64); // меню «парит» чуть ниже края окна
    Visuals::Init();
}

void Ui::Frame(float dt, bool active) {
    g_time += dt;
    static const bool s_splash = Config::Value("look", "splash", "1") == "1";
    if (!s_splash) g_splashOff = true;
    if (SplashLeaving()) g_intro = std::min(1.0f, g_intro + dt * 1.1f); // главная проявляется, когда заставка уходит
    static bool s_setupChecked = false;
    if (!s_setupChecked) { s_setupChecked = true; if (SetupWizard::Needed()) SetupWizard::Open(); } // первый запуск — знакомство
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const Mood mood = CurrentMood();
    const Settings settings = Config::Get();
    SyncWallpaper(settings);
    UpdateIdle(dt, active);
    Theme::Apply(settings);
    Theme::UpdatePalette(mood, dt);

    Layout L;
    L.screen = screen;
    // логотип (или персонаж из «Кто в центре») — маленький знак над надписью; нажми — и говори
    L.orbRadius = Px(20) * (0.7f + 0.3f * Intro(0.0f));
    L.orbCenter = ImVec2(screen.x * 0.5f, std::round(g_titleHeight + (screen.y - g_titleHeight) * 0.34f) - Px(86));
    // по образцу Astra: крупная надпись чуть выше середины, под ней — большое поле ввода и быстрые действия
    L.heroY = std::round(g_titleHeight + (screen.y - g_titleHeight) * 0.34f);
    const bool aurora = Theme::Aurora();
    g_composerAnim += ((((g_composerOpen && !aurora) || HasShot() || g_shotBusy) ? 1.0f : 0.0f) - g_composerAnim) * Theme::Ease(dt, 12.0f);
    L.dockHeight = Px(60) + Px(52) * (g_composerAnim * g_composerAnim * (3 - 2 * g_composerAnim)); // свёрнуто — одна строка
    L.dockTop = L.heroY + Px(118) + (1.0f - Intro(0.25f)) * Px(30); // поле ввода выезжает снизу
    if (aurora) { // его выбор 27.11 — «капсула»: строка приветствия, под ней стекло — поле ввода и строка погоды и музыки
        static float s_media = 0; // строка музыки в капсуле появляется и уходит плавно
        Theme::Motion::To(s_media, HomeWidgets::CapsuleHasMedia() ? 1.0f : 0.0f, dt, Theme::Motion::kNormal);
        g_capsuleMedia = s_media;
        L.dockHeight = kCapsuleInput * Theme::dpi + kCapsuleRow * Theme::dpi * s_media + Px(42) * (g_composerAnim * g_composerAnim * (3 - 2 * g_composerAnim));
        L.dockTop = std::round(g_titleHeight + (screen.y - g_titleHeight) * 0.42f - L.dockHeight * 0.5f) + (1.0f - Intro(0.25f)) * Px(30);
        L.heroY = L.dockTop - Px(12);
    }
    g_chatAnim += ((HasConversation() ? 1.0f : 0.0f) - g_chatAnim) * Theme::Ease(dt, 6.0f);
    { // идёт разговор — поле ввода плавно уезжает вниз, освобождая место под ленту
        const float e = g_chatAnim * g_chatAnim * (3 - 2 * g_chatAnim);
        L.dockTop += (screen.y - L.dockHeight - Px(104) - L.dockTop) * e; // ниже — быстрые действия и нижняя строка
    }
    L.dockCenterX = screen.x * 0.5f;
    { // «Полная кастомизация»: свои места и размеры блоков
        const ImVec2 orb = HomeLayout::Shift("orb", screen), dock = HomeLayout::Shift("dock", screen);
        L.orbCenter = ImVec2(L.orbCenter.x + orb.x, L.orbCenter.y + orb.y);
        L.orbRadius *= HomeLayout::Scale("orb");
        L.dockTop += dock.y;
        L.dockCenterX += dock.x;
        L.dockScale = HomeLayout::Scale("dock");
    }

    ImDrawList* background = ImGui::GetBackgroundDrawList();
    Visuals::BackdropOptions backdrop;
    backdrop.style = Config::Value("look", "backdrop_on", "1") == "1" ? static_cast<int>(settings.backdrop) : 0; // галочка у «Фон»
    backdrop.speed = settings.backdropSpeed / 100.0f;
    backdrop.animate = (active || settings.animateInactive || g_idle > 0) && !EcoMode::Active(); // экономия: фон замирает
    // акрил Windows виден только на главном экране; под страницами фон Ани плотный — сквозь них видно её, а не рабочий стол
    const float page = std::max({ SettingsPage::Visibility(), ScenariosPage::Visibility(), ProcessesPage::Visibility() });
    const float effectOpacity = Graphics::Transparent() && settings.windowEffect > 0 ? settings.windowOpacity / 100.0f : 1.0f;
    backdrop.opacity = effectOpacity + (1.0f - effectOpacity) * page;
    backdrop.wallpaperDim = settings.wallpaperDim / 100.0f;
    backdrop.customColor = settings.animationColor >= 0;
    if (backdrop.customColor) backdrop.color = Theme::FromRgb(settings.animationColor);
    Visuals::DrawBackground(background, screen, dt, backdrop);
    if (page < 0.97f && g_chatAnim < 0.5f && g_idle < 0.99f && !Theme::Aurora()) { const int v0 = background->VtxBuffer.Size; Visuals::DrawOrb(background, L.orbCenter, L.orbRadius, mood, g_time, dt); if (g_idle > 0) ScaleAlpha(background, v0, 1.0f - g_idle); } // под страницами сфера не просвечивает; в чате её место занимает лента
    if (!IsZoomed(g_window) && !Theme::Aurora()) { // в окне — мягкий край (минимализм — ровный фон без полос): фон и рисунки плавно растворяются к рамке, по контуру тонкий свет
        // два слоя: широкий и слабый + узкий у самой рамки — переход без заметной границы
        const ImU32 clear = Theme::Background(1).WithAlpha(0.0f);
        static const float kBands[3] = { 260.0f, 130.0f, 46.0f }, kAlpha[3] = { 0.24f, 0.26f, 0.3f }; // три слоя — переход совсем незаметный
        for (int layer = 0; layer < 3; ++layer) {
            const float band = Px(kBands[layer]);
            const ImU32 edge = Theme::Background(1).WithAlpha(kAlpha[layer]);
            background->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(band, screen.y), edge, clear, clear, edge);
            background->AddRectFilledMultiColor(ImVec2(screen.x - band, 0), screen, clear, edge, edge, clear);
            background->AddRectFilledMultiColor(ImVec2(0, screen.y - band), screen, clear, clear, edge, edge);
            background->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(screen.x, band * 0.6f), edge, edge, clear, clear);
        }
    }

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(screen);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f); // без рамки ImGui по краю всего окна — это была светлая линия у края
    ImGui::Begin("##main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawHeader(dl, L, mood, dt);
    const bool covered = SettingsPage::Covers() || ScenariosPage::Covers() || ProcessesPage::Covers(); // под страницами главный экран не рисуем — не просвечивает и быстрее
    if (!covered) {
        if (g_chatAnim < 0.5f) { if (!Theme::Aurora()) DrawOrbButton(L); DrawHero(dl, L); }
        if (g_chatAnim > 0.02f) DrawFeed(L, std::clamp((g_chatAnim - 0.3f) / 0.7f, 0.0f, 1.0f));
        DrawComposer(dl, L, mood);
        if (g_composerAnim > 0.6f && !Theme::Aurora()) DrawQuickLinks(L); // быстрые действия под стрелкой; в «капсуле» — в меню «+»
        DrawPastChats(L);
        // значки слева убраны по просьбе владелицы
        if (!Theme::Aurora()) DrawFooter(dl, L); // в минимализме строки состояния внизу нет (его просьба): там кольца нагрузки и курс
    }
    // погода слева — если между краем окна и кольцами сферы хватает места (рисуем последней: раскрытая — поверх всего)
    const float weatherLeft = Px(20) - (1.0f - Intro(0.35f)) * Px(40); // выезжает слева
    const bool pageOpen = SettingsPage::IsOpen() || ScenariosPage::IsOpen() || ProcessesPage::IsOpen();
    const bool editing = HomeLayout::Editing();
    if (!covered) {
        const float dockW = std::min(screen.x - Px(32), Px(720) * L.dockScale);
        const bool orbShown = Theme::Cozy() || Theme::CozyAtmosphere() || CozyArt::Mascot() != CozyArt::kMascotLogo; // в центре ничего — и блока «сфера» в «Редактировании» нет
        if (orbShown) HomeLayout::Report("orb", "сфера", ImVec2(L.orbCenter.x - L.orbRadius * 1.15f, L.orbCenter.y - L.orbRadius * 1.15f),
                           ImVec2(L.orbCenter.x + L.orbRadius * 1.15f, L.orbCenter.y + L.orbRadius * 1.15f), HomeLayout::kBoth);
        const float realW = ComposerWidth(screen, L.dockScale); (void)dockW; // рамка ровно по полю ввода (обучение подсвечивало шире)
        HomeWidgets::SetDockTop(std::round(L.dockTop));
        HomeLayout::Report("dock", "поле ввода", ImVec2(std::round(L.dockCenterX - realW * 0.5f), std::round(L.dockTop)), ImVec2(std::round(L.dockCenterX - realW * 0.5f) + realW, std::round(L.dockTop) + L.dockHeight), HomeLayout::kBoth);
    }
    const ImVec2 weatherShift = HomeLayout::Shift("weather", screen), widgetsShift = HomeLayout::Shift("widgets", screen);
    const bool custom = editing || HomeLayout::Moved("orb"); // свои места — показываем всё, тесноту решает сам пользователь
    const bool weatherMoved = custom || HomeLayout::Moved("weather"), widgetsMoved = custom || HomeLayout::Moved("widgets") || HomeWidgets::AnyMoved();
    const float sideRoom = (screen.x - ComposerWidth(screen, L.dockScale)) * 0.5f; // место по бокам от поля
    const bool chips = HomeWidgets::ChipsMode(); // его выбор: виджеты — строкой таблеток внизу, а не карточками по бокам
    const bool auroraHome = Theme::Aurora(); // «Аврора»: погода, курс, музыка и процессор — одной строкой стеклянных виджетов внизу
    if (!covered && !auroraHome && settings.weatherWidget && HomeWidgets::Visible() && (weatherMoved || sideRoom > WeatherWidget::MiniWidth() + Px(40))) { // погода — сбоку слева и с таблетками (его схема)
        const float centerY = g_titleHeight + (screen.y - g_titleHeight) * 0.36f + weatherShift.y; // место сферы по умолчанию + свой сдвиг
        WeatherWidget::Draw(dl, weatherLeft + weatherShift.x, centerY, g_titleHeight + Px(8), weatherMoved ? screen.y - Px(12) : L.dockTop - Px(12), !pageOpen && !editing, dt);
        ImVec2 a, b;
        WeatherWidget::Bounds(a, b);
        HomeLayout::Report("weather", "погода", a, b, HomeLayout::kFixed);
    }
    // слева сверху — уведомления (свои и Windows), над погодой; выключаются в «Виджетах»
    if (!covered && !auroraHome && !pageOpen && HomeWidgets::Visible() && Config::Value("widgets", "notify", "1") == "1") {
        const float nw = Theme::Px(280);
        const ImVec2 ns = HomeLayout::Shift("w_notify", screen); // справа внизу (его схема)
        const bool nMoved = custom || HomeLayout::Moved("w_notify");
        if (nMoved || sideRoom > nw + Px(40)) {
            // снизу слева: над нижней строкой, под погодой; высота — по прошлому кадру, чтобы низ стоял на месте
            ImVec2 wa(0, g_titleHeight), wb(0, g_titleHeight);
            if (settings.weatherWidget) WeatherWidget::Bounds(wa, wb);
            static float s_height = Px(110);
            const float bottom = screen.y - Px(12) + ns.y; // в самом углу окна (её просьба)
            const float ceiling = g_titleHeight + Px(8); (void)wa; (void)wb; // справа погоды нет — до самой шапки
            const float top = std::max(ceiling, bottom - s_height);
            const ImVec2 at(screen.x - nw - Px(12) + ns.x, top);
            const float h = Notifications::Draw(dl, at, nw, bottom - ceiling, dt, Intro(0.4f));
            if (h > 0) s_height = h;
            if (h > 0) HomeLayout::Report("w_notify", "уведомления", at, ImVec2(at.x + nw, at.y + h), HomeLayout::kFixed);
        }
    }
    // справа — «Система» и «Сейчас играет», если между сферой и краем хватает места
    if (!covered && !auroraHome && chips && !pageOpen && g_chatAnim < 0.5f) // минимализм: на главной никаких карточек — погода и время в строке состояния
        HomeWidgets::DrawChips(dl, screen.x * 0.5f, screen.y - Px(58) + g_chatAnim * Px(60), dt, Intro(0.45f) * (1.0f - g_chatAnim * 2.0f));
    if (!covered && !auroraHome && !chips && (widgetsMoved || sideRoom > HomeWidgets::Width() + Px(40))) {
        HomeWidgets::Draw(dl, screen.x - Px(20) + widgetsShift.x, g_titleHeight + Px(12) + widgetsShift.y, widgetsMoved ? screen.y - Px(12) : L.dockTop - Px(12), dt, Intro(0.45f), widgetsMoved ? 0.0f : L.dockCenterX + ComposerWidth(screen, L.dockScale) * 0.5f + Px(16)); // не заходит на поле и надпись
        // карточки сообщают о себе сами (w_clock, w_system…) — каждую можно двигать отдельно
    }
    if (!pageOpen && !auroraHome && HomeWidgets::Visible() && Config::Value("widgets", "clock", "1") == "1") { // время — просто текстом под меню, без плашки (выключается в «Виджетах»)
        SYSTEMTIME now{};
        GetLocalTime(&now);
        static const char* kDays[] = { "воскресенье", "понедельник", "вторник", "среда", "четверг", "пятница", "суббота" };
        static const char* kMonths[] = { "января", "февраля", "марта", "апреля", "мая", "июня", "июля", "августа", "сентября", "октября", "ноября", "декабря" };
        char time[8];
        snprintf(time, sizeof(time), "%02d:%02d", now.wHour, now.wMinute);
        const std::string date = Lang::IsEnglish() ? std::string(Lang::Tr(kMonths[now.wMonth - 1])) + " " + std::to_string(now.wDay) + ", " + Lang::Tr(kDays[now.wDayOfWeek])
                                                   : std::to_string(now.wDay) + " " + kMonths[now.wMonth - 1] + ", " + kDays[now.wDayOfWeek];
        const ImVec2 shift = HomeLayout::Shift("w_clock", screen);
        if (Theme::Aurora()) { // «Аврора»: одной строкой «17:45  понедельник, 23 ноября», 13 px с разрядкой
            const std::string line = Lang::IsEnglish() ? std::string(Lang::Tr(kDays[now.wDayOfWeek])) + ", " + Lang::Tr(kMonths[now.wMonth - 1]) + " " + std::to_string(now.wDay)
                                                       : std::string(kDays[now.wDayOfWeek]) + ", " + std::to_string(now.wDay) + " " + kMonths[now.wMonth - 1];
            const float fs = Theme::Mk(13), track = fs * 0.08f, gap = Theme::Mk(10);
            const float tw = Theme::TrackedWidth(Theme::semibold, fs, time, track), lw = Theme::TrackedWidth(Theme::body, fs, line.c_str(), track);
            const float top = g_navMax.y + Theme::Mk(20) + shift.y, x0 = std::round(screen.x * 0.5f + shift.x - (tw + gap + lw) * 0.5f);
            const float alpha = Intro(0.3f);
            const auto fade = [&](ImU32 c) { return (c & 0x00FFFFFF) | (static_cast<ImU32>(((c >> 24) & 0xFF) * alpha) << 24); };
            Theme::TrackedText(dl, Theme::semibold, fs, ImVec2(x0, top), fade(Theme::kInk), time, track);
            Theme::TrackedText(dl, Theme::body, fs, ImVec2(x0 + tw + gap, top), fade(Theme::InkSoft2()), line.c_str(), track);
            HomeLayout::Report("w_clock", "время", ImVec2(x0 - Px(8), top - Px(4)), ImVec2(x0 + tw + gap + lw + Px(8), top + fs + Px(8)), HomeLayout::kFixed);
        } else {
        const ImVec2 ts = Widgets::TextSize(Theme::display, time), ds = Widgets::TextSize(Theme::semibold, date.c_str());
        const float top = g_navMax.y + Px(14) + shift.y, cx = screen.x * 0.5f + shift.x;
        const float alpha = Intro(0.3f);
        const ImU32 ink = Theme::kInk, muted = Theme::kInkMuted;
        auto fade = [&](ImU32 c) { return (c & 0x00FFFFFF) | (static_cast<ImU32>(((c >> 24) & 0xFF) * alpha) << 24); };
        Widgets::Text(dl, Theme::display, ImVec2(std::round(cx - ts.x * 0.5f), top), fade(ink), time);
        Widgets::Text(dl, Theme::semibold, ImVec2(std::round(cx - ds.x * 0.5f), top + ts.y + Px(2)), fade(muted), date.c_str());
        const float w = std::max(ts.x, ds.x);
        HomeLayout::Report("w_clock", "время", ImVec2(cx - w * 0.5f - Px(8), top - Px(4)), ImVec2(cx + w * 0.5f + Px(8), top + ts.y + ds.y + Px(8)), HomeLayout::kFixed);
        }
    }
    HandleHotkeys();
    ImGui::End();

    (void)&DrawHistory; // шторка «разговор» справа больше не показывается: чат только по центру
    if (SettingsPage::PollReveal()) { ScenariosPage::Close(); ProcessesPage::Close(); } // «где настройка …?»
    if (ScenariosPage::PollAdded()) { SettingsPage::Close(); ProcessesPage::Close(); }   // Аня собрала сценарий
    if (SettingsPage::IsOpen() && ScenariosPage::IsOpen()) ScenariosPage::Close(); // открыта может быть только одна страница
    if (SettingsPage::IsOpen() && ProcessesPage::IsOpen()) ProcessesPage::Close();
    if (ScenariosPage::IsOpen() && ProcessesPage::IsOpen()) ProcessesPage::Close(); // две страницы сразу — «Процессы» просвечивали под «Сценариями»
    ScenariosPage::Draw(screen, g_titleHeight, dt);
    ProcessesPage::Draw(screen, g_titleHeight, dt);
    SettingsPage::Draw(screen, g_titleHeight, dt);
    { // «Редактирование»: на «Сценариях» правый клик занят блоками схемы
        const char* page = ScenariosPage::IsOpen() ? nullptr : SettingsPage::IsOpen() ? "set_" : ProcessesPage::IsOpen() ? "proc_" : "";
        HomeLayout::ContextMenu(page && !SetupWizard::IsOpen() && !Tour::Active());
        HomeLayout::DrawEditor(screen, g_titleHeight, page);
    }
    SetupWizard::Draw(screen, g_titleHeight, dt);
    Tour::Draw(screen, dt, SetupWizard::IsOpen());
    g_app.setupOpen = SetupWizard::IsOpen() || Tour::Active();
    Toast::Draw(screen, dt);
    EcoMode::Draw(screen.x, screen.y, dt); // окно «что будет ограничено» и итог выключения
    ApplyWindowOptions(settings);
    if (SplashActive()) DrawSplash(screen, dt); // поверх всего
}

void Ui::WindowAppear() { g_winT = 0.0f; g_winDir = 1; }

void Ui::ApplyWindowAnim(ImDrawData* data) { // появление и сворачивание окна: 0,98 → 1 и проявление за 0,25 с (Motion::kNormal)
    if (!data || g_winDir == 0) return;
    const float dt = std::min(ImGui::GetIO().DeltaTime, 1.0f / 15.0f);
    g_winT = std::clamp(g_winT + g_winDir * dt / Theme::Motion::kNormal, 0.0f, 1.0f);
    const float e = Theme::Motion::Out(g_winT);
    if (g_winDir > 0 && g_winT >= 1.0f) { g_winDir = 0; return; }
    const ImVec2 c(data->DisplayPos.x + data->DisplaySize.x * 0.5f, data->DisplayPos.y + data->DisplaySize.y * 0.5f);
    const float scale = 0.98f + 0.02f * e;
    for (int i = 0; i < data->CmdListsCount; ++i) {
        ImDrawList* list = data->CmdLists[i];
        for (ImDrawVert& v : list->VtxBuffer) {
            v.pos = ImVec2(c.x + (v.pos.x - c.x) * scale, c.y + (v.pos.y - c.y) * scale);
            v.col = (v.col & 0x00FFFFFFu) | (static_cast<ImU32>((v.col >> 24) * e) << 24); // проступает из цвета фона темы
        }
    }
    if (g_winDir < 0 && g_winT <= 0.0f) { g_winDir = 0; g_winT = 1.0f; ShowWindow(g_window, SW_MINIMIZE); } // ушли — сворачиваем по-настоящему
}

void Ui::ApplyIdle(ImDrawData* data) { // всё, кроме фона, плавно гаснет
    if (!data || g_idle <= 0) return;
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    for (int i = 0; i < data->CmdListsCount; ++i)
        if (data->CmdLists[i] != bg) ScaleAlpha(data->CmdLists[i], 0, 1.0f - g_idle);
}

void Ui::DebugChats() { g_chatsOpen = true; g_chatsToggled = true; }

void Ui::DebugSplash(float t) {
    g_splashFrozen = t >= 0.0f;
    if (t >= 0.0f) { g_splash = t; g_splashOut = -1.0f; }
}

void Ui::SetHistory(bool open) { g_chatFolded = !open; }

float Ui::TitleHeight() { return g_titleHeight; } // настройки начинаются под шапкой — её можно тянуть всегда

bool Ui::IsCaption(float x, float y) {
    if (y >= g_titleHeight || x >= g_titleButtonsLeft - Px(8) || HomeLayout::HitsBlock(x, y)) return false;
    return !(x >= g_navMin.x && x <= g_navMax.x && y >= g_navMin.y && y <= g_navMax.y);
}
