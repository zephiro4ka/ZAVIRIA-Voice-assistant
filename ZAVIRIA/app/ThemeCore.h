#pragma once
// Цвета темы без интерфейса: атмосферы, светлая/тёмная, любимый цвет, шрифт.
// Источник правды для QML-синглтона Theme (через AppBridge) и для окон без Qt (островок, перевод, поиск).

#include <cstdint>
#include <string>

struct Settings;

namespace Theme {
    using U32 = uint32_t; // упакованный цвет ABGR (как IM_COL32): r — младший байт

    struct Color {
        float r, g, b;
        U32 WithAlpha(float a) const;
        Color Mix(const Color& to, float t) const;
    };

    extern float dpi;                     // 1.0 = 96 DPI
    extern U32 kInk, kInkSoft, kInkMuted; // цвет текста

    constexpr int kAtmospheres = 6, kAtmosphereCustom = 4, kAtmosphereAurora = 5;
    constexpr int kAccentPresets = 6;
    enum class ToneId { Vio, Blu, Tea, Pea, Ros, Amb };
    struct LookColors { Color top, bottom, surface; };
    struct Atmo { Color top, bottom, surface, accent, ink, shadow; };

    void Apply(const Settings& s, float dt); // пересчитать цвета (плавный переход за ~0,4 с)
    Color Accent();
    Color Tone(ToneId tone);
    Color Background(int index);          // 0 — верх фона, 1 — низ
    Color Surface();
    Color Ink();
    bool Light();
    bool Paper();
    bool Aurora();
    int Mode();                           // 0 тёмная, 1 светлая, 2 как в Windows
    void SetMode(int mode);
    void SetModeOverride(int mode);       // не сохраняется: -1 — как в настройках (для снимков проверки)
    int Atmosphere();
    void SetAtmosphere(int atmosphere);
    const char* AtmosphereName(int atmosphere);
    Atmo AtmospherePalette(int atmosphere, bool light);
    LookColors LookPreset(int look, int customRgb);
    Color AccentPreset(int index);
    Color FromRgb(int rgb);
    int ToRgb(const Color& color);
    void ReloadOptions();
    void FontFiles(std::string& regular, std::string& bold);
    int FontIndex();
    int FontScale();
    float SystemTextScale();
    void SetSystemDpi(float scale);
}
