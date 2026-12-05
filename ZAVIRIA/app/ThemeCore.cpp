#include "ThemeCore.h"

#include "Platform.h"
#include "Settings.h"
#include "TextUtils.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

float Theme::dpi = 1.0f;
Theme::U32 Theme::kInk = 0xFFFAEFF4;
Theme::U32 Theme::kInkSoft = 0xAAFAEFF4;
Theme::U32 Theme::kInkMuted = 0x6EFAEFF4;

namespace {
    using Theme::Color;

    Color g_accent = { 180, 160, 250 };
    Color g_ink = { 244, 239, 250 };
    Theme::LookColors g_look = { { 32, 32, 32 }, { 26, 26, 26 }, { 44, 44, 44 } };

    struct FontFace { const char* regular; const char* bold; };
    constexpr FontFace kFaces[] = {
        { "", "" }, { "segoeui.ttf", "seguisb.ttf" }, { "consola.ttf", "consolab.ttf" },
        { "bahnschrift.ttf", "bahnschrift.ttf" }, { "calibri.ttf", "calibrib.ttf" }, { "trebuc.ttf", "trebucbd.ttf" },
        { "verdana.ttf", "verdanab.ttf" }, { "georgia.ttf", "georgiab.ttf" }, { "times.ttf", "timesbd.ttf" },
        { "comic.ttf", "comicbd.ttf" }, { "segoepr.ttf", "segoeprb.ttf" },
        { "@Comfortaa.ttf", "@Comfortaa.ttf" }, { "@Neucha.ttf", "@Neucha.ttf" },
        { "segoesc.ttf", "segoescb.ttf" }, { "Inkfree.ttf", "Inkfree.ttf" } }; // 13–14 — почерки (его просьба 03.12)
    constexpr int kFaceCount = static_cast<int>(sizeof(kFaces) / sizeof(kFaces[0]));

    int g_override = -1;
    int g_face = 0, g_fontScale = 100, g_mode = 0, g_atmosphere = 0, g_cozyAccent = 0;
    float g_systemDpi = 1.0f;
    bool g_light = false, g_paper = false, g_optionsRead = false;
    ULONGLONG g_modeChecked = 0;

    std::string FontFileOf(const std::string& registryName) {
        char file[260] = {};
        DWORD size = sizeof(file);
        if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", registryName.c_str(), RRF_RT_REG_SZ, nullptr, file, &size) != ERROR_SUCCESS) return {};
        const std::string name = file;
        return name.find('\\') == std::string::npos ? name : std::string();
    }

    void SystemFont(std::string& regular, std::string& bold) {
        regular = "segoeui.ttf"; bold = "seguisb.ttf";
        NONCLIENTMETRICSA metrics{ sizeof(metrics) };
        if (!SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0)) return;
        const std::string face = metrics.lfMessageFont.lfFaceName;
        const std::string plain = FontFileOf(face + " (TrueType)");
        if (plain.empty()) return;
        regular = plain;
        std::string strong = FontFileOf(face + " Semibold (TrueType)");
        if (strong.empty()) strong = FontFileOf(face + " Bold (TrueType)");
        bold = strong.empty() ? plain : strong;
    }

    // миграции настроек вида — те же, что делал старый Theme.cpp (их нельзя потерять)
    void ReadOptions() {
        if (g_optionsRead) return;
        g_optionsRead = true;
        g_face = std::clamp(std::atoi(Config::Value("look", "font", "0").c_str()), 0, kFaceCount - 1);
        g_fontScale = std::clamp(std::atoi(Config::Value("look", "font_scale", "100").c_str()), 80, 120);
        g_mode = std::clamp(std::atoi(Config::Value("look", "mode", "0").c_str()), 0, 2);
        g_atmosphere = std::clamp(std::atoi(Config::Value("look", "atmosphere", "0").c_str()), 0, Theme::kAtmospheres - 1);
        if (Config::Value("look", "aurora_v1", "0") != "1") {
            Config::SetValue("look", "aurora_v1", "1");
            g_atmosphere = Theme::kAtmosphereAurora;
            Config::SetValue("look", "atmosphere", std::to_string(Theme::kAtmosphereAurora));
            Config::Update([](Settings& x) { x.backdrop = Backdrop::Atlas; });
        }
        if (Config::Value("look", "capsule_v1", "0") != "1") {
            Config::SetValue("look", "capsule_v1", "1");
            Config::SetValue("look", "backdrop_on", "1");
            Config::Update([](Settings& x) { x.backdrop = Backdrop::Glow; });
            Config::SetValue("look", "font", "0");
            g_face = 0;
        }
        if (Config::Value("look", "sakura_v1", "0") != "1") {
            Config::SetValue("look", "sakura_v1", "1");
            Config::SetValue("look", "backdrop_on", "1");
            Config::Update([](Settings& x) { x.backdrop = Backdrop::Atlas; });
        }
        if (Config::Value("look", "silk_v1", "0") != "1") { // 03.12: старые фоны «страшные» — у всех «тихий шёлк»
            Config::SetValue("look", "silk_v1", "1");
            Config::SetValue("look", "backdrop_on", "1");
            Config::Update([](Settings& x) { x.backdrop = Backdrop::Atlas; });
        }
        if (Config::Value("look", "doodles_v2", "0") != "1") { // 03.12: по умолчанию — градиент с «каракулями» (его снимок)
            Config::SetValue("look", "doodles_v2", "1");
            Config::SetValue("look", "backdrop_on", "1");
            Config::Update([](Settings& x) { x.backdrop = Backdrop::Doodles; });
        }
        if (Config::Value("look", "themes_v2", "0") != "1") {
            Config::SetValue("look", "themes_v2", "1");
            if (g_atmosphere != Theme::kAtmosphereCustom && g_atmosphere != Theme::kAtmosphereAurora) {
                g_atmosphere = Theme::kAtmosphereAurora;
                Config::SetValue("look", "atmosphere", std::to_string(Theme::kAtmosphereAurora));
            }
        }
        if (Config::Value("look", "themes_v3", "0") != "1") {
            Config::SetValue("look", "themes_v3", "1");
            g_atmosphere = 0;
            Config::SetValue("look", "atmosphere", "0");
        }
        g_cozyAccent = std::clamp(std::atoi(Config::Value("look", "cozy_accent", "0").c_str()), 0, 4);
    }

    bool WindowsLight() {
        DWORD value = 0, size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                            RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value != 0;
    }

    Color WindowsAccent() {
        static Color s_color = { 0, 120, 212 };
        static ULONGLONG s_checked = 0;
        const ULONGLONG now = GetTickCount64();
        if (s_checked == 0 || now - s_checked > 3000) {
            s_checked = now;
            DWORD value = 0, size = sizeof(value); // ABGR
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
                s_color = { static_cast<float>(value & 0xFF), static_cast<float>((value >> 8) & 0xFF), static_cast<float>((value >> 16) & 0xFF) };
        }
        return s_color;
    }

    bool LightNow() {
        if (g_override >= 0) return g_override == 1;
        if (g_mode != 2) return g_mode == 1;
        const ULONGLONG now = GetTickCount64();
        if (g_modeChecked == 0 || now - g_modeChecked > 3000) { g_modeChecked = now; g_light = WindowsLight(); }
        return g_light;
    }
}

Theme::U32 Theme::Color::WithAlpha(float a) const {
    auto ch = [](float v) { return static_cast<U32>(std::clamp(v, 0.0f, 255.0f)); };
    return ch(r) | (ch(g) << 8) | (ch(b) << 16) | (ch(a * 255.0f) << 24);
}

Theme::Color Theme::Color::Mix(const Color& to, float t) const {
    return { r + (to.r - r) * t, g + (to.g - g) * t, b + (to.b - b) * t };
}

Theme::Color Theme::FromRgb(int rgb) {
    return { static_cast<float>((rgb >> 16) & 0xFF), static_cast<float>((rgb >> 8) & 0xFF), static_cast<float>(rgb & 0xFF) };
}

int Theme::ToRgb(const Color& c) {
    auto ch = [](float v) { return std::clamp(static_cast<int>(v + 0.5f), 0, 255); };
    return (ch(c.r) << 16) | (ch(c.g) << 8) | ch(c.b);
}

Theme::LookColors Theme::LookPreset(int look, int customRgb) {
    switch (look) {
    case 1: return { { 26, 26, 31 }, { 12, 12, 15 }, { 36, 36, 43 } };
    case 2: return { { 14, 14, 14 }, { 4, 4, 4 }, { 26, 26, 26 } };
    case 3: return { { 10, 16, 38 }, { 3, 6, 16 }, { 18, 26, 54 } };
    case 4: {
        const Color base = FromRgb(customRgb);
        return { base, base.Mix({ 0, 0, 0 }, 0.6f), base.Mix({ 255, 255, 255 }, 0.08f) };
    }
    default: return { { 40, 9, 38 }, { 16, 3, 18 }, { 48, 15, 46 } };
    }
}

Theme::Atmo Theme::AtmospherePalette(int atmosphere, bool light) {
    switch (atmosphere) {
    case 0: {
        const Color win = WindowsAccent();
        if (light) return { { 243, 243, 243 }, { 235, 235, 235 }, { 251, 251, 251 }, win.Mix({ 0, 0, 0 }, 0.12f), { 26, 26, 26 }, { 0, 0, 0 } };
        return { { 32, 32, 32 }, { 26, 26, 26 }, { 44, 44, 44 }, win.Mix({ 255, 255, 255 }, 0.35f), { 255, 255, 255 }, { 0, 0, 0 } };
    }
    case 1:
        if (light) return { { 248, 246, 253 }, { 238, 234, 249 }, { 255, 255, 255 }, { 139, 108, 239 }, { 36, 30, 56 }, { 70, 50, 140 } };
        return { { 38, 34, 58 }, { 26, 23, 40 }, { 52, 47, 72 }, { 183, 160, 255 }, { 240, 236, 250 }, { 0, 0, 0 } };
    case 2: {
        static const Color kLight[5] = { { 158, 110, 80 }, { 176, 96, 112 }, { 104, 132, 96 }, { 128, 106, 170 }, { 84, 108, 152 } };
        static const Color kDark[5] = { { 212, 168, 126 }, { 226, 150, 162 }, { 160, 190, 146 }, { 186, 166, 226 }, { 150, 174, 222 } };
        const int k = std::clamp(g_cozyAccent, 0, 4);
        if (light) return { { 250, 246, 240 }, { 239, 230, 217 }, { 255, 251, 245 }, kLight[k], { 58, 44, 36 }, { 120, 84, 52 } };
        return { { 30, 25, 23 }, { 17, 14, 13 }, { 44, 38, 35 }, kDark[k], { 242, 234, 222 }, { 4, 2, 1 } };
    }
    case 5:
        if (light) return { { 242, 243, 245 }, { 236, 237, 240 }, { 253, 253, 254 }, { 88, 70, 216 }, { 30, 31, 36 }, { 16, 18, 28 } };
        return { { 27, 19, 36 }, { 15, 11, 21 }, { 34, 27, 44 }, { 164, 139, 255 }, { 239, 234, 246 }, { 0, 0, 0 } };
    case 3:
        if (light) return { { 240, 233, 243 }, { 230, 220, 236 }, { 252, 248, 253 }, { 120, 70, 150 }, { 40, 22, 48 }, { 60, 20, 70 } };
        return { { 34, 20, 40 }, { 16, 9, 22 }, { 48, 30, 54 }, { 190, 140, 240 }, { 244, 238, 250 }, { 0, 0, 0 } };
    default:
        return { { 40, 9, 38 }, { 16, 3, 18 }, { 48, 15, 46 }, { 180, 160, 250 }, { 244, 239, 250 }, { 0, 0, 0 } };
    }
}

const char* Theme::AtmosphereName(int atmosphere) {
    static const char* kNames[kAtmospheres] = { "Системная", "Airy", "Домашний уют", "Midnight", "Свои цвета", "Минимализм" };
    return kNames[std::clamp(atmosphere, 0, kAtmospheres - 1)];
}

Theme::Color Theme::AccentPreset(int index) {
    static const Color kAccents[kAccentPresets] = {
        { 180, 160, 250 }, { 125, 175, 245 }, { 110, 210, 180 }, { 250, 165, 125 }, { 245, 205, 95 }, { 192, 196, 206 } };
    return kAccents[std::clamp(index, 0, kAccentPresets - 1)];
}

void Theme::Apply(const Settings& s, float dt) {
    ReadOptions();
    dpi = g_systemDpi * SystemTextScale() * g_fontScale / 100.0f;
    Color accent = s.accent >= kAccentPresets ? FromRgb(s.accentColor) : AccentPreset(s.accent);
    LookColors look = LookPreset(static_cast<int>(s.look), s.lookColor);
    if (s.backgroundColor >= 0) {
        look.top = FromRgb(s.backgroundColor);
        look.bottom = look.top.Mix({ 0, 0, 0 }, 0.6f);
    }
    g_light = LightNow();
    g_paper = g_light;
    Color ink = { 244, 239, 250 };
    if (g_light) {
        look = { { 247, 245, 252 }, { 236, 231, 247 }, { 255, 255, 255 } };
        accent = accent.Mix({ 30, 10, 60 }, 0.3f);
        ink = { 28, 20, 44 };
    }
    if (g_atmosphere != kAtmosphereCustom) {
        const Atmo p = AtmospherePalette(g_atmosphere, g_light);
        look = { p.top, p.bottom, p.surface };
        accent = p.accent;
        ink = p.ink;
    }
    static bool s_first = true;
    if (s_first) { s_first = false; g_look = look; g_accent = accent; g_ink = ink; }
    const float k = 1.0f - std::exp(-std::fmin(dt, 1.0f / 15.0f) * 9.0f);
    g_look = { g_look.top.Mix(look.top, k), g_look.bottom.Mix(look.bottom, k), g_look.surface.Mix(look.surface, k) };
    g_accent = g_accent.Mix(accent, k);
    g_ink = g_ink.Mix(ink, k);
    kInk = g_ink.WithAlpha(1.0f);
    kInkSoft = g_ink.WithAlpha(g_light ? 0.74f : 0.62f);
    kInkMuted = g_ink.WithAlpha(g_light ? 0.54f : 0.38f);
}

Theme::Color Theme::Accent() { return g_accent; }
Theme::Color Theme::Tone(ToneId tone) {
    static constexpr Color kDark[6] = { { 164, 139, 255 }, { 127, 168, 255 }, { 111, 211, 192 }, { 255, 174, 138 }, { 240, 143, 192 }, { 242, 196, 109 } };
    static constexpr Color kLight[6] = { { 91, 69, 214 }, { 47, 111, 224 }, { 21, 154, 134 }, { 217, 100, 58 }, { 196, 64, 127 }, { 183, 134, 15 } };
    const int i = std::clamp(static_cast<int>(tone), 0, 5);
    return g_light ? kLight[i] : kDark[i];
}
Theme::Color Theme::Background(int index) { return index == 0 ? g_look.top : g_look.bottom; }
Theme::Color Theme::Surface() { return g_look.surface; }
Theme::Color Theme::Ink() { return g_ink; }
bool Theme::Light() { return g_light; }
bool Theme::Paper() { return g_paper; }
bool Theme::Aurora() { return true; }
int Theme::Mode() { ReadOptions(); return g_mode; }
void Theme::SetMode(int mode) {
    ReadOptions();
    g_mode = std::clamp(mode, 0, 2);
    g_modeChecked = 0;
    Config::SetValue("look", "mode", std::to_string(g_mode));
}
int Theme::Atmosphere() { ReadOptions(); return g_atmosphere; }
void Theme::SetAtmosphere(int atmosphere) {
    ReadOptions();
    g_atmosphere = std::clamp(atmosphere, 0, kAtmospheres - 1);
    Config::SetValue("look", "atmosphere", std::to_string(g_atmosphere));
}
void Theme::SetModeOverride(int mode) { g_override = mode; }
void Theme::ReloadOptions() { g_optionsRead = false; ReadOptions(); }
int Theme::FontIndex() { ReadOptions(); return g_face; }
int Theme::FontScale() { ReadOptions(); return g_fontScale; }
void Theme::SetSystemDpi(float scale) { g_systemDpi = scale; }

float Theme::SystemTextScale() {
    DWORD value = 100, size = sizeof(value);
    RegGetValueA(HKEY_CURRENT_USER, "Software\\Microsoft\\Accessibility", "TextScaleFactor", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return std::clamp(value / 100.0f, 1.0f, 1.6f);
}

void Theme::FontFiles(std::string& regular, std::string& bold) {
    ReadOptions();
    const FontFace& chosen = kFaces[g_face];
    regular = chosen.regular, bold = chosen.bold;
    if (g_face == 0) SystemFont(regular, bold);
    const auto full = [](std::string& f) {
        if (f.empty()) return;
        f = f[0] == '@' ? Text::ToUtf8(Text::RuntimeDirectory()) + "\\fonts\\" + f.substr(1)
          : (f.find('\\') == std::string::npos && f.find(':') == std::string::npos ? std::string("C:\\Windows\\Fonts\\") + f : f);
    };
    full(regular);
    full(bold);
}
