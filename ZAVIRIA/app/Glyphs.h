#pragma once
// Свои значки интерфейса (вместо эмодзи): сетка 24×24, заливка в два тона — один слой цветом значка на 100 %,
// другой на 42 %. Хранятся как маленькие фрагменты SVG (rect, circle, path, polyline) — их же можно отдать в HTML.
// Рисуются векторно в ImDrawList (невыпуклые — AddConcavePolyFilled), без шрифтов и без Direct2D.

#include "ThemeCore.h"

#include <string>
#include <vector>

namespace Glyphs {
    enum class Id {
        Voice, Ai, Look, Widgets, Island, Pie, Translate, Phone, Shield, Gear, Info, Bell, Keys, Music, Globe, Theme,
        Power, Download, Folder, User, Timer, Weather, Eye, Scenario, Sound, Font, Heart, Chip, Wallpaper, Chat, Telegram, Trash,
        Overlay, Layers, Pin, Ruler, Compass, Lyrics, Target, Battery, Clock, Wave, Search, Rocket, Moon, Cap, Tag, Lock,
        Screen, Sun, Camera, Game, Check, Close, Star, Cloud, Link, Key, Refresh, Doc, Sliders, Mute, Plus, Headphones, Speaker,
        kCount
    };
    using Tone = Theme::ToneId;

    // значок и оттенок для настройки по её русскому названию (нет в списке — по словам, иначе «шестерёнка»)
    Id ForTitle(const char* title, Tone* tone);

    // для отрисовки вне ImGui (островок на GDI+): многоугольники слоя в координатах 0…24
    struct Shape { std::vector<std::vector<float>> polys; std::vector<std::vector<float>> strokes; std::vector<float> widths; bool cutout = false; };
    const Shape& Layer(Id id, int layer, float* alpha); // layer 0 — рисуется первым
    // для HTML-страниц (пульт в браузере телефона): <svg> с цветом currentColor
    std::string Svg(Id id);
}
