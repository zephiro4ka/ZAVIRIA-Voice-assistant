#include "HomeWidgets.h"

#include "AudioBands.h"
#include "Platform.h"

#include "Lang.h"
#include "MediaNow.h"
#include "TrackWave.h"
#include "ProcessMonitor.h"
#include "Settings.h"
#include "Rates.h"
#include "SystemMonitor.h"
#include "TextUtils.h"
#include "Theme.h"
#include "Widgets.h"

#include "HomeLayout.h"
#include "Glyphs.h"
#include "Graphics.h"
#include "Notifications.h"
#include "Weather.h"
#include "WeatherWidget.h"
#include <map>
#include <vector>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <cstdio>
#include <atomic>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

using Theme::Px;
using Widgets::Icon;

namespace {
    float g_dockTop = 0; // верх поля ввода (ставит Ui)
    constexpr float kWidth = 270, kPad = 16, kRadius = 20;

    float Approach(float& value, float target, float dt, float speed = 6.0f) {
        value += (target - value) * std::min(1.0f, dt * speed);
        return value;
    }

    ImU32 Fade(ImU32 color, float alpha) {
        const float a = static_cast<float>((color >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(alpha, 0.0f, 1.0f);
        return (color & ~IM_COL32_A_MASK) | (static_cast<ImU32>(a) << IM_COL32_A_SHIFT);
    }

    // Строка, обрезанная по ширине с «…»
    std::string Fit(ImFont* font, const std::string& text, float width) {
        if (Widgets::TextSize(font, text.c_str()).x <= width) return text;
        std::wstring w = Text::ToWide(text);
        while (!w.empty() && Widgets::TextSize(font, (Text::ToUtf8(w) + "…").c_str()).x > width) w.pop_back();
        return Text::ToUtf8(w) + "…";
    }

    ImU32 TempColor(float t) {
        if (t < 60) return IM_COL32(110, 231, 183, 255);
        if (t < 80) return IM_COL32(250, 204, 21, 255);
        return IM_COL32(251, 113, 133, 255);
    }

    // Карточка: фон, рамка, при наведении — чуть приподнимается и светлеет. Возвращает сдвиг (подъём)
    float Card(ImDrawList* dl, ImVec2 min, ImVec2 max, float alpha, float& hover) {
        Approach(hover, ImGui::IsMouseHoveringRect(min, max, false) ? 1.0f : 0.0f, ImGui::GetIO().DeltaTime, 12.0f);
        const float lift = Px(2) * hover;
        min.y -= lift, max.y -= lift;
        Theme::Plate(dl, min, max, Fade(Theme::Surface(0.80f + 0.10f * hover), alpha), Px(kRadius), hover); // карточка всегда на подложке (его пример — колонки карточек)
        return lift;
    }

    // ------------------------------------------------------------ «Система»
    struct Meter { float value = 0, temp = 0; };
    Meter g_cpu, g_gpu, g_ram, g_vram, g_disk;
    float g_sysHover = 0, g_mediaHover = 0;

    void MeterRow(ImDrawList* dl, ImVec2 pos, float width, const char* label, const std::string& value, float fraction, float temp, float alpha) {
        Widgets::Text(dl, Theme::semibold, pos, Fade(Theme::kInkSoft, alpha), label);
        float right = pos.x + width;
        if (temp > 0) { // температура — цветной «бейдж» справа
            char t[16];
            snprintf(t, sizeof(t), "%d°", static_cast<int>(std::lround(temp)));
            const float tw = Widgets::TextSize(Theme::semibold, t).x;
            Widgets::Text(dl, Theme::semibold, ImVec2(right - tw, pos.y), Fade(TempColor(temp), alpha), t);
            right -= tw + Px(10);
        }
        const float vw = Widgets::TextSize(Theme::semibold, value.c_str()).x;
        Widgets::Text(dl, Theme::semibold, ImVec2(right - vw, pos.y), Fade(Theme::kInk, alpha), value.c_str());

        const float barY = pos.y + Theme::semibold->LegacySize + Px(6), barH = Px(5);
        dl->AddRectFilled(ImVec2(pos.x, barY), ImVec2(pos.x + width, barY + barH), Theme::Overlay(static_cast<int>(16 * alpha)), barH);
        const float fill = std::clamp(fraction, 0.0f, 1.0f) * width;
        if (fill > 1) {
            const Theme::Color a = Theme::Accent(), b = Theme::Accent().Mix({ 244, 114, 182 }, 0.6f);
            dl->AddRectFilledMultiColor(ImVec2(pos.x, barY), ImVec2(pos.x + fill, barY + barH), a.WithAlpha(alpha), b.WithAlpha(alpha), b.WithAlpha(alpha), a.WithAlpha(alpha));
        }
    }

    void Sparkline(ImDrawList* dl, ImVec2 min, ImVec2 max, const std::array<float, SystemMonitor::kHistory>& data, ImU32 color, float alpha) {
        ImVec2 points[SystemMonitor::kHistory];
        for (int i = 0; i < SystemMonitor::kHistory; ++i) {
            const float x = min.x + (max.x - min.x) * i / (SystemMonitor::kHistory - 1);
            points[i] = ImVec2(x, max.y - (max.y - min.y) * std::clamp(data[i] / 100.0f, 0.0f, 1.0f));
        }
        // заливка под линией: столбики сверху вниз — прозрачнее
        for (int i = 0; i + 1 < SystemMonitor::kHistory; ++i)
            dl->AddQuadFilled(points[i], points[i + 1], ImVec2(points[i + 1].x, max.y), ImVec2(points[i].x, max.y), Fade(color, 0.12f * alpha));
        dl->AddPolyline(points, SystemMonitor::kHistory, Fade(color, alpha), 0, Px(1.5f));
    }

    constexpr float kPi = 3.14159265f;
    // Мелкая подпись (10 px) — под кольцами три колонки по ~75 px, обычный шрифт туда не влезает
    float SmallSize() { return Px(10.5f); }
    ImVec2 SmallTextSize(const char* text) { return Theme::mono->CalcTextSizeA(SmallSize(), FLT_MAX, 0.0f, text); }
    void SmallText(ImDrawList* dl, ImVec2 pos, ImU32 color, const char* text) { dl->AddText(Theme::mono, SmallSize(), pos, color, text); }
    // Кольцо загрузки: дорожка, дуга в цветах логотипа (от акцента к розовому), число в центре, подпись снизу
    void Ring(ImDrawList* dl, ImVec2 c, float r, float fraction, const char* value, const char* label, const char* sub, ImU32 subColor, float alpha) {
        const float thick = Px(6);
        dl->PathArcTo(c, r, 0, kPi * 2, 48);
        dl->PathStroke(Theme::Overlay(static_cast<int>(18 * alpha)), ImDrawFlags_Closed, thick);
        const float f = std::clamp(fraction, 0.0f, 1.0f);
        if (f > 0.005f) {
            const Theme::Color a = Theme::Accent(), b = Theme::Accent().Mix({ 244, 114, 182 }, 0.6f);
            const int segments = std::max(2, static_cast<int>(48 * f));
            const float start = -kPi * 0.5f, sweep = kPi * 2 * f;
            for (int i = 0; i < segments; ++i) { // по кусочку — цвет плавно переходит вдоль дуги
                const float t0 = static_cast<float>(i) / segments, t1 = static_cast<float>(i + 1) / segments;
                dl->PathArcTo(c, r, start + sweep * t0, start + sweep * t1 + 0.01f, 3);
                dl->PathStroke(a.Mix(b, (t0 + t1) * 0.5f).WithAlpha(alpha), 0, thick);
            }
            const ImVec2 cap0(c.x, c.y - r), cap1(c.x + std::cos(start + sweep) * r, c.y + std::sin(start + sweep) * r);
            dl->AddCircleFilled(cap0, thick * 0.5f, a.WithAlpha(alpha), 12); // скруглённые концы
            dl->AddCircleFilled(cap1, thick * 0.5f, b.Mix(a, 1.0f - f).WithAlpha(alpha), 12);
        }
        const ImVec2 vs = Widgets::TextSize(Theme::semibold, value);
        Widgets::Text(dl, Theme::semibold, ImVec2(c.x - vs.x * 0.5f, c.y - vs.y * 0.5f), Fade(Theme::kInk, alpha), value);
        const ImVec2 ls = Widgets::TextSize(Theme::semibold, label);
        Widgets::Text(dl, Theme::semibold, ImVec2(c.x - ls.x * 0.5f, c.y + r + Px(8)), Fade(Theme::kInkSoft, alpha), label);
        if (sub && *sub) {
            const ImVec2 ss = SmallTextSize(sub);
            SmallText(dl, ImVec2(c.x - ss.x * 0.5f, c.y + r + Px(8) + ls.y + Px(2)), Fade(subColor, alpha), sub);
        }
    }

    // «Система» (вариант «кольца»): процессор, память и видеокарта (или диск) кольцами, внизу — сеть и диск одной строкой
    float DrawSystem(ImDrawList* dl, ImVec2 pos, float dt, float alpha) {
        const auto s = SystemMonitor::Snapshot();
        const float width = Px(kWidth), inner = width - Px(kPad) * 2;
        const float ringR = std::min(Px(30), (inner / 3 - Px(10)) * 0.5f);
        const float graphH = Px(42); // под кольцами — график процессора и видеокарты за минуту
        const float height = Px(kPad) * 2 + Px(26) + ringR * 2 + Px(48) + Px(14) + graphH + Px(8);
        const float lift = Card(dl, pos, ImVec2(pos.x + width, pos.y + height), alpha, g_sysHover);
        ImVec2 p(pos.x + Px(kPad), pos.y + Px(kPad) - lift);

        // заголовок с «живым» огоньком
        Widgets::DrawIcon(dl, Icon::Grid, ImVec2(p.x + Px(7), p.y + Px(8)), Px(14), Fade(Theme::kInkSoft, alpha));
        Widgets::Text(dl, Theme::semibold, ImVec2(p.x + Px(22), p.y), Fade(Theme::kInk, alpha), "Система");
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 3.0f);
        dl->AddCircleFilled(ImVec2(p.x + inner - Px(4), p.y + Px(8)), Px(3.5f), Fade(IM_COL32(110, 231, 183, 255), alpha * (0.5f + 0.5f * pulse)), 12);
        p.y += Px(26);

        if (!s.ready) {
            Widgets::Text(dl, Theme::semibold, p, Fade(Theme::kInkMuted, alpha), "собираю данные…");
            return height;
        }
        char value[24], sub[32];
        const float cy = p.y + ringR + Px(4);
        const float step = inner / 3;
        auto tempColor = [](float t) { return t > 0 ? TempColor(t) : Theme::kInkMuted; };

        const float cpu = Approach(g_cpu.value, s.cpu, dt);
        snprintf(value, sizeof(value), "%d%%", static_cast<int>(std::lround(cpu)));
        if (s.cpuTemp > 0) snprintf(sub, sizeof(sub), "%d°", static_cast<int>(std::lround(s.cpuTemp)));
        else snprintf(sub, sizeof(sub), "%.1f ГГц", s.cpuFreqGhz);
        Ring(dl, ImVec2(p.x + step * 0.5f, cy), ringR, cpu / 100.0f, value, "Процессор", sub, tempColor(s.cpuTemp), alpha);

        const float ram = Approach(g_ram.value, s.ram / 100.0f, dt);
        snprintf(value, sizeof(value), "%d%%", static_cast<int>(std::lround(ram * 100)));
        snprintf(sub, sizeof(sub), "%.0f/%.0f ГБ", s.ramUsedGb, s.ramTotalGb);
        Ring(dl, ImVec2(p.x + step * 1.5f, cy), ringR, ram, value, "Память", sub, Theme::kInkMuted, alpha);

        if (s.hasGpu) {
            const float gpu = Approach(g_gpu.value, s.gpu, dt);
            snprintf(value, sizeof(value), "%d%%", static_cast<int>(std::lround(gpu)));
            if (s.gpuTemp > 0) snprintf(sub, sizeof(sub), "%d°", static_cast<int>(std::lround(s.gpuTemp)));
            else snprintf(sub, sizeof(sub), "%.0f/%.0f ГБ", s.vramUsedGb, s.vramTotalGb);
            Ring(dl, ImVec2(p.x + step * 2.5f, cy), ringR, gpu / 100.0f, value, "Видеокарта", sub, tempColor(s.gpuTemp), alpha);
        } else {
            const float disk = Approach(g_disk.value, s.diskTotalGb > 0 ? 1.0f - s.diskFreeGb / s.diskTotalGb : 0, dt);
            snprintf(value, sizeof(value), "%d%%", static_cast<int>(std::lround(disk * 100)));
            snprintf(sub, sizeof(sub), "%.0f ГБ своб.", s.diskFreeGb);
            Ring(dl, ImVec2(p.x + step * 2.5f, cy), ringR, disk, value, "Диск C", sub, Theme::kInkMuted, alpha);
        }
        p.y = cy + ringR + Px(48);

        { // график за минуту: процессор — цвет темы, видеокарта — розовее
            const ImVec2 gMin(p.x, p.y), gMax(p.x + inner, p.y + graphH);
            dl->AddRectFilled(gMin, gMax, Theme::Overlay(static_cast<int>(8 * alpha)), Px(8));
            if (s.hasGpu) Sparkline(dl, gMin, gMax, s.gpuHistory, Theme::Accent().Mix({ 244, 114, 182 }, 0.6f).WithAlpha(0.9f), alpha);
            Sparkline(dl, gMin, gMax, s.cpuHistory, Theme::Accent().WithAlpha(1.0f), alpha);
            p.y += graphH + Px(8);
        }
        auto speed = [](float kbps, char* out, size_t size) {
            if (kbps >= 1024) snprintf(out, size, "%.1f МБ/с", kbps / 1024);
            else snprintf(out, size, "%.0f КБ/с", kbps);
        };
        char down[24], up[24], text[96];
        speed(s.netDownKbps, down, sizeof(down));
        speed(s.netUpKbps, up, sizeof(up));
        snprintf(text, sizeof(text), "сеть ↓ %s ↑ %s", down, up);
        SmallText(dl, p, Fade(Theme::kInkMuted, alpha), text);
        if (s.hasGpu) snprintf(text, sizeof(text), "C: %.0f ГБ", s.diskFreeGb);
        else snprintf(text, sizeof(text), "диск %d%%", static_cast<int>(s.diskActive));
        const ImVec2 ts = SmallTextSize(text);
        SmallText(dl, ImVec2(p.x + inner - ts.x, p.y), Fade(Theme::kInkMuted, alpha), text);
        return height;
    }

    // ------------------------------------------------------------ «Сейчас играет»
    float g_progress = 0, g_bars[4] = {}, g_mediaShow = 0;

    float DrawMedia(ImDrawList* dl, ImVec2 pos, float dt, float alpha) {
        const auto t = MediaNow::Snapshot();
        Approach(g_mediaShow, t.present ? 1.0f : 0.0f, dt, 8.0f);
        if (g_mediaShow < 0.02f) return 0;
        alpha *= g_mediaShow;
        const float width = Px(kWidth), inner = width - Px(kPad) * 2, height = Px(126);
        const float lift = Card(dl, pos, ImVec2(pos.x + width, pos.y + height), alpha, g_mediaHover);
        ImVec2 p(pos.x + Px(kPad), pos.y + Px(kPad) - lift);

        // эквалайзер: прыгает, когда играет
        const float time = static_cast<float>(ImGui::GetTime());
        for (int i = 0; i < 4; ++i) {
            const float target = t.playing ? 0.35f + 0.65f * std::fabs(std::sin(time * (3.1f + i * 1.3f) + i)) : 0.2f;
            Approach(g_bars[i], target, dt, 10.0f);
            const float h = Px(12) * g_bars[i];
            dl->AddRectFilled(ImVec2(p.x + i * Px(4), p.y + Px(13) - h), ImVec2(p.x + i * Px(4) + Px(2.5f), p.y + Px(13)), Fade(Theme::Accent().WithAlpha(1.0f), alpha), Px(1));
        }
        const std::string source = t.app + (t.playing ? " · играет" : " · пауза");
        Widgets::Text(dl, Theme::semibold, ImVec2(p.x + Px(22), p.y), Fade(Theme::kInkMuted, alpha), Fit(Theme::semibold, source, inner - Px(22)).c_str());
        p.y += Px(22);
        Widgets::Text(dl, Theme::body, p, Fade(Theme::kInk, alpha), Fit(Theme::body, t.title.empty() ? "без названия" : t.title, inner).c_str());
        p.y += Theme::body->LegacySize + Px(2);
        if (!t.artist.empty()) Widgets::Text(dl, Theme::semibold, p, Fade(Theme::kInkSoft, alpha), Fit(Theme::semibold, t.artist, inner).c_str());
        p.y += Theme::semibold->LegacySize + Px(10);

        // полоска прогресса и кнопки
        const float barY = pos.y + height - Px(kPad) - Px(30) - lift;
        if (t.duration > 0) {
            Approach(g_progress, static_cast<float>(t.position / t.duration), dt, 4.0f);
            // волна трека, как в островке: закрашено — сколько прошло, высота — громкость этого места (если оно уже звучало)
            const float w = inner - Px(110), cy = barY + Px(15);
            float lv[TrackWave::kSlots];
            TrackWave::Levels(t, lv);
            const float bw = Px(2.4f), step = Px(4.2f);
            const int n = std::max(8, static_cast<int>(w / step));
            const float gap = (w - n * bw) / std::max(1, n - 1);
            for (int i = 0; i < n; ++i) {
                const float u = (i + 0.5f) / n;
                const float l = lv[std::min(TrackWave::kSlots - 1, static_cast<int>(u * TrackWave::kSlots))];
                const float h = Px(3) + (l >= 0 ? Px(12) * std::clamp(l, 0.0f, 1.0f) : 0.0f);
                const float x0 = p.x + i * (bw + gap);
                dl->AddRectFilled(ImVec2(x0, cy - h * 0.5f), ImVec2(x0 + bw, cy + h * 0.5f),
                                  u <= g_progress ? Fade(Theme::Accent().WithAlpha(1.0f), alpha) : Theme::Overlay(static_cast<int>(40 * alpha)), bw * 0.5f);
            }
            // перематывать — щелчком по волне
            ImGui::SetCursorScreenPos(ImVec2(p.x, cy - Px(10)));
            if (ImGui::InvisibleButton("##mediaSeek", ImVec2(w, Px(20))))
                MediaNow::SeekTo(t.duration * std::clamp((ImGui::GetIO().MousePos.x - p.x) / w, 0.0f, 1.0f));
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        const float size = Px(30);
        float x = pos.x + width - Px(kPad) - size;
        if (Widgets::IconButton("##mediaNext", ImVec2(x, barY), size, Icon::Next)) MediaNow::Control(MediaNow::Action::Next);
        x -= size + Px(6);
        if (Widgets::IconButton("##mediaPlay", ImVec2(x, barY), size, t.playing ? Icon::Pause : Icon::Play)) MediaNow::Control(MediaNow::Action::PlayPause);
        x -= size + Px(6);
        if (Widgets::IconButton("##mediaPrev", ImVec2(x, barY), size, Icon::Previous)) MediaNow::Control(MediaNow::Action::Previous);
        return height;
    }
}

namespace {
    // ------------------------------------------------------------ «Курсы валют»
    float g_ratesHover = 0;

    std::string Money(double value) {
        char text[32];
        if (value < 100) { snprintf(text, sizeof(text), "%.2f", value); return text; }
        snprintf(text, sizeof(text), "%.0f", value);
        std::string out = text;
        for (int at = static_cast<int>(out.size()) - 3; at > 0; at -= 3) out.insert(at, " ");
        return out;
    }

    const char* UnitName(const std::string& base) { return base == "UZS" ? " сум" : base == "RUB" ? " руб" : base == "KZT" ? " тг" : ""; }

    float RatesHeight() { return Px(kPad) * 2 + Px(26) + Px(27) * 3; }

    float DrawRates(ImDrawList* dl, ImVec2 pos, float alpha) {
        const auto data = Rates::Snapshot();
        const float width = Px(kWidth), inner = width - Px(kPad) * 2, height = RatesHeight();
        const float lift = Card(dl, pos, ImVec2(pos.x + width, pos.y + height), alpha, g_ratesHover);
        ImVec2 p(pos.x + Px(kPad), pos.y + Px(kPad) - lift);
        Widgets::Text(dl, Theme::semibold, p, Fade(Theme::kInk, alpha), "Курсы валют");
        if (!data.base.empty()) {
            const float w = Widgets::TextSize(Theme::semibold, data.base.c_str()).x;
            Widgets::Text(dl, Theme::semibold, ImVec2(p.x + inner - w, p.y), Fade(Theme::kInkMuted, alpha), data.base.c_str());
        }
        p.y += Px(26);
        if (!data.ready) {
            Widgets::Text(dl, Theme::semibold, p, Fade(Theme::kInkMuted, alpha), "загружаю…");
            return height;
        }
        for (const auto& item : data.items) {
            Widgets::Text(dl, Theme::semibold, p, Fade(Theme::kInkSoft, alpha), item.code.c_str());
            const std::string value = Money(item.value) + UnitName(data.base);
            const float vw = Widgets::TextSize(Theme::semibold, value.c_str()).x;
            Widgets::Text(dl, Theme::semibold, ImVec2(p.x + inner - vw, p.y), Fade(Theme::kInk, alpha), value.c_str());
            if (item.change != 0) {
                char change[32];
                snprintf(change, sizeof(change), "%+.2f", item.change);
                Widgets::Text(dl, Theme::semibold, ImVec2(p.x + Px(48), p.y), Fade(item.change > 0 ? IM_COL32(110, 231, 183, 255) : IM_COL32(251, 113, 133, 255), alpha), change);
            }
            p.y += Px(27);
        }
        return height;
    }
}

float HomeWidgets::Width() { return Px(kWidth); }

namespace { ImVec2 g_boundsMin, g_boundsMax; }
void HomeWidgets::Bounds(ImVec2& min, ImVec2& max) { min = g_boundsMin, max = g_boundsMax; }

namespace {
    bool On(const char* key, const char* fallback) { return Config::Value("widgets", key, fallback) == "1"; }

    float g_clockHover = 0, g_calendarHover = 0, g_notesHover = 0;
    constexpr float kClockH = 92, kCalendarH = 258, kNotesH = 168;

    std::tm Now() {
        const std::time_t t = std::time(nullptr);
        std::tm out{};
        localtime_s(&out, &t);
        return out;
    }

    void DrawClock(ImDrawList* dl, ImVec2 pos, float alpha) {
        static const char* kDays[] = { "воскресенье", "понедельник", "вторник", "среда", "четверг", "пятница", "суббота" };
        static const char* kMonths[] = { "января", "февраля", "марта", "апреля", "мая", "июня", "июля", "августа", "сентября", "октября", "ноября", "декабря" };
        const std::tm now = Now();
        const float lift = Card(dl, pos, ImVec2(pos.x + Px(kWidth), pos.y + Px(kClockH)), alpha, g_clockHover);
        char time[8];
        snprintf(time, sizeof(time), "%02d:%02d", now.tm_hour, now.tm_min);
        Widgets::Text(dl, Theme::hero, ImVec2(pos.x + Px(kPad), pos.y + Px(10) - lift), Fade(Theme::kInk, alpha), time);
        const std::string date = Lang::IsEnglish() ? std::string(Lang::Tr(kMonths[now.tm_mon])) + " " + std::to_string(now.tm_mday) + ", " + Lang::Tr(kDays[now.tm_wday])
                                                   : std::to_string(now.tm_mday) + " " + kMonths[now.tm_mon] + ", " + kDays[now.tm_wday];
        Widgets::Text(dl, Theme::semibold, ImVec2(pos.x + Px(kPad), pos.y + Px(kClockH) - Px(30) - lift), Fade(Theme::kInkMuted, alpha), date.c_str());
    }

    void DrawCalendar(ImDrawList* dl, ImVec2 pos, float alpha) {
        static const char* kNames[] = { "Январь", "Февраль", "Март", "Апрель", "Май", "Июнь", "Июль", "Август", "Сентябрь", "Октябрь", "Ноябрь", "Декабрь" };
        static const char* kHead[] = { "Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс" };
        const std::tm now = Now();
        const float lift = Card(dl, pos, ImVec2(pos.x + Px(kWidth), pos.y + Px(kCalendarH)), alpha, g_calendarHover);
        const float inner = Px(kWidth) - Px(kPad) * 2, cell = inner / 7.0f;
        ImVec2 p(pos.x + Px(kPad), pos.y + Px(kPad) - lift);
        Widgets::Text(dl, Theme::semibold, p, Fade(Theme::kInk, alpha), kNames[now.tm_mon]);
        p.y += Px(28);
        const auto centered = [&](const char* text, float column, float y, ImU32 color) {
            Widgets::Text(dl, Theme::semibold, ImVec2(p.x + cell * column + (cell - Widgets::TextSize(Theme::semibold, text).x) * 0.5f, y), color, text);
        };
        for (int i = 0; i < 7; ++i) centered(kHead[i], static_cast<float>(i), p.y, Fade(Theme::kInkMuted, alpha));
        p.y += Px(27);
        std::tm first = now;
        first.tm_mday = 1;
        std::mktime(&first);
        std::tm last = now;
        last.tm_mon += 1;
        last.tm_mday = 0;
        std::mktime(&last);
        int column = (first.tm_wday + 6) % 7;
        float y = p.y;
        for (int day = 1; day <= last.tm_mday; ++day) {
            const bool today = day == now.tm_mday;
            if (today) {
                const ImVec2 c(p.x + cell * column + cell * 0.5f, y + Theme::semibold->LegacySize * 0.55f);
                dl->AddCircleFilled(c, Px(13), Fade(Theme::Accent().WithAlpha(1.0f), alpha), 28);
            }
            centered(std::to_string(day).c_str(), static_cast<float>(column), y, Fade(today ? IM_COL32(255, 255, 255, 255) : Theme::kInkSoft, alpha));
            if (++column == 7) { column = 0; y += Px(27); }
        }
    }

    // Заметки лежат в notes.txt рядом с программой и попадают в резервную копию настроек
    std::wstring NotesPath() { return Text::ExecutableDirectory() + L"\\notes.txt"; }
    char g_notes[4096] = "";
    bool g_notesLoaded = false;

    void LoadNotes() {
        if (g_notesLoaded) return;
        g_notesLoaded = true;
        std::ifstream in(NotesPath(), std::ios::binary);
        in.read(g_notes, sizeof(g_notes) - 1);
        g_notes[in.gcount()] = 0;
    }

    void SaveNotes() {
        std::ofstream(NotesPath(), std::ios::binary | std::ios::trunc) << g_notes;
    }

    void DrawNotes(ImDrawList* dl, ImVec2 pos, float alpha) {
        LoadNotes();
        const float inner = Px(kWidth) - Px(kPad) * 2;
        const float lift = Card(dl, pos, ImVec2(pos.x + Px(kWidth), pos.y + Px(kNotesH)), alpha, g_notesHover);
        ImVec2 p(pos.x + Px(kPad), pos.y + Px(kPad) - lift);
        Widgets::Text(dl, Theme::semibold, p, Fade(Theme::kInk, alpha), "Заметки");
        ImGui::SetCursorScreenPos(ImVec2(p.x + inner - ImGui::CalcTextSize("изменить").x - Px(12), p.y - Px(2)));
        if (ImGui::SmallButton("изменить##notes")) ImGui::OpenPopup("##notesEdit");
        ImGui::SetNextWindowSize(ImVec2(Px(380), 0));
        if (Widgets::BeginPopupAnimated("##notesEdit")) {
            ImGui::InputTextMultiline("##notesText", g_notes, sizeof(g_notes), ImVec2(-1, Px(200)));
            if (ImGui::IsItemDeactivatedAfterEdit()) SaveNotes();
            if (ImGui::Button("сохранить")) { SaveNotes(); ImGui::CloseCurrentPopup(); }
            Widgets::EndPopupAnimated();
        }
        p.y += Px(28);
        std::istringstream lines(g_notes);
        std::string line;
        int shown = 0;
        while (shown < 4 && std::getline(lines, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (Text::Trim(line).empty()) continue;
            Widgets::Text(dl, Theme::semibold, p, Fade(Theme::kInkSoft, alpha), Fit(Theme::semibold, line, inner).c_str());
            p.y += Px(26);
            ++shown;
        }
        if (shown == 0) Widgets::Text(dl, Theme::semibold, p, Fade(Theme::kInkMuted, alpha), "пока пусто");
    }

    // Оптимизация памяти
    std::atomic<bool> g_cleaning{ false };
    std::mutex g_cleanMutex;
    std::string g_cleanText;

    float DrawOptimize(ImVec2 pos) {
        const float width = Px(kWidth), height = Px(34);
        std::string label;
        { std::lock_guard lock(g_cleanMutex); label = g_cleaning ? "оптимизирую…" : g_cleanText.empty() ? "оптимизировать память" : g_cleanText; }
        ImGui::SetCursorScreenPos(pos);
        // «минимализм»: не кнопка-плашка, а тихая надпись; подложка — только под мышкой
        const bool pressed = ImGui::InvisibleButton("##optimize", ImVec2(width, height));
        const bool over = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (over) { dl->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), Theme::Overlay(12), Px(8)); ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); }
        const ImVec2 ts = Widgets::TextSize(Theme::semibold, Lang::Tr(label.c_str()));
        Widgets::Text(dl, Theme::semibold, ImVec2(pos.x + (width - ts.x) * 0.5f, pos.y + (height - ts.y) * 0.5f), over ? Theme::kInk : Theme::kInkMuted, label.c_str());
        if (pressed && !g_cleaning.exchange(true)) {
            std::thread([] {
                const auto result = ProcessMonitor::CleanMemory(false);
                std::lock_guard lock(g_cleanMutex);
                g_cleanText = "освобождено " + std::to_string(result.freed / (1024 * 1024)) + " МБ";
                g_cleaning = false;
            }).detach();
        }
        return height;
    }

    // Настройка виджетов прямо на главном экране
    void DrawChooser(ImVec2 pos) {
        ImGui::SetCursorScreenPos(pos);
        if (ImGui::SmallButton("виджеты##chooser")) ImGui::OpenPopup("##widgetChooser");
        if (!Widgets::BeginPopupAnimated("##widgetChooser")) return;
        const auto row = [](const char* label, const char* key, const char* fallback) {
            bool value = On(key, fallback);
            if (Widgets::Check(label, &value)) Config::SetValue("widgets", key, value ? "1" : "0");
        };
        row("Показывать виджеты", "show", "1");
        ImGui::Separator();
        row("Время", "clock", "1");
        bool weather = Config::Get().weatherWidget;
        if (Widgets::Check("Погода", &weather)) Config::Update([&](Settings& s) { s.weatherWidget = weather; });
        row("Уведомления", "notify", "1");
        row("Заметки", "notes", "0");
        row("Календарь", "calendar", "0");
        bool rates = Rates::Enabled();
        if (Widgets::Check("Курсы валют", &rates)) { Config::SetValue("rates", "widget", rates ? "1" : "0"); Rates::Reload(); }
        row("Мониторинг системы", "system", "1");
        row("Медиаплеер", "media", "1");
        Widgets::EndPopupAnimated();
    }
}

bool HomeWidgets::Visible() { return On("show", "1"); }

void HomeWidgets::Draw(ImDrawList* dl, float right, float top, float bottom, float dt, float appear, float minX) {
    const float ease = 1.0f - std::pow(1.0f - std::clamp(appear, 0.0f, 1.0f), 3.0f);
    const float gap = Px(14), width = Px(kWidth);
    const float x = right - width + (1.0f - ease) * Px(30); // выезжает справа
    const float chooserH = ImGui::GetFrameHeight() + Px(6);
    DrawChooser(ImVec2(x + width - ImGui::CalcTextSize("виджеты").x - Px(14), top));
    float y = top + chooserH;
    if (!Visible()) { g_boundsMin = ImVec2(x, top), g_boundsMax = ImVec2(x + width, top + chooserH); return; }

    // Каждая карточка — отдельный блок: в «Редактировании» её можно утащить куда угодно, не трогая соседей
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    ImVec2 lo(x, top), hi(x + width, top + chooserH);
    const auto card = [&](const char* id, const char* label, ImVec2 p, auto draw) {
        const ImVec2 s = HomeLayout::Shift(id, screen);
        const ImVec2 at(p.x + s.x, p.y + s.y);
        const float h = draw(at);
        if (h <= 0) return 0.0f;
        HomeLayout::Report(id, label, at, ImVec2(at.x + width, at.y + h), HomeLayout::kFixed);
        lo = ImVec2(std::min(lo.x, at.x), std::min(lo.y, at.y)), hi = ImVec2(std::max(hi.x, at.x + width), std::max(hi.y, at.y + h));
        return h;
    };
    (void)&DrawClock; // время теперь не карточкой, а текстом под верхним меню (Ui.cpp, «w_clock»)
    if (On("system", "1"))
        y += card("w_system", "система", ImVec2(x, y), [&](ImVec2 p) { const float h = DrawSystem(dl, p, dt, ease) + Px(6); return h + DrawOptimize(ImVec2(p.x, p.y + h)); }) + gap;
    if (On("media", "1") && (y + Px(126) < bottom || HomeLayout::Moved("w_media"))) {
        const float media = card("w_media", "сейчас играет", ImVec2(x, y), [&](ImVec2 p) { return DrawMedia(dl, p, dt, ease); });
        if (media > 0) y += media + gap;
    }
    const float column2 = x - width - gap;
    float y2 = top + chooserH;
    // карточка встаёт в первый столбец, если влезает, иначе во второй
    const auto place = [&](const char* id, const char* label, float height, auto draw) {
        const auto drawn = [&](ImVec2 p) { draw(p); return height; };
        if (y + height < bottom) { card(id, label, ImVec2(x, y), drawn); y += height + gap; }
        else if ((column2 >= minX && y2 + height < bottom) || HomeLayout::Moved(id)) { card(id, label, ImVec2(column2, y2), drawn); y2 += height + gap; }
    };
    if (Rates::Enabled()) place("w_rates", "курсы валют", RatesHeight(), [&](ImVec2 p) { DrawRates(dl, p, ease); });
    if (On("calendar", "0")) place("w_calendar", "календарь", Px(kCalendarH), [&](ImVec2 p) { DrawCalendar(dl, p, ease); });
    if (On("notes", "0")) place("w_notes", "заметки", Px(kNotesH), [&](ImVec2 p) { DrawNotes(dl, p, ease); });
    g_boundsMin = lo, g_boundsMax = hi;
}

bool HomeWidgets::AnyMoved() {
    for (const char* id : { "w_clock", "w_system", "w_media", "w_rates", "w_calendar", "w_notes" })
        if (HomeLayout::Moved(id)) return true;
    return false;
}

// ---------------------------------------------------------------- «чипы» (его выбор: смесь A+B)
// Внизу главной — строка маленьких таблеток с цветным эмодзи: погода, система, музыка, курс.
// Навёл — над таблеткой раскрывается прежняя карточка; увёл мышь с таблетки и карточки — сворачивается. В «Редактировании» строка двигается целиком.
void HomeWidgets::SetDockTop(float y) { g_dockTop = y; }

bool HomeWidgets::ChipsMode() { return Config::Value("widgets", "layout", "chips") != "cards"; }

void HomeWidgets::DrawChips(ImDrawList* dl, float cx, float y, float dt, float appear) {
    if (!Visible() || !On("system", "1")) return;
    // его выбор: показатели кольцами, как в карточке «Система», но в строчку и без наведения; сеть и график убраны
    const float ease = 1.0f - std::pow(1.0f - std::clamp(appear, 0.0f, 1.0f), 3.0f);
    const auto s = SystemMonitor::Snapshot();
    if (!s.ready) return;
    struct Item { float f; std::string value, label; ImU32 subColor; };
    std::vector<Item> items;
    auto tempColor = [](float t) { return t > 0 ? TempColor(t) : Theme::kInkMuted; };
    char v[24], l[64];
    const float cpu = Approach(g_cpu.value, s.cpu, dt);
    snprintf(v, sizeof(v), "%d%%", static_cast<int>(std::lround(cpu)));
    if (s.cpuTemp > 0) snprintf(l, sizeof(l), "%s  %d°", Lang::Tr("Процессор"), static_cast<int>(std::lround(s.cpuTemp))); else snprintf(l, sizeof(l), "%s", Lang::Tr("Процессор"));
    items.push_back({ cpu / 100.0f, v, l, tempColor(s.cpuTemp) });
    const float ram = Approach(g_ram.value, s.ram / 100.0f, dt);
    snprintf(v, sizeof(v), "%d%%", static_cast<int>(std::lround(ram * 100)));
    snprintf(l, sizeof(l), "%s  %.0f/%.0f %s", Lang::Tr("Память"), s.ramUsedGb, s.ramTotalGb, Lang::Tr("ГБ"));
    items.push_back({ ram, v, l, Theme::kInkMuted });
    if (s.hasGpu) {
        const float gpu = Approach(g_gpu.value, s.gpu, dt);
        snprintf(v, sizeof(v), "%d%%", static_cast<int>(std::lround(gpu)));
        if (s.gpuTemp > 0) snprintf(l, sizeof(l), "%s  %d°", Lang::Tr("Видеокарта"), static_cast<int>(std::lround(s.gpuTemp))); else snprintf(l, sizeof(l), "%s", Lang::Tr("Видеокарта"));
        items.push_back({ gpu / 100.0f, v, l, tempColor(s.gpuTemp) });
    }
    if (s.diskTotalGb > 0) {
        const float disk = Approach(g_disk.value, 1.0f - s.diskFreeGb / s.diskTotalGb, dt);
        snprintf(v, sizeof(v), "%d%%", static_cast<int>(std::lround(disk * 100)));
        snprintf(l, sizeof(l), "%s  %.0f %s", Lang::Tr("Диск C"), s.diskFreeGb, Lang::Tr("ГБ своб."));
        items.push_back({ disk, v, l, Theme::kInkMuted });
    }
    const float r = Px(17), thick = Px(4), gap = Px(30), lineH = Theme::semibold->LegacySize;
    std::vector<float> widths;
    float total = -gap;
    for (const auto& it : items) {
        const float w = r * 2 + Px(10) + std::max(Widgets::TextSize(Theme::semibold, it.value.c_str()).x, SmallTextSize(it.label.c_str()).x);
        widths.push_back(w); total += w + gap;
    }
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const ImVec2 shift = HomeLayout::Shift("w_chips", screen);
    float x = std::round(cx - total * 0.5f + shift.x);
    const float cy = y + shift.y + Px(12) + (1.0f - ease) * Px(16);
    HomeLayout::Report("w_chips", "показатели", ImVec2(x - Px(8), cy - r - Px(8)), ImVec2(x + total + Px(8), cy + r + Px(8)), HomeLayout::kFixed);
    const Theme::Color ca = Theme::Accent(), cb = Theme::Accent().Mix({ 244, 114, 182 }, 0.6f);
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        const ImVec2 c(x + r, cy);
        dl->AddCircleFilled(c, r + thick, Theme::Background(0).WithAlpha(0.35f * ease), 40); // мягкая тень под кольцом — читается на любом фоне
        dl->PathArcTo(c, r, 0, kPi * 2, 40);
        dl->PathStroke(Theme::Overlay(static_cast<int>(26 * ease)), ImDrawFlags_Closed, thick);
        const float f = std::clamp(it.f, 0.0f, 1.0f);
        if (f > 0.005f) {
            const int seg = std::max(2, static_cast<int>(40 * f));
            const float start = -kPi * 0.5f, sweep = kPi * 2 * f;
            for (int k = 0; k < seg; ++k) {
                const float t0 = static_cast<float>(k) / seg, t1 = static_cast<float>(k + 1) / seg;
                dl->PathArcTo(c, r, start + sweep * t0, start + sweep * t1 + 0.01f, 3);
                dl->PathStroke(ca.Mix(cb, (t0 + t1) * 0.5f).WithAlpha(ease), 0, thick);
            }
            dl->AddCircleFilled(ImVec2(c.x, c.y - r), thick * 0.5f, ca.WithAlpha(ease), 10);
            dl->AddCircleFilled(ImVec2(c.x + std::cos(start + sweep) * r, c.y + std::sin(start + sweep) * r), thick * 0.5f, cb.Mix(ca, 1.0f - f).WithAlpha(ease), 10);
        }
        const float tx = x + r * 2 + Px(10);
        const ImVec2 ls = SmallTextSize(it.label.c_str());
        const float block = lineH + Px(1) + ls.y;
        Widgets::Text(dl, Theme::semibold, ImVec2(tx, cy - block * 0.5f), Fade(Theme::kInk, ease), it.value.c_str());
        SmallText(dl, ImVec2(tx, cy - block * 0.5f + lineH + Px(1)), Fade(Theme::kInkSoft, ease), it.label.c_str());
        x += widths[i] + gap;
    }
}

// ---------------------------------------------------------------------- «Аврора»: строка из четырёх стеклянных виджетов внизу
namespace {
    // мини-график: линия акцента и заливка, тающая вниз; только из настоящих значений (нет истории — графика нет)
    void AuroraChart(ImDrawList* dl, ImVec2 min, ImVec2 max, const std::vector<float>& values, float alpha) {
        if (values.size() < 2) return;
        float lo = values[0], hi = values[0];
        for (float v : values) { lo = std::min(lo, v); hi = std::max(hi, v); }
        if (hi - lo < 1e-3f) { lo -= 1.0f; hi += 1.0f; }
        std::vector<ImVec2> pts(values.size());
        for (size_t i = 0; i < values.size(); ++i)
            pts[i] = ImVec2(min.x + (max.x - min.x) * i / (values.size() - 1), max.y - (max.y - min.y) * (0.1f + 0.85f * (values[i] - lo) / (hi - lo)));
        const Theme::Color acc = Theme::Accent();
        const int start = dl->VtxBuffer.Size;
        for (size_t i = 0; i + 1 < pts.size(); ++i)
            dl->AddQuadFilled(pts[i], pts[i + 1], ImVec2(pts[i + 1].x, max.y), ImVec2(pts[i].x, max.y), acc.WithAlpha(1.0f));
        const float h = std::max(max.y - min.y, 1.0f);
        for (int i = start; i < dl->VtxBuffer.Size; ++i) {
            ImDrawVert& v = dl->VtxBuffer[i];
            v.col = acc.WithAlpha((Theme::Light() ? 0.18f : 0.26f) * alpha * std::clamp((max.y - v.pos.y) / h, 0.0f, 1.0f));
        }
        dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), acc.WithAlpha(alpha), 0, Px(1.6f));
    }

    float g_auroraHover[4] = {};
}

void HomeWidgets::DrawAuroraRow(ImDrawList* dl, float cx, float bottom, float dt, float appear) {
    if (!Visible()) return;
    const float ease = 1.0f - std::pow(1.0f - std::clamp(appear, 0.0f, 1.0f), 3.0f);
    if (ease <= 0.01f) return;
    struct Tile { Icon icon; std::string label, value; std::vector<float> chart, bars; };
    std::vector<Tile> cards;
    char text[96];
    if (Config::Get().weatherWidget) { // погода: город · небо, температура, ход температуры по часам из прогноза
        const auto w = Weather::Snapshot();
        if (w.ready) {
            Tile c{ Icon::Cloud };
            c.label = w.city.empty() ? w.description : w.description.empty() ? w.city : w.city + " · " + w.description;
            snprintf(text, sizeof(text), "%+d°", static_cast<int>(std::lround(w.temperature)));
            c.value = text;
            for (size_t i = 0; i < w.next.size() && i < 12; ++i) c.chart.push_back(w.next[i].temperature);
            cards.push_back(std::move(c));
        }
    }
    if (On("system", "1")) { // процессор: загрузка за последние полминуты
        const auto s = SystemMonitor::Snapshot();
        if (s.ready) {
            Tile c{ Icon::Cpu, Lang::Tr("процессор") };
            snprintf(text, sizeof(text), "%d %%", static_cast<int>(std::lround(s.cpu)));
            c.value = text;
            for (int i = SystemMonitor::kHistory / 2; i < SystemMonitor::kHistory; ++i) c.chart.push_back(s.cpuHistory[i]);
            cards.push_back(std::move(c));
        }
    }
    if (On("media", "1")) { // музыка: исполнитель, песня; столбики — настоящая громкость уже прозвучавших мест трека
        const auto t = MediaNow::Snapshot();
        if (t.present) {
            Tile c{ Icon::Music, t.artist.empty() ? t.app : t.artist, t.title.empty() ? std::string(Lang::Tr("без названия")) : t.title };
            if (t.duration > 0) {
                float lv[TrackWave::kSlots];
                TrackWave::Levels(t, lv);
                const int now = std::clamp(static_cast<int>(t.position / t.duration * TrackWave::kSlots), 0, TrackWave::kSlots - 1);
                for (int i = std::max(0, now - 9); i <= now; ++i) if (lv[i] >= 0) c.bars.push_back(lv[i]);
            }
            cards.push_back(std::move(c));
        }
    }
    if (Rates::Enabled()) { // курс: первая валюта к местной (истории курса нет — без графика)
        const auto r = Rates::Snapshot();
        if (r.ready && !r.items.empty()) cards.push_back(Tile{ Icon::Coins, r.items[0].code + " → " + r.base, Money(r.items[0].value) });
    }
    if (cards.empty()) return;
    const float w = Theme::Mk(210), h = Theme::Mk(112), gap = Theme::Mk(12);
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const int fit = std::max(1, static_cast<int>((screen.x - Px(32) + gap) / (w + gap)));
    const int n = std::min(static_cast<int>(cards.size()), std::min(fit, 4));
    const ImVec2 shift = HomeLayout::Shift("w_chips", screen);
    const float total = n * w + (n - 1) * gap;
    float x = std::round(cx - total * 0.5f + shift.x);
    const float y = std::round(bottom - h + shift.y + (1.0f - ease) * Px(16));
    HomeLayout::Report("w_chips", "виджеты", ImVec2(x - Px(6), y - Px(6)), ImVec2(x + total + Px(6), y + h + Px(6)), HomeLayout::kFixed);
    for (int i = 0; i < n; ++i, x += w + gap) {
        const Tile& c = cards[i];
        const ImVec2 a(x, y), b(x + w, y + h);
        const bool hover = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered();
        Approach(g_auroraHover[i], hover ? 1.0f : 0.0f, dt, 10.0f);
        const int v0 = dl->VtxBuffer.Size;
        Theme::Glass(dl, a, b, Theme::Mk(20), g_auroraHover[i]);
        const float pad = Theme::Mk(16), inner = w - pad * 2;
        const float ls = Theme::Mk(12), vs = Theme::Mk(22);
        Widgets::DrawIcon(dl, c.icon, ImVec2(a.x + pad + Theme::Mk(7), a.y + Theme::Mk(14) + ls * 0.6f), Theme::Mk(14), Theme::Accent().WithAlpha(1.0f));
        const auto fitTo = [](ImFont* font, float size, std::string s, float width) { // с многоточием, если не влезает
            while (s.size() > 1 && font->CalcTextSizeA(size, FLT_MAX, 0.0f, s.c_str()).x > width) {
                std::wstring ws = Text::ToWide(s);
                if (ws.size() < 2) break;
                ws.resize(ws.size() - 2);
                s = Text::ToUtf8(ws) + "…";
            }
            return s;
        };
        const std::string label = fitTo(Theme::body, ls, c.label, inner - Theme::Mk(22));
        dl->AddText(Theme::body, ls, ImVec2(a.x + pad + Theme::Mk(22), a.y + Theme::Mk(14)), Theme::InkFaint(), label.c_str());
        const std::string value = fitTo(Theme::semibold, vs, c.value, inner);
        dl->AddText(Theme::semibold, vs, ImVec2(a.x + pad, a.y + Theme::Mk(34)), Theme::kInk, value.c_str());
        const ImVec2 ca(a.x + pad, a.y + Theme::Mk(70)), cb(a.x + pad + std::min(inner, Theme::Mk(110)), b.y - Theme::Mk(12));
        if (!c.chart.empty()) AuroraChart(dl, ca, cb, c.chart, 1.0f);
        if (!c.bars.empty()) { // столбики с вертикальным градиентом G
            const float bw = Theme::Mk(4), step = Theme::Mk(7);
            const ImU32 stops[2] = { Theme::GradStop(0).WithAlpha(1.0f), Theme::GradStop(2).WithAlpha(1.0f) };
            const float pos[2] = { 0.0f, 1.0f };
            for (size_t k = 0; k < c.bars.size(); ++k) {
                const float bh = std::max(Theme::Mk(5), (cb.y - ca.y) * std::clamp(0.2f + 0.8f * c.bars[k], 0.0f, 1.0f));
                const ImVec2 p0(ca.x + k * step, cb.y - bh), p1(ca.x + k * step + bw, cb.y);
                const int s0 = dl->VtxBuffer.Size;
                dl->AddRectFilled(p0, p1, IM_COL32_WHITE, bw * 0.5f);
                Theme::Shade(dl, s0, p0, p1, stops, pos, 2, 180.0f);
            }
        }
        if (ease < 0.999f) for (int k = v0; k < dl->VtxBuffer.Size; ++k) dl->VtxBuffer[k].col = Fade(dl->VtxBuffer[k].col, ease);
    }
}

// ---------------------------------------------------------------- «компактный минимализм»: виджеты маленькими плашками по бокам
// Плашка — значок и одно значение; под мышью плавно раскрывается в свою карточку. Раскладка заранее:
// у каждой стороны своя зона, плашки идут сверху вниз с зазором 12, раскрытая раздвигает соседей только внутри зоны,
// а не влезает — не раскрывается. Так виджеты никогда не задевают друг друга и остальное.
namespace {
    struct CompactState { float open = 0, height = 0, hoverAt = -10; bool want = false; };
    CompactState g_compact[8];
    std::vector<ImVec4> g_compactRects; // что нарисовано в этом кадре (для проверки пересечений)
    std::vector<ImVec4> g_bottomRects; // нижний ряд: кольца и курс (для проверки пересечений)
    float g_cardH[8] = {}; // высота раскрытой карточки (прошлый кадр)

    std::string ShortDate(const std::tm& t) {
        static const char* kMon[] = { "янв", "фев", "мар", "апр", "мая", "июн", "июл", "авг", "сен", "окт", "ноя", "дек" };
        return std::to_string(t.tm_mday) + " " + Lang::Tr(kMon[t.tm_mon]);
    }

    float DrawWeatherCard(ImDrawList* dl, ImVec2 pos, float alpha) { // подробности погоды словами — без своих графиков
        const auto w = Weather::Snapshot();
        const float width = Px(kWidth), height = Px(132);
        static float s_hover = 0;
        const float lift = Card(dl, pos, ImVec2(pos.x + width, pos.y + height), alpha, s_hover);
        ImVec2 p(pos.x + Px(kPad), pos.y + Px(kPad) - lift);
        char t[32];
        snprintf(t, sizeof(t), "%+d°", static_cast<int>(std::lround(w.temperature)));
        dl->AddText(Theme::semibold, Px(30), p, Fade(Theme::kInk, alpha), t);
        const float tw = Theme::semibold->CalcTextSizeA(Px(30), FLT_MAX, 0.0f, t).x;
        dl->AddText(Theme::body, Px(14), ImVec2(p.x + tw + Px(12), p.y + Px(4)), Fade(Theme::kInk, alpha), Fit(Theme::body, w.city, Px(kWidth) - Px(kPad) * 2 - tw - Px(12)).c_str());
        dl->AddText(Theme::body, Px(13), ImVec2(p.x + tw + Px(12), p.y + Px(22)), Fade(Theme::kInkMuted, alpha), w.description.c_str());
        char line[96];
        snprintf(line, sizeof(line), "%s %+d°  ·  %+d° … %+d°", Lang::Tr("ощущается"), static_cast<int>(std::lround(w.feelsLike)), static_cast<int>(std::lround(w.low)), static_cast<int>(std::lround(w.high)));
        dl->AddText(Theme::body, Px(13), ImVec2(p.x, p.y + Px(52)), Fade(Theme::kInkSoft, alpha), line);
        if (!w.advice.empty()) dl->AddText(Theme::body, Px(13), ImVec2(p.x, p.y + Px(74)), Fade(Theme::kInkMuted, alpha), Fit(Theme::body, w.advice, Px(kWidth) - Px(kPad) * 2).c_str());
        return height;
    }
}

void HomeWidgets::DrawCompact(ImDrawList* dl, ImVec2 leftMin, ImVec2 leftMax, ImVec2 rightMin, ImVec2 rightMax, float dt, float appear) {
    g_compactRects.clear();
    if (!Visible()) return;
    const float alpha = std::clamp(appear, 0.0f, 1.0f);
    const std::tm now = Now();
    enum { kClock, kWeather, kCalendar, kNotes, kMedia, kSystem, kRates };
    struct W { int id; bool left; Glyphs::Id glyph; Glyphs::Tone tone; std::string value; };
    std::vector<W> list;
    char buf[64];
    if (On("clock", "1")) { snprintf(buf, sizeof(buf), "%02d:%02d", now.tm_hour, now.tm_min); list.push_back({ kClock, true, Glyphs::Id::Clock, Glyphs::Tone::Blu, buf }); }
    if (Config::Get().weatherWidget) {
        const auto w = Weather::Snapshot();
        if (w.ready) { snprintf(buf, sizeof(buf), "%+d°", static_cast<int>(std::lround(w.temperature))); list.push_back({ kWeather, true, Glyphs::Id::Weather, Glyphs::Tone::Amb, buf }); }
    }
    if (On("calendar", "0")) list.push_back({ kCalendar, true, Glyphs::Id::Clock, Glyphs::Tone::Ros, ShortDate(now) });
    if (On("notes", "0")) {
        LoadNotes();
        std::string first = g_notes;
        first = first.substr(0, first.find('\n'));
        list.push_back({ kNotes, true, Glyphs::Id::Doc, Glyphs::Tone::Tea, first.empty() ? std::string(Lang::Tr("Заметки")) : first });
    }
    if (On("media", "1")) {
        const auto t = MediaNow::Snapshot();
        if (t.present && !t.title.empty()) list.push_back({ kMedia, false, Glyphs::Id::Music, Glyphs::Tone::Ros, t.title });
    }
    if (On("system", "1")) {
        const auto s = SystemMonitor::Snapshot();
        snprintf(buf, sizeof(buf), "%s %.0f %%  ·  %s %.0f %%", Lang::Tr("ЦП"), s.cpu, Lang::Tr("ОЗУ"), s.ram);
        list.push_back({ kSystem, false, Glyphs::Id::Chip, Glyphs::Tone::Amb, buf });
    }
    if (Rates::Enabled()) {
        const auto r = Rates::Snapshot();
        if (r.ready && !r.items.empty()) list.push_back({ kRates, false, Glyphs::Id::Refresh, Glyphs::Tone::Tea, r.items.front().code + " " + Money(r.items.front().value) });
    }

    const float gap = Px(12), compactH = Px(44), compactW = Px(196);
    for (int side = 0; side < 2; ++side) {
        const ImVec2 zmin = side == 0 ? leftMin : rightMin, zmax = side == 0 ? leftMax : rightMax;
        const float zoneW = zmax.x - zmin.x;
        if (zoneW < Px(150) || zmax.y - zmin.y < compactH) continue; // места нет — на этой стороне виджетов нет совсем
        std::vector<W*> items;
        for (W& w : list) if (w.left == (side == 0)) items.push_back(&w);
        // сколько влезает по высоте свёрнутыми — остальные не показываем
        while (!items.empty() && items.size() * (compactH + gap) - gap > zmax.y - zmin.y) items.pop_back();
        const float plateW = std::min(compactW, zoneW);
        float y = zmin.y;
        for (size_t i = 0; i < items.size(); ++i) {
            W& w = *items[i];
            CompactState& st = g_compact[w.id];
            const float cardH = g_cardH[w.id] > 0 ? g_cardH[w.id] : Px(160);
            const float below = (items.size() - 1 - i) * (compactH + gap); // место, которое нужно оставить плашкам ниже
            const bool fits = zoneW >= Px(kWidth) && y + cardH + below <= zmax.y;
            const float targetH = st.want && fits ? cardH : compactH;
            if (st.height <= 0) st.height = compactH;
            Theme::Motion::To(st.height, targetH, dt, Theme::Motion::kNormal);
            Theme::Motion::To(st.open, st.want && fits ? 1.0f : 0.0f, dt, Theme::Motion::kNormal);
            const float curW = plateW + (Px(kWidth) - plateW) * st.open;
            const float x = side == 0 ? zmin.x : zmax.x - curW;
            const ImVec2 a(x, y), b(x + curW, y + st.height);
            // наведение: раскрыта — пока мышь над ней; свёрнутая раскрывается, когда мышь на плашке
            const bool over = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            if (over || (st.open > 0.5f && ImGui::IsAnyItemActive() && ImGui::IsMouseHoveringRect(a, b, false))) st.hoverAt = static_cast<float>(ImGui::GetTime());
            st.want = ImGui::GetTime() - st.hoverAt < 0.25; // увели мышь — свернётся через четверть секунды
            // свёрнутая плашка
            const float plateA = alpha * (1.0f - st.open);
            if (plateA > 0.01f) {
                const ImVec2 p0(side == 0 ? zmin.x : zmax.x - plateW, y), p1(p0.x + plateW, y + compactH);
                static float s_hot[8] = {};
                Theme::Motion::To(s_hot[w.id], over ? 1.0f : 0.0f, dt, Theme::Motion::kFast);
                dl->AddRectFilled(p0, p1, Fade(Theme::Light() ? Theme::SurfaceSolid() : IM_COL32(255, 255, 255, static_cast<int>(12 + 8 * s_hot[w.id])), plateA * (Theme::Light() ? 0.85f : 1.0f)), compactH * 0.5f);
                dl->AddRect(p0, p1, Fade(Theme::Line(1.0f + s_hot[w.id]), plateA), compactH * 0.5f, 0, Px(1));
                Glyphs::Badge(dl, w.glyph, w.tone, ImVec2(p0.x + Px(8) + Px(14), y + compactH * 0.5f), Px(28), Theme::Light() ? Theme::SurfaceSolid() : Theme::Background(0).WithAlpha(1.0f));
                dl->AddText(Theme::semibold, Px(14), ImVec2(p0.x + Px(44), y + compactH * 0.5f - Px(8.5f)), Fade(Theme::kInk, plateA), Fit(Theme::semibold, w.value, plateW - Px(56)).c_str());
            }
            // раскрытая карточка — проявляется, когда место уже освободилось
            const float cardA = alpha * std::clamp((st.open - 0.35f) / 0.65f, 0.0f, 1.0f);
            if (cardA > 0.01f) {
                const ImVec2 cp(side == 0 ? zmin.x : zmax.x - Px(kWidth), y);
                ImGui::PushClipRect(ImVec2(cp.x - Px(6), y - Px(6)), ImVec2(cp.x + Px(kWidth) + Px(6), y + st.height + Px(6)), true);
                float h = 0;
                switch (w.id) {
                case kClock: DrawClock(dl, cp, cardA); h = Px(kClockH); break;
                case kWeather: h = DrawWeatherCard(dl, cp, cardA); break;
                case kCalendar: DrawCalendar(dl, cp, cardA); h = Px(kCalendarH); break;
                case kNotes: DrawNotes(dl, cp, cardA); h = Px(kNotesH); break;
                case kMedia: h = DrawMedia(dl, cp, dt, cardA); break;
                case kSystem: h = DrawSystem(dl, cp, dt, cardA); break;
                case kRates: h = DrawRates(dl, cp, cardA); break;
                default: break;
                }
                ImGui::PopClipRect();
                if (h > 0) g_cardH[w.id] = h;
            } else if (g_cardH[w.id] <= 0) { // высоту карточки узнаём заранее (у части она постоянная)
                g_cardH[w.id] = w.id == kClock ? Px(kClockH) : w.id == kCalendar ? Px(kCalendarH) : w.id == kNotes ? Px(kNotesH) : w.id == kRates ? RatesHeight() : w.id == kMedia ? Px(126) : w.id == kWeather ? Px(132) : Px(230);
            }
            g_compactRects.push_back(ImVec4(a.x, a.y, b.x, b.y));
            y = b.y + gap;
        }
    }
}

void HomeWidgets::CompactRects(std::vector<ImVec4>& out) { out = g_compactRects; out.insert(out.end(), g_bottomRects.begin(), g_bottomRects.end()); }

// ---------------------------------------------------------------- плитки виджетов на главной (минимализм)
// Его просьба: виджеты — красивыми плитками на самой главной, а не текстом по бокам. Ряд стеклянных плиток под подсказками,
// шириной с поле ввода: значок в кружке и подпись, крупное значение, строка подробностей; у системы — полоски ЦП/ОЗУ,
// у музыки — полоска трека. Не влезает по высоте — ряд не рисуется (тогда Ui показывает прежние плашки по бокам).
namespace {
    float g_tileHover[8] = {};
    std::string FitSize(ImFont* font, float size, std::string s, float width) {
        if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, s.c_str()).x <= width) return s;
        std::wstring w = Text::ToWide(s);
        while (w.size() > 1 && font->CalcTextSizeA(size, FLT_MAX, 0.0f, (Text::ToUtf8(w) + "…").c_str()).x > width) w.pop_back();
        return Text::ToUtf8(w) + "…";
    }
    const char* WeekDay(int d) {
        static const char* kDays[] = { "воскресенье", "понедельник", "вторник", "среда", "четверг", "пятница", "суббота" };
        return Lang::Tr(kDays[std::clamp(d, 0, 6)]);
    }
}

// ---------------------------------------------------------------- главная: погода и медиа по верхним углам, нагрузка — пилюлей внизу по центру,
// курс — плиткой в правом нижнем углу. Одна система: плитки 20, подплитки 12, отступы 16/24, текст 13/14/16/20/32+,
// все цифры — жирным моноширинным (Theme::num), подписи — полужирным, один акцент (любимый цвет).
namespace {
    float g_weatherOpen = 0;           // погода раскрыта (часы и дни) 0…1
    float g_spectrum[64] = {};         // визуализатор медиа: сглаженные высоты столбиков
    int g_ratePeriod = -1;             // график курса: 0 — 7 дней, 1 — 30 дней

    ImU32 UpColor() { return Theme::Light() ? IM_COL32(24, 122, 78, 255) : IM_COL32(94, 214, 160, 255); }
    ImU32 DownColor() { return Theme::Light() ? IM_COL32(190, 48, 72, 255) : IM_COL32(255, 128, 148, 255); }
    ImU32 TileUnder() { return Theme::Light() ? Theme::SurfaceSolid() : Theme::Background(0).WithAlpha(1.0f); }
    ImU32 Ink(float a) { return Fade(Theme::kInk | IM_COL32_A_MASK, a); }
    ImU32 Sec() { return Ink(Theme::Light() ? 0.76f : 0.74f); } // второстепенное: контраст ≥ 4.5:1 и в светлой, и в тёмной
    ImU32 Ter() { return Ink(Theme::Light() ? 0.64f : 0.58f); } // самое тихое, но всё ещё ≥ 4.5:1
    ImU32 SubFill() { return Theme::Overlay(Theme::Light() ? 8 : 10); }
    ImU32 Track() { return Theme::Overlay(Theme::Light() ? 18 : 26); }

    const char* ShortDay(int d) {
        static const char* kDays[] = { "Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб" };
        return Lang::Tr(kDays[std::clamp(d, 0, 6)]);
    }

    void FadeFrom(ImDrawList* dl, int v0, float alpha) {
        if (alpha < 0.999f) for (int k = v0; k < dl->VtxBuffer.Size; ++k) dl->VtxBuffer[k].col = Fade(dl->VtxBuffer[k].col, alpha);
    }

    // текст: левый край, верх; по центру; по правому краю — всё по целым пикселям, чтобы не дрожало
    float TextW(ImFont* f, float size, const char* s) { return f->CalcTextSizeA(size, FLT_MAX, 0.0f, s).x; }
    void TextAt(ImDrawList* dl, ImFont* f, float size, float x, float y, ImU32 c, const char* s) { dl->AddText(f, size, ImVec2(std::round(x), std::round(y)), c, s); }
    void TextC(ImDrawList* dl, ImFont* f, float size, float cx, float y, ImU32 c, const char* s) { TextAt(dl, f, size, cx - TextW(f, size, s) * 0.5f, y, c, s); }
    void TextR(ImDrawList* dl, ImFont* f, float size, float right, float y, ImU32 c, const char* s) { TextAt(dl, f, size, right - TextW(f, size, s), y, c, s); }
    void Comma(char* s) { for (char* p = s; *p; ++p) if (*p == '.') *p = ','; }

    // ---- значки неба: тонкие линии одного семейства (как Lucide: сетка 24, линия 1,75), цветом текста — без мультяшной заливки
    void CloudPath(ImDrawList* dl, ImVec2 o, float k, float dy) {
        auto P = [&](float x, float y) { return ImVec2(o.x + x * k, o.y + (y + dy) * k); };
        dl->PathArcTo(P(17, 14.5f), 3.5f * k, kPi * 0.5f, -kPi * 0.5f, 14);
        dl->PathArcTo(P(11.5f, 11.5f), 5.5f * k, -0.1f, -kPi, 20);
        dl->PathArcTo(P(6.5f, 14.5f), 3.5f * k, -kPi * 0.5f, -kPi * 1.5f, 14);
    }
    void SunPath(ImDrawList* dl, ImVec2 c, float r, float ray, float rayLen, ImU32 col, float th) {
        dl->AddCircle(c, r, col, 28, th);
        for (int i = 0; i < 8; ++i) {
            const float a = kPi * 0.25f * i;
            const ImVec2 d(std::cos(a), std::sin(a));
            dl->AddLine(ImVec2(c.x + d.x * ray, c.y + d.y * ray), ImVec2(c.x + d.x * (ray + rayLen), c.y + d.y * (ray + rayLen)), col, th);
        }
    }
    void MoonPath(ImDrawList* dl, ImVec2 c, float r, ImU32 col, float th) {
        // серп, открытый вверх-вправо: длинная дуга круга от −80° до 10° через низ и лево,
        // внутренняя дуга — круг с центром на биссектрисе (−35°), проходит через те же концы
        const float a1 = 10.0f * kPi / 180.0f, a2 = (360.0f - 80.0f) * kPi / 180.0f, mid = -35.0f * kPi / 180.0f;
        const ImVec2 p1(c.x + r * std::cos(a1), c.y + r * std::sin(a1)), p2(c.x + r * std::cos(a2), c.y + r * std::sin(a2));
        const ImVec2 c2(c.x + r * 0.95f * std::cos(mid), c.y + r * 0.95f * std::sin(mid));
        const float r2 = std::hypot(p1.x - c2.x, p1.y - c2.y);
        float b1 = std::atan2(p2.y - c2.y, p2.x - c2.x), b2 = std::atan2(p1.y - c2.y, p1.x - c2.x);
        const float toC = std::atan2(c.y - c2.y, c.x - c2.x); // внутренняя дуга идёт со стороны центра луны
        auto norm = [](float x) { while (x < 0) x += kPi * 2; while (x >= kPi * 2) x -= kPi * 2; return x; };
        const float fwd = norm(b2 - b1);
        b2 = norm(toC - b1) < fwd ? b1 + fwd : b1 - (kPi * 2 - fwd); // идём в ту сторону, где центр луны
        dl->PathArcTo(c, r, a1, a2, 32);
        dl->PathArcTo(c2, r2, b1, b2, 20);
        dl->PathStroke(col, ImDrawFlags_Closed, th);
    }
    void SkyLine(ImDrawList* dl, Weather::Sky sky, bool night, ImVec2 center, float size, ImU32 col) {
        using Weather::Sky;
        const float k = size / 24.0f, th = std::max(1.2f, 1.75f * k);
        const ImVec2 o(center.x - size * 0.5f, center.y - size * 0.5f);
        auto P = [&](float x, float y) { return ImVec2(o.x + x * k, o.y + y * k); };
        switch (sky) {
        case Sky::Clear:
            if (night) MoonPath(dl, P(12, 12), 7.5f * k, col, th);
            else SunPath(dl, P(12, 12), 4 * k, 7 * k, 2.5f * k, col, th);
            return;
        case Sky::PartlyCloudy:
            if (night) MoonPath(dl, P(8.5f, 8), 4.2f * k, col, th);
            else SunPath(dl, P(8, 8), 2.6f * k, 4.6f * k, 1.6f * k, col, th);
            CloudPath(dl, ImVec2(o.x + 2 * k, o.y + 3 * k), k * 0.86f, 0);
            dl->PathStroke(col, ImDrawFlags_Closed, th);
            return;
        case Sky::Cloudy: CloudPath(dl, o, k, -1); dl->PathStroke(col, ImDrawFlags_Closed, th); return;
        case Sky::Fog:
            CloudPath(dl, o, k, -4); dl->PathStroke(col, ImDrawFlags_Closed, th);
            dl->AddLine(P(5, 18), P(19, 18), col, th);
            dl->AddLine(P(7, 21.5f), P(17, 21.5f), col, th);
            return;
        case Sky::Snow:
            CloudPath(dl, o, k, -4); dl->PathStroke(col, ImDrawFlags_Closed, th);
            for (const ImVec2 p : { P(8, 18), P(12, 20.5f), P(16, 18) }) dl->AddCircleFilled(p, th * 0.9f, col, 10);
            return;
        case Sky::Thunder:
            CloudPath(dl, o, k, -4); dl->PathStroke(col, ImDrawFlags_Closed, th);
            dl->PathLineTo(P(13, 15)); dl->PathLineTo(P(10.5f, 19)); dl->PathLineTo(P(13.5f, 19)); dl->PathLineTo(P(11, 23));
            dl->PathStroke(col, 0, th);
            return;
        default: // дождь и морось
            CloudPath(dl, o, k, -4); dl->PathStroke(col, ImDrawFlags_Closed, th);
            for (int i = 0; i < 3; ++i) {
                const float x = 8 + i * 4.0f, len = sky == Sky::Drizzle ? 2.0f : 3.5f;
                dl->AddLine(P(x, 17), P(x - 1, 17 + len), col, th);
            }
            return;
        }
    }

    // ---- плитка и подплитка
    void TileBg(ImDrawList* dl, ImVec2 a, ImVec2 b, float hover, ImU32 tint = 0) {
        const float r = Px(24);
        Theme::SoftShadow(dl, a, b, r, Px(8), Px(28), Theme::ShadowColor(1.1f));
        const bool lt = Theme::Light();
        const Theme::Color base = lt ? Theme::Color{ 252, 252, 253 } : Theme::Background(0).Mix(Theme::Color{ 0, 0, 0 }, 0.28f);
        dl->AddRectFilled(a, b, base.WithAlpha(lt ? 0.97f : 0.96f), r); // карточки всплывают над подсказками — почти непрозрачные
        if (tint) { // плитка музыки: цвет трека по диагонали
            const ImU32 none = tint & ~IM_COL32_A_MASK;
            const int vs = dl->VtxBuffer.Size;
            dl->AddRectFilled(a, b, IM_COL32_WHITE, r);
            const ImVec2 d(b.x - a.x, b.y - a.y);
            for (int k = vs; k < dl->VtxBuffer.Size; ++k) {
                ImDrawVert& vtx = dl->VtxBuffer[k];
                const float u = std::clamp(((vtx.pos.x - a.x) / d.x * 0.6f + (vtx.pos.y - a.y) / d.y * 0.4f), 0.0f, 1.0f);
                vtx.col = u < 0.75f ? Fade(tint, 1.0f - u / 0.75f * 0.75f) : Fade(tint, (1.0f - u) / 0.25f * 0.25f);
            }
            (void)none;
        }
        dl->AddRect(a, b, lt ? IM_COL32(20, 20, 30, 22) : IM_COL32(255, 255, 255, static_cast<int>(26 + 10 * hover)), r, 0, Px(1));
        if (!lt) dl->AddLine(ImVec2(a.x + r, a.y + Px(1)), ImVec2(b.x - r, a.y + Px(1)), IM_COL32(255, 255, 255, 16), Px(1)); // блик по верхней кромке
    }
    // Свет за плиткой (как лента за телевизором): у каждой стороны свой цвет — левая, верхняя, правая, нижняя.
    // Цвета и яркость плавно догоняют содержимое (≈0,4 с), без мерцания.
    struct Glow { Theme::Color side[4] = {}; float k = 0; bool ready = false; };
    void GlowStep(Glow& g, const Theme::Color (&target)[4], float strength, float dt) {
        const float f = 1.0f - std::exp(-dt * 2.6f);
        for (int i = 0; i < 4; ++i) g.side[i] = g.ready ? g.side[i].Mix(target[i], f) : target[i];
        g.ready = true;
        g.k += (strength - g.k) * (1.0f - std::exp(-dt * (strength > g.k ? 9.0f : 3.0f))); // вспыхивает быстрее, гаснет мягче
    }
    void Ambilight(ImDrawList* dl, ImVec2 a, ImVec2 b, const Glow& g, float alpha) {
        if (!g.ready || g.k * alpha < 0.01f) return;
        const bool lt = Theme::Light();
        const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        constexpr int kLayers = 12;
        for (int l = kLayers; l >= 1; --l) {
            const float e = Px(7) * l, fall = 1.0f - static_cast<float>(l) / (kLayers + 1);
            const float la = g.k * alpha * fall * fall * (lt ? 0.07f : 0.11f);
            const ImVec2 a2(a.x - e, a.y - e), b2(b.x + e, b.y + e);
            const int vs = dl->VtxBuffer.Size;
            dl->AddRectFilled(a2, b2, IM_COL32_WHITE, Px(24) + e);
            const float hw = (b2.x - a2.x) * 0.5f, hh = (b2.y - a2.y) * 0.5f;
            for (int k = vs; k < dl->VtxBuffer.Size; ++k) {
                ImDrawVert& v = dl->VtxBuffer[k];
                const float wx = (v.pos.x - c.x) / hw, wy = (v.pos.y - c.y) / hh;
                const float ax = std::fabs(wx), ay = std::fabs(wy), sum = std::max(1e-3f, ax + ay);
                const Theme::Color& h = wx < 0 ? g.side[0] : g.side[2];
                const Theme::Color& vv = wy < 0 ? g.side[1] : g.side[3];
                v.col = h.Mix(vv, ay / sum).WithAlpha(la);
            }
        }
    }
    Theme::Color SkyColor(Weather::Sky sky, bool night) { // цвет неба для плитки погоды
        using Weather::Sky;
        if (night) return sky == Sky::Clear || sky == Sky::PartlyCloudy ? Theme::Color{ 72, 78, 168 } : Theme::Color{ 58, 66, 110 };
        switch (sky) {
        case Sky::Clear: return Theme::Color{ 64, 140, 230 };
        case Sky::PartlyCloudy: return Theme::Color{ 86, 132, 196 };
        case Sky::Cloudy: case Sky::Fog: return Theme::Color{ 104, 116, 140 };
        case Sky::Snow: return Theme::Color{ 150, 188, 232 };
        case Sky::Thunder: return Theme::Color{ 110, 78, 170 };
        default: return Theme::Color{ 52, 112, 160 };
        }
    }

    void SubTile(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on = false) {
        dl->AddRectFilled(a, b, on ? Theme::Overlay(Theme::Light() ? 16 : 20) : SubFill(), Px(14));
    }

    // вертикальная заливка под кривой: у кривой — top, у пола — bottom
    void AreaFill(ImDrawList* dl, const ImVec2* pts, int n, float floorY, ImU32 top, ImU32 bottom) {
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        for (int i = 0; i + 1 < n; ++i) {
            dl->PrimReserve(6, 4);
            const ImDrawIdx idx = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
            dl->PrimWriteIdx(idx); dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 1)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 2));
            dl->PrimWriteIdx(idx); dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 2)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 3));
            dl->PrimWriteVtx(pts[i], uv, top);
            dl->PrimWriteVtx(pts[i + 1], uv, top);
            dl->PrimWriteVtx(ImVec2(pts[i + 1].x, floorY), uv, bottom);
            dl->PrimWriteVtx(ImVec2(pts[i].x, floorY), uv, bottom);
        }
    }

    // ================================================================ погода
    // Свёрнуто: город и мин/макс, значок + крупная температура + состояние, три подплитки (ветер, влажность, осадки).
    // Под мышью плитка плавно растёт: часы (5 подплиток) и дни строками с полоской «от и до».
    float WeatherBaseH() { return Px(20 + 18 + 10 + 64 + 14 + 52 + 20); }
    float WeatherExtraH(int hours) { return (hours >= 3 ? Px(76 + 10) : 0.0f) + Px(52 + 16); }
    ImU32 SkyAccent(Weather::Sky sky) { // маленький цветной акцент плитки — по небу (точка перед словами)
        using Weather::Sky;
        const bool lt = Theme::Light();
        switch (sky) {
        case Sky::Clear: return lt ? IM_COL32(196, 120, 10, 255) : IM_COL32(252, 196, 92, 255);
        case Sky::PartlyCloudy: case Sky::Cloudy: case Sky::Fog: return lt ? IM_COL32(90, 100, 120, 255) : IM_COL32(176, 186, 204, 255);
        case Sky::Snow: return lt ? IM_COL32(60, 120, 190, 255) : IM_COL32(190, 226, 255, 255);
        case Sky::Thunder: return lt ? IM_COL32(150, 90, 210, 255) : IM_COL32(200, 170, 255, 255);
        default: return lt ? IM_COL32(20, 120, 190, 255) : IM_COL32(125, 211, 252, 255);
        }
    }

    // Город и состояние с цветной точкой; крупная температура, рядом «ощущается» и мин/макс; пять дней подплитками.
    // Под мышью плитка плавно растёт: часы и ветер / влажность / осадки.
    void WeatherTile(ImDrawList* dl, const Weather::Today& w, ImVec2 a, float width, float maxBottom, float dt, float alpha) {
        const float baseH = WeatherBaseH();
        const int hours = std::min<int>(5, static_cast<int>(w.next.size()));
        const float extra = a.y + baseH + WeatherExtraH(hours) <= maxBottom ? WeatherExtraH(hours) : 0.0f; // не наезжать на поле ввода
        const bool canOpen = extra > 0;
        const ImVec2 bOpen(a.x + width, a.y + baseH + extra);
        const bool hover = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                           ImGui::IsMouseHoveringRect(a, g_weatherOpen > 0.5f && canOpen ? bOpen : ImVec2(a.x + width, a.y + baseH));
        Theme::Motion::To(g_weatherOpen, hover && canOpen ? 1.0f : 0.0f, dt, Theme::Motion::kNormal);
        const float e = g_weatherOpen * g_weatherOpen * (3 - 2 * g_weatherOpen);
        const ImVec2 b(a.x + width, std::round(a.y + baseH + extra * e));
        const int v0 = dl->VtxBuffer.Size;
        {
            static Glow s_glow;
            const Theme::Color sky = SkyColor(w.sky, w.night);
            const Theme::Color sun = w.night ? sky : Theme::Color{ 252, 196, 92 };
            const Theme::Color sides[4] = { sky, w.sky == Weather::Sky::Clear || w.sky == Weather::Sky::PartlyCloudy ? sun : sky, sky, sky.Mix(Theme::Color{ 0, 0, 0 }, 0.2f) };
            GlowStep(s_glow, sides, 0.45f, dt);
            Ambilight(dl, a, b, s_glow, alpha);
            TileBg(dl, a, b, e, sky.WithAlpha(Theme::Light() ? 0.22f : 0.42f));
        }
        const float pad = Px(20), x0 = a.x + pad, x1 = b.x - pad, inner = x1 - x0;
        char buf[96];

        // шапка: город · ● состояние
        float y = a.y + pad;
        const std::string city = w.city.empty() ? std::string(Lang::Tr("Погода")) : w.city;
        const ImU32 dot = SkyAccent(w.sky);
        const float dw = std::min(inner * 0.6f, TextW(Theme::ui, Px(13), w.description.c_str()));
        const std::string desc = FitSize(Theme::ui, Px(13), w.description, dw);
        TextR(dl, Theme::ui, Px(13), x1, y + Px(1), dot, desc.c_str());
        const float dotX = x1 - TextW(Theme::ui, Px(13), desc.c_str()) - Px(8);
        dl->AddCircleFilled(ImVec2(dotX, y + Px(9)), Px(3), dot, 12);
        TextAt(dl, Theme::num, Px(14), x0, y, Theme::kInk, FitSize(Theme::num, Px(14), city, dotX - x0 - Px(14)).c_str());
        y += Px(18 + 10);

        // температура крупно, справа — «ощущается» и мин/макс
        snprintf(buf, sizeof(buf), "%+d°", static_cast<int>(std::lround(w.temperature)));
        const float ts = Px(60);
        TextAt(dl, Theme::num, ts, x0 - Px(2), y - Px(6), Theme::kInk, buf);
        const float dx = x0 + TextW(Theme::num, ts, buf) + Px(14);
        snprintf(buf, sizeof(buf), "%s %+d°", Lang::Tr("ощущается"), static_cast<int>(std::lround(w.feelsLike)));
        TextAt(dl, Theme::ui, Px(14), dx, y + Px(14), Sec(), FitSize(Theme::ui, Px(14), buf, x1 - dx).c_str());
        snprintf(buf, sizeof(buf), "%s %+d° · %s %+d°", Lang::Tr("мин"), static_cast<int>(std::lround(w.low)), Lang::Tr("макс"), static_cast<int>(std::lround(w.high)));
        TextAt(dl, Theme::ui, Px(14), dx, y + Px(34), Sec(), FitSize(Theme::ui, Px(14), buf, x1 - dx).c_str());
        y += Px(64 + 14);

        // пять дней: день и дневная температура
        {
            const int days = std::min<int>(5, static_cast<int>(w.week.size()));
            if (days > 0) {
                const float gap = Px(6), cw = (inner - gap * (days - 1)) / days, ch = Px(52);
                for (int k = 0; k < days; ++k) {
                    const auto& d = w.week[k];
                    const float cx = std::round(x0 + k * (cw + gap)), mid = cx + cw * 0.5f;
                    SubTile(dl, ImVec2(cx, y), ImVec2(cx + cw, y + ch), k == 0);
                    TextC(dl, Theme::ui, Px(13), mid, y + Px(7), k == 0 ? Theme::kInk : Sec(), k == 0 ? Lang::Tr("Сег") : ShortDay(d.weekday));
                    snprintf(buf, sizeof(buf), "%+d°", static_cast<int>(std::lround(d.high)));
                    TextC(dl, Theme::num, Px(15), mid, y + Px(26), Theme::kInk, buf);
                }
            }
            y += Px(52 + 20);
        }

        // раскрыто: часы и подробности
        if (e > 0.01f && canOpen) {
            const int v1 = dl->VtxBuffer.Size;
            dl->PushClipRect(a, b, true);
            y -= Px(10);
            if (hours >= 3) {
                const float gap = Px(6), cw = (inner - gap * (hours - 1)) / hours, ch = Px(76);
                for (int k = 0; k < hours; ++k) {
                    const auto& h = w.next[k];
                    const float cx = std::round(x0 + k * (cw + gap)), mid = cx + cw * 0.5f;
                    SubTile(dl, ImVec2(cx, y), ImVec2(cx + cw, y + ch), k == 0);
                    if (k == 0) snprintf(buf, sizeof(buf), "%s", Lang::Tr("Сейчас"));
                    else snprintf(buf, sizeof(buf), "%02d:00", h.hour);
                    TextC(dl, Theme::ui, Px(13), mid, y + Px(8), k == 0 ? Theme::kInk : Sec(), buf);
                    SkyLine(dl, h.sky, h.night, ImVec2(mid, y + Px(38)), Px(20), Theme::kInk);
                    snprintf(buf, sizeof(buf), "%+d°", static_cast<int>(std::lround(h.temperature)));
                    TextC(dl, Theme::num, Px(14), mid, y + Px(52), Theme::kInk, buf);
                }
                y += ch + Px(10);
            }
            {
                const float gap = Px(6), cw = (inner - gap * 2) / 3, ch = Px(52);
                char v[3][32];
                snprintf(v[0], sizeof(v[0]), "%d %s", static_cast<int>(std::lround(w.wind / 3.6f)), Lang::Tr("м/с"));
                snprintf(v[1], sizeof(v[1]), "%d %%", w.humidity);
                snprintf(v[2], sizeof(v[2]), "%.1f %s", w.rainToday, Lang::Tr("мм"));
                Comma(v[2]);
                const char* labels[3] = { Lang::Tr("ветер"), Lang::Tr("влажность"), Lang::Tr("осадки") };
                for (int k = 0; k < 3; ++k) {
                    const float cx = std::round(x0 + k * (cw + gap));
                    SubTile(dl, ImVec2(cx, y), ImVec2(cx + cw, y + ch));
                    TextAt(dl, Theme::ui, Px(13), cx + Px(12), y + Px(7), Sec(), FitSize(Theme::ui, Px(13), labels[k], cw - Px(16)).c_str());
                    TextAt(dl, Theme::num, Px(15), cx + Px(12), y + Px(26), Theme::kInk, FitSize(Theme::num, Px(15), v[k], cw - Px(16)).c_str());
                }
            }
            dl->PopClipRect();
            FadeFrom(dl, v1, std::clamp((e - 0.35f) / 0.65f, 0.0f, 1.0f)); // содержимое проявляется, когда плитка почти выросла
        }
        FadeFrom(dl, v0, alpha);
        g_compactRects.push_back(ImVec4(a.x, a.y, b.x, b.y));
    }

    // ================================================================ медиа
    // Обложка (из Windows; нет — тихая плитка с нотой), название, исполнитель, приложение; справа — назад / пауза / вперёд.
    // Ниже — визуализатор во всю ширину по настоящему звуку (выше там, где громче), под ним время и тонкая полоска трека.
    void* g_coverTex = nullptr;
    unsigned g_coverGen = ~0u;
    float MediaH() { return Px(16 + 64 + 16 + 40 + 12 + 16 + 16); }

    Theme::Color g_coverEdge[4] = {}; // левая, верхняя, правая, нижняя полоса обложки
    bool g_hasEdges = false;
    void UpdateCover() {
        if (MediaNow::CoverGeneration() == g_coverGen) return;
        std::vector<unsigned char> px;
        int size = 0;
        const bool has = MediaNow::Cover(px, size, g_coverGen);
        if (g_coverTex) { static_cast<IUnknown*>(g_coverTex)->Release(); g_coverTex = nullptr; }
        g_hasEdges = false;
        if (has && size > 0) {
            g_coverTex = Graphics::CreateTexture(px.data(), size, size);
            const int band = std::max(1, size / 6);
            for (int side = 0; side < 4; ++side) {
                double sum[3] = { 0, 0, 0 }, wsum = 0;
                for (int y = 0; y < size; y += 2)
                    for (int x = 0; x < size; x += 2) {
                        const bool in = side == 0 ? x < band : side == 1 ? y < band : side == 2 ? x >= size - band : y >= size - band;
                        if (!in) continue;
                        const unsigned char* q = &px[(static_cast<size_t>(y) * size + x) * 4];
                        const float bb = q[0] / 255.0f, gg = q[1] / 255.0f, rr = q[2] / 255.0f;
                        const float mx = std::max({ rr, gg, bb }), mn = std::min({ rr, gg, bb });
                        const float w = 0.1f + (mx > 0 ? (mx - mn) / mx : 0) * mx; // насыщенные и светлые — главнее
                        sum[0] += rr * w; sum[1] += gg * w; sum[2] += bb * w; wsum += w;
                    }
                float c[3] = { static_cast<float>(sum[0] / wsum), static_cast<float>(sum[1] / wsum), static_cast<float>(sum[2] / wsum) };
                const float mx = std::max({ c[0], c[1], c[2], 1e-3f });
                for (float& v : c) v = v / mx * 0.85f; // свет — всегда яркий, цвет — от обложки
                g_coverEdge[side] = Theme::Color{ c[0] * 255, c[1] * 255, c[2] * 255 };
            }
            g_hasEdges = true;
        }
    }

    bool IconButton(const char* id, ImVec2 c, float r) { // невидимая круглая кнопка; true — нажали
        ImGui::SetCursorScreenPos(ImVec2(c.x - r, c.y - r));
        const bool pressed = ImGui::InvisibleButton(id, ImVec2(r * 2, r * 2));
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        return pressed;
    }
    void SkipIcon(ImDrawList* dl, ImVec2 c, float s, bool next, ImU32 col) {
        const float h = s * 0.5f, d = next ? 1.0f : -1.0f;
        dl->AddTriangleFilled(ImVec2(c.x - d * h * 0.7f, c.y - h), ImVec2(c.x - d * h * 0.7f, c.y + h), ImVec2(c.x + d * h * 0.55f, c.y), col);
        const float bx = c.x + d * h * 0.75f;
        dl->AddRectFilled(ImVec2(bx - Px(1), c.y - h), ImVec2(bx + Px(1), c.y + h), col, Px(1));
    }

    void MediaTile(ImDrawList* dl, const MediaNow::Track& t, ImVec2 a, float width, float& hoverAnim, float dt, float alpha) {
        const float h = MediaH();
        const ImVec2 b(a.x + width, a.y + h);
        const bool hover = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        Theme::Motion::To(hoverAnim, hover ? 1.0f : 0.0f, dt, Theme::Motion::kFast);
        const int v0 = dl->VtxBuffer.Size;
        UpdateCover();
        // цвет трека: главный цвет обложки; тихий и медленный трек — темнее и холоднее, бодрый — ярче (энергия — за ~6 с)
        static float s_energy = 0.5f, s_tintOn = 0, s_beat = 0;
        static Glow s_glow;
        float tint[3];
        const bool hasTint = MediaNow::CoverTint(tint);
        Theme::Motion::To(s_tintOn, hasTint ? 1.0f : 0.0f, dt, Theme::Motion::kLarge);
        ImU32 tileTint = 0;
        {
            const Theme::Color acc0 = Theme::Accent();
            const Theme::Color cover = hasTint ? Theme::Color{ tint[0], tint[1], tint[2] } : acc0;
            const Theme::Color mood = cover.Mix(Theme::Color{ 40, 52, 78 }, (1.0f - s_energy) * 0.4f); // тихий трек — темнее и холоднее
            tileTint = mood.WithAlpha((0.30f + 0.18f * s_energy) * (0.5f + 0.5f * s_tintOn) * (Theme::Light() ? 0.5f : 1.0f));
            Theme::Color sides[4];
            for (int i = 0; i < 4; ++i) sides[i] = g_hasEdges ? g_coverEdge[i] : cover;
            // свет: играет — ярче и чуть «дышит» от баса; пауза — тихо
            GlowStep(s_glow, sides, t.playing ? 0.55f + 0.45f * s_beat : 0.3f, dt);
            Ambilight(dl, a, b, s_glow, alpha);
        }
        TileBg(dl, a, b, hoverAnim, tileTint);
        const float pad = Px(16), x0 = a.x + pad, x1 = b.x - pad;

        // обложка
        const float cs = Px(64);
        const ImVec2 c0(x0, a.y + pad), c1(x0 + cs, a.y + pad + cs);
        if (g_coverTex) dl->AddImageRounded(reinterpret_cast<ImTextureID>(g_coverTex), c0, c1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, Px(12));
        else {
            dl->AddRectFilled(c0, c1, SubFill(), Px(12));
            Glyphs::Draw(dl, Glyphs::Id::Music, ImVec2(x0 + cs * 0.5f, a.y + pad + cs * 0.5f), Px(24), Sec(), TileUnder());
        }

        // управление: назад, пауза/играть (светлый круг), вперёд
        const float br = Px(18), cy = a.y + pad + cs * 0.5f;
        const ImVec2 nextC(x1 - Px(12), cy), playC(nextC.x - Px(40), cy), prevC(playC.x - Px(40), cy);
        const float ctrlL = prevC.x - Px(16);
        auto hot = [&](ImVec2 c, float r) { return ImGui::IsMouseHoveringRect(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r)); };
        const Theme::Color acc = Theme::Accent();
        const bool lt = Theme::Light();
        const float sr = Px(16);
        for (const ImVec2 c : { prevC, nextC }) dl->AddCircleFilled(c, sr, lt ? IM_COL32(20, 20, 30, hot(c, sr) ? 34 : 18) : IM_COL32(255, 255, 255, hot(c, sr) ? 44 : 26), 32); // полупрозрачные кружки
        SkipIcon(dl, prevC, Px(11), false, Theme::kInk | IM_COL32_A_MASK);
        SkipIcon(dl, nextC, Px(11), true, Theme::kInk | IM_COL32_A_MASK);
        if (hot(playC, br)) dl->AddCircleFilled(playC, br + Px(3), lt ? IM_COL32(20, 20, 30, 30) : IM_COL32(255, 255, 255, 40), 40);
        dl->AddCircleFilled(playC, br, lt ? IM_COL32(30, 31, 36, 255) : IM_COL32(250, 249, 252, 255), 40); // главная — светлый круг
        const ImU32 onInk = lt ? IM_COL32(255, 255, 255, 255) : (hasTint ? Theme::Color{ tint[0], tint[1], tint[2] }.Mix(Theme::Color{ 0, 0, 0 }, 0.55f).WithAlpha(1.0f) : IM_COL32(22, 18, 36, 255));
        if (t.playing) {
            dl->AddRectFilled(ImVec2(playC.x - Px(5), cy - Px(6)), ImVec2(playC.x - Px(1.5f), cy + Px(6)), onInk, Px(1));
            dl->AddRectFilled(ImVec2(playC.x + Px(1.5f), cy - Px(6)), ImVec2(playC.x + Px(5), cy + Px(6)), onInk, Px(1));
        } else {
            dl->AddTriangleFilled(ImVec2(playC.x - Px(4), cy - Px(7)), ImVec2(playC.x - Px(4), cy + Px(7)), ImVec2(playC.x + Px(7), cy), onInk);
        }
        if (IconButton("##mPrev", prevC, br)) MediaNow::Control(MediaNow::Action::Previous);
        if (IconButton("##mPlay", playC, br)) MediaNow::Control(MediaNow::Action::PlayPause);
        if (IconButton("##mNext", nextC, br)) MediaNow::Control(MediaNow::Action::Next);

        // название, исполнитель, приложение
        const float tx = x0 + cs + Px(16), tw = ctrlL - tx;
        TextAt(dl, Theme::num, Px(16), tx, a.y + pad + Px(6), Theme::kInk, FitSize(Theme::num, Px(16), t.title, tw).c_str());
        TextAt(dl, Theme::ui, Px(14), tx, a.y + pad + Px(28), Sec(), FitSize(Theme::ui, Px(14), t.artist.empty() ? t.app : t.artist, tw).c_str());
        if (!t.artist.empty() && !t.app.empty()) TextAt(dl, Theme::ui, Px(13), tx, a.y + pad + Px(46), Ter(), FitSize(Theme::ui, Px(13), t.app, tw).c_str());

        // визуализатор: столбики от нижней линии, высота — громкость полосы; цвет один — акцент, тише там, где тише
        double pos = t.position;
        if (t.playing && t.sampledAt) pos += (GetTickCount64() - t.sampledAt) / 1000.0 * t.rate;
        const float progress = t.duration > 1 ? static_cast<float>(std::clamp(pos / t.duration, 0.0, 1.0)) : -1.0f;
        const float vTop = a.y + pad + cs + Px(16), vH = Px(40), baseY = vTop + vH;
        const float barW = Px(3), step = Px(5);
        const int n = std::clamp(static_cast<int>((x1 - x0 + step - barW) / step), 8, 64);
        const float used = (n - 1) * step + barW, vx0 = std::round(x0 + (x1 - x0 - used) * 0.5f);
        float live[64] = {};
        AudioBands::Want(t.playing);
        const bool heard = t.playing && AudioBands::Spectrum(live, n, dt);
        float lv[TrackWave::kSlots];
        TrackWave::Levels(t, lv);
        const float time = static_cast<float>(ImGui::GetTime());
        // acc — тот же акцент, что у кнопок выше
        if (heard) {
            float mean = 0, bass = 0;
            for (int i = 0; i < n; ++i) mean += live[i];
            for (int i = 0; i < std::min(n, 6); ++i) bass += live[i];
            s_energy += (std::clamp(mean / n * 1.8f, 0.0f, 1.0f) - s_energy) * (1.0f - std::exp(-dt / 6.0f));
            const float target = std::clamp(bass / std::min(n, 6), 0.0f, 1.0f);
            s_beat += (target - s_beat) * (1.0f - std::exp(-dt * (target > s_beat ? 10.0f : 2.5f)));
        } else s_beat *= std::exp(-dt * 2.0f);
        for (int i = 0; i < n; ++i) {
            const float u = (i + 0.5f) / n;
            float target;
            if (heard) target = 0.06f + 0.94f * live[i];
            else if (t.playing) { // звука не слышно (другое устройство вывода): по запомненной громкости трека и тихое дыхание
                const float mem = lv[std::min(TrackWave::kSlots - 1, static_cast<int>(u * TrackWave::kSlots))];
                const float breathe = 0.5f + 0.5f * std::sin(time * 2.2f + i * 0.55f);
                target = mem >= 0 ? 0.1f + 0.5f * mem * (0.85f + 0.15f * breathe) : 0.08f + 0.1f * breathe;
            } else target = 0.06f;
            const float k = target > g_spectrum[i] ? 1.0f - std::exp(-dt * 24.0f) : 1.0f - std::exp(-dt * 7.0f); // быстро вверх, плавно вниз
            g_spectrum[i] += (target - g_spectrum[i]) * k;
            const float v = std::clamp(g_spectrum[i], 0.0f, 1.0f);
            const float bh = std::max(Px(3), vH * v), x = vx0 + i * step;
            const Theme::Color barC = hasTint ? Theme::Color{ tint[0], tint[1], tint[2] }.Mix(lt ? Theme::Color{ 0, 0, 0 } : Theme::Color{ 255, 255, 255 }, lt ? 0.25f : 0.45f) : acc;
            dl->AddRectFilled(ImVec2(x, baseY - bh), ImVec2(x + barW, baseY), barC.WithAlpha(0.38f + 0.62f * v), barW * 0.5f);
        }

        // время и полоска трека
        const float py = baseY + Px(12);
        if (t.duration > 1) {
            char p0[16], p1[16];
            const int s0 = static_cast<int>(pos), s1 = static_cast<int>(t.duration);
            snprintf(p0, sizeof(p0), "%d:%02d", s0 / 60, s0 % 60);
            snprintf(p1, sizeof(p1), "%d:%02d", s1 / 60, s1 % 60);
            const float w0 = TextW(Theme::num, Px(13), "00:00");
            TextAt(dl, Theme::ui, Px(13), x0, py, Sec(), p0);
            TextR(dl, Theme::ui, Px(13), x1, py, Sec(), p1);
            const float lx0 = x0 + w0 + Px(12), lx1 = x1 - w0 - Px(12), ly = py + Px(8);
            dl->AddRectFilled(ImVec2(lx0, ly - Px(1.5f)), ImVec2(lx1, ly + Px(1.5f)), Track(), Px(1.5f));
            dl->AddRectFilled(ImVec2(lx0, ly - Px(1.5f)), ImVec2(lx0 + (lx1 - lx0) * progress, ly + Px(1.5f)), Theme::kInk | IM_COL32_A_MASK, Px(1.5f));
            dl->AddCircleFilled(ImVec2(lx0 + (lx1 - lx0) * progress, ly), Px(5), Theme::kInk | IM_COL32_A_MASK, 16); // ручка
            ImGui::SetCursorScreenPos(ImVec2(vx0, vTop)); // перемотка — щелчком по волне или полоске
            if (ImGui::InvisibleButton("##tileSeek", ImVec2(x1 - vx0, py + Px(16) - vTop))) {
                const float mx = ImGui::GetIO().MousePos.x;
                const bool onLine = ImGui::GetIO().MousePos.y > baseY + Px(4);
                const float from = onLine ? lx0 : vx0, to = onLine ? lx1 : vx0 + used;
                MediaNow::SeekTo(t.duration * std::clamp((mx - from) / std::max(1.0f, to - from), 0.0f, 1.0f));
            }
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        } else {
            TextAt(dl, Theme::ui, Px(13), x0, py, Ter(), Lang::Tr(t.playing ? "Сейчас играет" : "На паузе"));
        }
        FadeFrom(dl, v0, alpha);
        g_compactRects.push_back(ImVec4(a.x, a.y, b.x, b.y));
    }

    float RatesTileW() { return Px(296); }
    float RatesTileH() { return Px(16 + 28 + 12 + 36 + 12 + 72 + 8 + 16 + 16); }
    float Margin() { return Px(24); }

    // ================================================================ курс
    // Пара со значком, крупное значение, изменение за период пилюлей, переключатель 7 д / 30 д, плавная кривая с заливкой, даты.
    std::string ShortDateAgo(int daysAgo) {
        const std::time_t at = std::time(nullptr) - static_cast<std::time_t>(daysAgo) * 86400;
        std::tm t{};
        localtime_s(&t, &at);
        static const char* kMon[] = { "янв.", "февр.", "марта", "апр.", "мая", "июня", "июля", "авг.", "сент.", "окт.", "нояб.", "дек." };
        char buf[32];
        snprintf(buf, sizeof(buf), "%d %s", t.tm_mday, Lang::Tr(kMon[std::clamp(t.tm_mon, 0, 11)]));
        return buf;
    }

    void RatesTile(ImDrawList* dl, const Rates::Item& it, const std::string& base, ImVec2 a, float width, float h, float& hoverAnim, float dt, float alpha) {
        if (g_ratePeriod < 0) g_ratePeriod = Config::Value("widgets", "rate_period", "30") == "7" ? 0 : 1;
        const ImVec2 b(a.x + width, a.y + h);
        const bool hover = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        Theme::Motion::To(hoverAnim, hover ? 1.0f : 0.0f, dt, Theme::Motion::kFast);
        const int v0 = dl->VtxBuffer.Size;
        double trend = 0;
        if (it.history.size() >= 2 && it.history.front() > 0) trend = it.value - it.history.front();
        const Theme::Color mood = trend > 0 ? Theme::Color{ 52, 178, 120 } : trend < 0 ? Theme::Color{ 214, 76, 96 } : Theme::Accent();
        {
            static Glow s_glow;
            const Theme::Color sides[4] = { mood, mood, mood, mood };
            GlowStep(s_glow, sides, 0.35f, dt);
            Ambilight(dl, a, b, s_glow, alpha);
        }
        TileBg(dl, a, b, hoverAnim, mood.WithAlpha(Theme::Light() ? 0.16f : 0.30f));
        const float pad = Px(16), x0 = a.x + pad, x1 = b.x - pad, inner = x1 - x0;
        float y = a.y + pad;

        // шапка: значок в кружке и пара; справа — переключатель периода
        Glyphs::Badge(dl, Glyphs::Id::Refresh, Glyphs::Tone::Tea, ImVec2(x0 + Px(14), y + Px(14)), Px(28), TileUnder());
        const std::string pair = it.code + " / " + base;
        TextAt(dl, Theme::num, Px(15), x0 + Px(38), y + Px(5), Theme::kInk, pair.c_str());
        {
            const char* labels[2] = { Lang::Tr("7 д"), Lang::Tr("30 д") };
            float rx = x1;
            for (int i = 1; i >= 0; --i) {
                const float w = TextW(Theme::num, Px(13), labels[i]) + Px(16);
                const ImVec2 p0(rx - w, y + Px(2)), p1(rx, y + Px(26));
                const bool on = g_ratePeriod == i;
                const bool hot = ImGui::IsMouseHoveringRect(p0, p1);
                if (on) dl->AddRectFilled(p0, p1, Theme::Accent().WithAlpha(Theme::Light() ? 0.16f : 0.24f), Px(12));
                else if (hot) dl->AddRectFilled(p0, p1, Theme::Overlay(Theme::Light() ? 10 : 14), Px(12));
                TextC(dl, Theme::ui, Px(13), (p0.x + p1.x) * 0.5f, y + Px(7), on ? Theme::kInk : Sec(), labels[i]);
                ImGui::SetCursorScreenPos(p0);
                ImGui::PushID(i);
                if (ImGui::InvisibleButton("##ratePeriod", ImVec2(p1.x - p0.x, p1.y - p0.y)) && g_ratePeriod != i) {
                    g_ratePeriod = i;
                    Config::SetValue("widgets", "rate_period", i == 0 ? "7" : "30");
                }
                ImGui::PopID();
                if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                rx -= w + Px(4);
            }
        }
        y += Px(28 + 12);

        // точки за выбранный период (история — равномерно за 30 дней)
        std::vector<double> hist;
        const int total = static_cast<int>(it.history.size());
        if (total >= 2) {
            const int take = g_ratePeriod == 0 ? std::max(2, static_cast<int>(std::lround(total * 7.0 / 30.0)) + 1) : total;
            hist.assign(it.history.end() - std::min(take, total), it.history.end());
        }
        double change = 0;
        if (hist.size() >= 2 && hist.front() > 0) change = (it.value - hist.front()) / hist.front() * 100.0;
        else if (it.value > 0 && it.change != 0) change = it.change / (it.value - it.change) * 100.0;

        // значение и изменение
        const std::string value = Money(it.value);
        TextAt(dl, Theme::num, Px(32), x0, y, Theme::kInk, value.c_str());
        if (change != 0) {
            char c[24];
            snprintf(c, sizeof(c), "%s %.2f%%", change > 0 ? "▲" : "▼", std::fabs(change));
            Comma(c);
            const float cw = TextW(Theme::num, Px(13), c) + Px(20);
            const float px = x0 + TextW(Theme::num, Px(32), value.c_str()) + Px(12), pyc = y + Px(18);
            if (px + cw <= x1) {
                const ImU32 col = change > 0 ? UpColor() : DownColor();
                dl->AddRectFilled(ImVec2(px, pyc - Px(12)), ImVec2(px + cw, pyc + Px(12)), Fade(col, Theme::Light() ? 0.12f : 0.16f), Px(12));
                TextAt(dl, Theme::num, Px(13), px + Px(10), pyc - Px(8), col, c);
            }
        }
        y += Px(36 + 12);

        // график
        const float gy0 = y, gy1 = y + Px(72);
        if (hist.size() >= 2) {
            double lo = hist.front(), hi = lo;
            for (double v : hist) { lo = std::min(lo, v); hi = std::max(hi, v); }
            const double spanV = std::max(hi - lo, std::max(1e-9, hi * 0.0005)); // почти ровный курс — не раздуваем шум
            const int n = static_cast<int>(hist.size());
            std::vector<ImVec2> key(n);
            for (int i = 0; i < n; ++i)
                key[i] = ImVec2(x0 + inner * i / (n - 1), gy1 - Px(4) - static_cast<float>((hist[i] - lo) / spanV) * (gy1 - gy0 - Px(8)));
            // плавная кривая: Catmull-Rom по точкам
            std::vector<ImVec2> pts;
            pts.reserve(n * 8);
            for (int i = 0; i + 1 < n; ++i) {
                const ImVec2 p0 = key[std::max(0, i - 1)], p1 = key[i], p2 = key[i + 1], p3 = key[std::min(n - 1, i + 2)];
                for (int s = 0; s < 8; ++s) {
                    const float u = s / 8.0f, u2 = u * u, u3 = u2 * u;
                    auto cr = [&](float a0, float a1, float a2, float a3) { return 0.5f * (2 * a1 + (-a0 + a2) * u + (2 * a0 - 5 * a1 + 4 * a2 - a3) * u2 + (-a0 + 3 * a1 - 3 * a2 + a3) * u3); };
                    pts.push_back(ImVec2(cr(p0.x, p1.x, p2.x, p3.x), std::clamp(cr(p0.y, p1.y, p2.y, p3.y), gy0, gy1)));
                }
            }
            pts.push_back(key[n - 1]);
            const Theme::Color acc = Theme::Light() ? mood.Mix(Theme::Color{ 0, 0, 0 }, 0.15f) : mood.Mix(Theme::Color{ 255, 255, 255 }, 0.25f);
            AreaFill(dl, pts.data(), static_cast<int>(pts.size()), gy1, acc.WithAlpha(Theme::Light() ? 0.18f : 0.26f), acc.WithAlpha(0.0f));
            dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), acc.WithAlpha(1.0f), 0, Px(2));
            dl->AddCircleFilled(key[n - 1], Px(5), TileUnder(), 16);
            dl->AddCircleFilled(key[n - 1], Px(3.5f), acc.WithAlpha(1.0f), 16);
            y = gy1 + Px(8);
            TextAt(dl, Theme::ui, Px(13), x0, y, Ter(), ShortDateAgo(g_ratePeriod == 0 ? 7 : 30).c_str());
            TextR(dl, Theme::num, Px(13), x1, y, Ter(), ShortDateAgo(0).c_str());
        } else {
            TextAt(dl, Theme::ui, Px(13), x0, gy0 + Px(28), Ter(), Lang::Tr("истории курса пока нет"));
        }
        FadeFrom(dl, v0, alpha);
    }
    float g_ratesTileHover = 0, g_mediaTileHover = 0;
}

// ---------------------------------------------------------------- низ главной (его схема): курс — слева, уведомления — справа,
// нагрузка — короткой строкой по центру
namespace {
    std::string Ago(long long t) {
        const long long d = std::max<long long>(0, static_cast<long long>(std::time(nullptr)) - t);
        char b[32];
        if (d < 60) return Lang::Tr("сейчас");
        if (d < 3600) snprintf(b, sizeof(b), "%lld %s", d / 60, Lang::Tr("мин"));
        else if (d < 86400) snprintf(b, sizeof(b), "%lld %s", d / 3600, Lang::Tr("ч"));
        else snprintf(b, sizeof(b), "%lld %s", d / 86400, Lang::Tr("д"));
        return b;
    }
    Theme::Color AppColor(const std::string& app, bool own) { // свой цвет приложения — для значка и света вокруг плитки
        std::string l = app;
        for (char& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (own) return Theme::Accent();
        if (l.find("telegram") != std::string::npos) return Theme::Color{ 42, 171, 238 };
        if (l.find("discord") != std::string::npos) return Theme::Color{ 88, 101, 242 };
        if (l.find("whatsapp") != std::string::npos) return Theme::Color{ 37, 211, 102 };
        if (l.find("outlook") != std::string::npos || l.find("mail") != std::string::npos) return Theme::Color{ 0, 120, 212 };
        if (l.find("steam") != std::string::npos) return Theme::Color{ 60, 110, 170 };
        unsigned h = 2166136261u; // остальные — свой устойчивый оттенок по имени
        for (char c : app) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
        static const Theme::Color kSet[] = { { 236, 112, 99 }, { 245, 176, 65 }, { 88, 214, 141 }, { 93, 173, 226 }, { 175, 122, 197 }, { 72, 201, 176 } };
        return kSet[h % 6];
    }
    constexpr int kNotes = 3;
    float NotifH(int rows) { return Px(16 + 24 + 4) + Px(52) * rows + Px(10); }

    void NotifTile(ImDrawList* dl, const std::vector<Notifications::Item>& items, ImVec2 a, float width, float dt, float alpha) {
        const int rows = std::min<int>(kNotes, static_cast<int>(items.size()));
        const float h = NotifH(std::max(1, rows));
        const ImVec2 b(a.x + width, a.y + h);
        const int v0 = dl->VtxBuffer.Size;
        static Glow s_glow;
        static float s_hover = 0;
        const bool hover = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        Theme::Motion::To(s_hover, hover ? 1.0f : 0.0f, dt, Theme::Motion::kFast);
        const Theme::Color main = rows ? AppColor(items[0].app, items[0].own) : Theme::Accent();
        {
            const Theme::Color second = rows > 1 ? AppColor(items[1].app, items[1].own) : main;
            const Theme::Color sides[4] = { main, main, second, second };
            const bool fresh = rows && std::time(nullptr) - items[0].time < 120; // свежее — свет ярче
            GlowStep(s_glow, sides, fresh ? 0.6f : 0.3f, dt);
            Ambilight(dl, a, b, s_glow, alpha);
        }
        TileBg(dl, a, b, s_hover, main.WithAlpha(Theme::Light() ? 0.14f : 0.26f));
        const float pad = Px(16), x0 = a.x + pad, x1 = b.x - pad;
        float y = a.y + pad;
        TextAt(dl, Theme::num, Px(14), x0, y, Theme::kInk, Lang::Tr("Уведомления"));
        if (rows) {
            char c[24];
            snprintf(c, sizeof(c), "%d", static_cast<int>(items.size() > 99 ? 99 : items.size()));
            const float cw = TextW(Theme::num, Px(12), c) + Px(16);
            dl->AddRectFilled(ImVec2(x1 - cw, y - Px(1)), ImVec2(x1, y + Px(19)), Theme::Light() ? IM_COL32(20, 20, 30, 18) : IM_COL32(255, 255, 255, 26), Px(10));
            TextC(dl, Theme::num, Px(12), x1 - cw * 0.5f, y + Px(2), Theme::kInk, c);
        }
        y += Px(24 + 4);
        if (!rows) {
            TextAt(dl, Theme::ui, Px(13), x0, y + Px(12), Sec(), Lang::Tr("Пока тихо"));
        }
        for (int i = 0; i < rows; ++i) {
            const auto& it = items[i];
            const float ry = y + Px(52) * i;
            if (i) dl->AddLine(ImVec2(x0 + Px(44), ry), ImVec2(x1, ry), Theme::Light() ? IM_COL32(20, 20, 30, 20) : IM_COL32(255, 255, 255, 18), Px(1));
            // значок приложения: скруглённый квадрат его цвета и первая буква
            const Theme::Color ac = AppColor(it.app, it.own);
            const ImVec2 i0(x0, ry + Px(10)), i1(x0 + Px(32), ry + Px(42));
            dl->AddRectFilled(i0, i1, ac.WithAlpha(1.0f), Px(10));
            std::wstring wl = Text::ToWide(it.app.empty() ? std::string("?") : it.app);
            const std::string letter = Text::ToUtf8(std::wstring(1, static_cast<wchar_t>(::towupper(wl[0]))));
            TextC(dl, Theme::num, Px(15), x0 + Px(16), ry + Px(16), IM_COL32(255, 255, 255, 255), letter.c_str());
            const float tx = x0 + Px(44);
            const std::string when = Ago(it.time);
            const float ww = TextW(Theme::ui, Px(12), when.c_str());
            const std::string head = it.title.empty() ? it.app : it.title;
            TextAt(dl, Theme::num, Px(13), tx, ry + Px(9), Theme::kInk, FitSize(Theme::num, Px(13), head, x1 - tx - ww - Px(8)).c_str());
            TextR(dl, Theme::ui, Px(12), x1, ry + Px(10), Ter(), when.c_str());
            const std::string body = it.body.empty() ? it.app : it.body;
            TextAt(dl, Theme::ui, Px(13), tx, ry + Px(27), Sec(), FitSize(Theme::ui, Px(13), body, x1 - tx).c_str());
        }
        FadeFrom(dl, v0, alpha);
    }
    float g_loadWHeld = 0;
}

void HomeWidgets::DrawBottomRow(ImDrawList* dl, float minTop, float dt, float appear) {
    g_bottomRects.clear();
    if (!Visible()) return;
    const float alpha = std::clamp(appear, 0.0f, 1.0f);
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const float bottom = screen.y - Margin();
    const float lift = (1.0f - alpha) * Px(10);
    float leftEnd = Margin(), rightStart = screen.x - Margin();

    // курс — слева снизу
    if (Rates::Enabled()) {
        const auto r = Rates::Snapshot();
        if (r.ready && !r.items.empty() && bottom - RatesTileH() >= minTop) {
            const ImVec2 a(Margin(), std::round(bottom - RatesTileH() + lift));
            RatesTile(dl, r.items.front(), r.base, a, RatesTileW(), RatesTileH(), g_ratesTileHover, dt, alpha);
            g_bottomRects.push_back(ImVec4(a.x, a.y, a.x + RatesTileW(), a.y + RatesTileH()));
            leftEnd = a.x + RatesTileW();
        }
    }
    // уведомления — справа снизу
    if (Config::Value("widgets", "notify", "1") == "1") {
        const auto items = Notifications::Latest(20);
        const float nw = Px(340), nh = NotifH(std::max(1, std::min<int>(kNotes, static_cast<int>(items.size()))));
        if (bottom - nh >= minTop && screen.x - Margin() - nw > leftEnd + Px(24)) {
            const ImVec2 a(std::round(screen.x - Margin() - nw), std::round(bottom - nh + lift));
            NotifTile(dl, items, a, nw, dt, alpha);
            g_bottomRects.push_back(ImVec4(a.x, a.y, a.x + nw, a.y + nh));
            rightStart = a.x;
        }
    }
    // нагрузка — короткой строкой по центру, если между плитками есть место
    if (On("system", "1")) {
        const auto st = SystemMonitor::Snapshot();
        if (st.ready) {
            const float fs = Px(13), h = Px(36);
            struct P { std::string v; const char* l; };
            char b0[8], b1[8], b2[8];
            snprintf(b0, sizeof(b0), "%d%%", static_cast<int>(std::lround(st.cpu)));
            snprintf(b1, sizeof(b1), "%d%%", static_cast<int>(std::lround(st.ram)));
            snprintf(b2, sizeof(b2), "%d%%", static_cast<int>(std::lround(st.gpu)));
            std::vector<P> parts = { { b0, "ЦП" }, { b1, "ОЗУ" } };
            if (st.hasGpu) parts.push_back({ b2, "GPU" });
            float want = Px(32);
            for (size_t i = 0; i < parts.size(); ++i) want += TextW(Theme::num, fs, "100%") + Px(5) + TextW(Theme::ui, fs, Lang::Tr(parts[i].l)) + (i ? Px(29) : 0.0f);
            if (want > g_loadWHeld || want < g_loadWHeld - Px(40)) g_loadWHeld = want;
            const float w = g_loadWHeld;
            const ImVec2 a(std::round(screen.x * 0.5f - w * 0.5f), std::round(bottom - h + lift)), b(a.x + w, a.y + h);
            if (a.x > leftEnd + Px(16) && b.x < rightStart - Px(16) && a.y >= minTop) {
                const int v0 = dl->VtxBuffer.Size;
                const bool lt = Theme::Light();
                dl->AddRectFilled(a, b, lt ? IM_COL32(255, 255, 255, 200) : Theme::Background(0).Mix(Theme::Color{ 255, 255, 255 }, 0.05f).WithAlpha(0.8f), h * 0.5f);
                dl->AddRect(a, b, lt ? IM_COL32(20, 20, 30, 24) : IM_COL32(255, 255, 255, 24), h * 0.5f, 0, Px(1));
                float x = a.x + Px(16);
                const float ty = std::round(a.y + h * 0.5f - fs * 0.62f);
                for (size_t i = 0; i < parts.size(); ++i) {
                    if (i) { dl->AddLine(ImVec2(x + Px(7), a.y + Px(11)), ImVec2(x + Px(7), b.y - Px(11)), lt ? IM_COL32(20, 20, 30, 26) : IM_COL32(255, 255, 255, 30), Px(1)); x += Px(15); }
                    TextAt(dl, Theme::num, fs, x, ty, Theme::kInk, parts[i].v.c_str());
                    x += TextW(Theme::num, fs, "100%") + Px(5);
                    TextAt(dl, Theme::ui, fs, x - (TextW(Theme::num, fs, "100%") - TextW(Theme::num, fs, parts[i].v.c_str())), ty, Sec(), Lang::Tr(parts[i].l));
                    x += TextW(Theme::ui, fs, Lang::Tr(parts[i].l)) + Px(14);
                }
                FadeFrom(dl, v0, alpha);
                g_bottomRects.push_back(ImVec4(a.x, a.y, b.x, b.y));
            }
        }
    }
}

// ---------------------------------------------------------------- его пример (старая ZAVIRIA, «не копия, а примерно так»):
// слева — курсы, погода, заметки; справа — система, музыка, календарь. Карточки на подложке, в два столбца по краям.
namespace {
    float g_weatherCardHover = 0;
    float WeatherCardH() { return Px(kPad) * 2 + Px(26) + Px(52) + Px(70); }
    float WeatherColumnCard(ImDrawList* dl, ImVec2 pos, float alpha) {
        const auto w = Weather::Snapshot();
        if (!w.ready) return 0;
        const float width = Px(kWidth), h = WeatherCardH(), pad = Px(kPad);
        const float lift = Card(dl, pos, ImVec2(pos.x + width, pos.y + h), alpha, g_weatherCardHover);
        const float x0 = pos.x + pad, x1 = pos.x + width - pad;
        float y = pos.y + pad - lift;
        Widgets::Text(dl, Theme::semibold, ImVec2(x0, y), Fade(Theme::kInk, alpha), Lang::Tr("Погода"));
        if (!w.city.empty()) {
            const float cw = Widgets::TextSize(Theme::semibold, w.city.c_str()).x;
            Widgets::Text(dl, Theme::semibold, ImVec2(x1 - cw, y), Fade(Theme::kInkMuted, alpha), w.city.c_str());
        }
        y += Px(26);
        char buf[48];
        SkyLine(dl, w.sky, w.night, ImVec2(x0 + Px(18), y + Px(22)), Px(36), Fade(SkyAccent(w.sky), alpha));
        snprintf(buf, sizeof(buf), "%+d°", static_cast<int>(std::lround(w.temperature)));
        TextAt(dl, Theme::num, Px(34), x0 + Px(46), y + Px(2), Fade(Theme::kInk, alpha), buf);
        const float dx = x0 + Px(46) + TextW(Theme::num, Px(34), buf) + Px(12);
        TextAt(dl, Theme::ui, Px(13), dx, y + Px(8), Fade(Theme::kInkSoft, alpha), FitSize(Theme::ui, Px(13), w.description, x1 - dx).c_str());
        snprintf(buf, sizeof(buf), "%s %+d°", Lang::Tr("ощущается"), static_cast<int>(std::lround(w.feelsLike)));
        TextAt(dl, Theme::ui, Px(13), dx, y + Px(26), Fade(Theme::kInkMuted, alpha), FitSize(Theme::ui, Px(13), buf, x1 - dx).c_str());
        y += Px(52);
        const int n = std::min<int>(4, static_cast<int>(w.next.size()));
        const float cw = (x1 - x0) / std::max(1, n);
        for (int k = 0; k < n; ++k) {
            const auto& hh = w.next[k];
            const float mid = x0 + cw * (k + 0.5f);
            if (k == 0) dl->AddRectFilled(ImVec2(mid - cw * 0.5f + Px(2), y), ImVec2(mid + cw * 0.5f - Px(2), y + Px(64)), Fade(Theme::Overlay(Theme::Light() ? 12 : 16), alpha), Px(12));
            if (k == 0) snprintf(buf, sizeof(buf), "%s", Lang::Tr("сейчас"));
            else snprintf(buf, sizeof(buf), "%02d:00", hh.hour);
            TextC(dl, Theme::ui, Px(12), mid, y + Px(6), Fade(k == 0 ? Theme::kInk : Theme::kInkSoft, alpha), buf);
            SkyLine(dl, hh.sky, hh.night, ImVec2(mid, y + Px(32)), Px(18), Fade(Theme::kInk, alpha));
            snprintf(buf, sizeof(buf), "%+d°", static_cast<int>(std::lround(hh.temperature)));
            TextC(dl, Theme::num, Px(13), mid, y + Px(44), Fade(Theme::kInk, alpha), buf);
        }
        return h;
    }
}

void HomeWidgets::DrawColumns(ImDrawList* dl, float top, float bottom, float leftLimit, float rightLimit, float dt, float appear) {
    g_bottomRects.clear();
    if (!Visible()) return;
    if (Config::Value("widgets", "columns_v1", "0") != "1") { // один раз: в колонках по его примеру есть заметки и календарь
        Config::SetValue("widgets", "columns_v1", "1");
        Config::SetValue("widgets", "notes", "1");
        Config::SetValue("widgets", "calendar", "1");
    }
    const float ease = 1.0f - std::pow(1.0f - std::clamp(appear, 0.0f, 1.0f), 3.0f);
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const float width = Px(kWidth), gap = Px(12), edge = Margin();
    const auto column = [&](float x, bool right, auto&& fill) {
        float y = top;
        const float slide = (1.0f - ease) * Px(30) * (right ? 1.0f : -1.0f); // выезжают от краёв
        const auto card = [&](float h, auto draw) {
            if (h <= 0 || y + h > bottom) return;
            const ImVec2 at(x + slide, y);
            const float real = draw(at); // карточка сама знает свою высоту
            const float used = real > 0 ? real : h;
            g_bottomRects.push_back(ImVec4(at.x, at.y, at.x + width, at.y + used));
            y += used + gap;
        };
        fill(card);
    };
    if (edge + width <= leftLimit)
        column(edge, false, [&](auto& card) {
            if (Rates::Enabled()) card(RatesHeight(), [&](ImVec2 p) { return DrawRates(dl, p, ease); });
            if (Config::Get().weatherWidget) card(Weather::Snapshot().ready ? WeatherCardH() : 0.0f, [&](ImVec2 p) { return WeatherColumnCard(dl, p, ease); });
            if (On("notes", "1")) card(Px(kNotesH), [&](ImVec2 p) { DrawNotes(dl, p, ease); return Px(kNotesH); });
        });
    if (screen.x - edge - width >= rightLimit)
        column(screen.x - edge - width, true, [&](auto& card) {
            if (On("system", "1")) card(Px(150), [&](ImVec2 p) { return DrawSystem(dl, p, dt, ease); });
            if (On("media", "1") && MediaNow::Snapshot().present) card(Px(126), [&](ImVec2 p) { return DrawMedia(dl, p, dt, ease); });
            if (On("calendar", "1")) card(Px(kCalendarH), [&](ImVec2 p) { DrawCalendar(dl, p, ease); return Px(kCalendarH); });
        });
}

// ---------------------------------------------------------------- капсула (его схема 28.11): в ней — музыка и ⏮ ▶ ⏭, под ней — погода строкой
namespace {
    // название из браузера бывает целым заголовком вкладки: «Песня! смотреть онлайн бесплатно Сайт | Сайт» → «Песня!»
    std::string CleanTrackTitle(std::string t) {
        for (const char* sep : { " | ", " — ", " – ", " - YouTube", " — YouTube" }) {
            const size_t at = t.find(sep);
            if (at != std::string::npos && at > 0) t = t.substr(0, at);
        }
        std::wstring w = Text::ToWide(t), low = w;
        if (!low.empty()) CharLowerBuffW(&low[0], static_cast<DWORD>(low.size()));
        for (const wchar_t* junk : { L" смотреть", L" watch online", L" онлайн бесплатно", L" бесплатно" }) {
            const size_t at = low.find(junk);
            if (at != std::wstring::npos && at > 0) { w = w.substr(0, at); low = low.substr(0, at); }
        }
        return Text::Trim(Text::ToUtf8(w));
    }
    bool RoundIcon(const char* id, ImDrawList* dl, ImVec2 c, float size, Icon icon, bool filled) {
        ImGui::SetCursorScreenPos(ImVec2(c.x - size * 0.5f, c.y - size * 0.5f));
        const bool click = ImGui::InvisibleButton(id, ImVec2(size, size));
        const bool hov = ImGui::IsItemHovered();
        const ImU32 soft = Theme::Light() ? IM_COL32(20, 20, 40, 18) : IM_COL32(255, 255, 255, 18);
        if (filled || hov) dl->AddCircleFilled(c, size * 0.5f, filled ? Theme::kInk : soft, 24);
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        Widgets::DrawIcon(dl, icon, c, size * 0.38f, filled ? Theme::Background(0).WithAlpha(1.0f) : (hov ? Theme::kInk : Sec()));
        return click;
    }
}

bool HomeWidgets::CapsuleHasMedia() {
    if (!Visible() || !On("media", "1")) return false;
    const auto t = MediaNow::Snapshot();
    return t.present && !t.title.empty();
}

namespace {
    // что надеть — по «ощущается», с зонтом, если дождь (его просьба 28.11: эмодзи одежды)
    struct Outfit { const char* emoji; const char* text; };
    Outfit OutfitFor(float feels) {
        if (feels < -10) return { "\U0001F9E5\U0001F9E3\U0001F9E4", "пуховик, шапка, шарф и перчатки" };
        if (feels < 0) return { "\U0001F9E5\U0001F9E3", "зимняя куртка и шапка" };
        if (feels < 8) return { "\U0001F9E5", "тёплая куртка" };
        if (feels < 15) return { "\U0001F9E5", "лёгкая куртка или худи" };
        if (feels < 22) return { "\U0001F455", "кофта или футболка" };
        if (feels < 28) return { "\U0001F455", "футболка" };
        return { "\U0001FA73\U0001F9E2", "шорты, футболка и кепка" };
    }
    bool Wet(Weather::Sky s) { return s == Weather::Sky::Drizzle || s == Weather::Sky::Rain || s == Weather::Sky::Thunder; }
    float g_wxOpen = 0, g_wxLinger = 0;
}

// погода под капсулой (его схема 28.11): в покое — мини-строка «сейчас и на 3 часа вперёд + что надеть»,
// наведи — плавно раскрывается вниз и в стороны в карточку: сейчас крупно, по часам, по дням, совет по одежде
void HomeWidgets::DrawWeatherWidget(ImDrawList* dl, float centerX, float top, float fullW, float maxBottom, float dt) {
    const auto w = Weather::Snapshot();
    if (!Visible() || !Config::Get().weatherWidget || !w.ready) return;
    const float fs = Px(14), h0 = Px(78);                                   // в покое — блок 78 px (его просьба: видно, что это виджет)
    bool rainSoon = Wet(w.sky);
    for (size_t i = 0; i < w.next.size() && i < 4; ++i) rainSoon = rainSoon || w.next[i].rainChance >= 40 || Wet(w.next[i].sky);
    const Outfit outfit = OutfitFor(w.feelsLike);
    std::string wear = outfit.emoji;
    if (rainSoon) wear += "\u2602"; // ☂
    char buf[64];
    // ширина блока: слева сейчас (значок, градусы, словами), справа три часа столбиками и что надеть
    snprintf(buf, sizeof(buf), "%+d°", static_cast<int>(std::lround(w.temperature)));
    const std::string nowT = buf, desc = FitSize(Theme::ui, Px(13), w.description, Px(130));
    const int hours = std::min<int>(3, std::max<int>(0, static_cast<int>(w.next.size()) - 1));
    const float leftW = Px(44) + Px(12) + std::max(TextW(Theme::num, Px(26), nowT.c_str()), TextW(Theme::ui, Px(13), desc.c_str()));
    const float colW = Px(54), wearW = TextW(Theme::ui, Px(20), wear.c_str());
    const float miniW = Px(18) + leftW + Px(18) + hours * colW + Px(10) + wearW + Px(18);
    const float bigW = std::max(miniW, fullW), bigH = std::min(Px(300), std::max(h0, maxBottom - top));
    (void)fs;
    // наведение: держится, пока мышь над карточкой (в её текущем размере), и ещё 0,3 с
    const float e0 = g_wxOpen * g_wxOpen * (3.0f - 2.0f * g_wxOpen);
    const float curW = miniW + (bigW - miniW) * e0, curH = h0 + (bigH - h0) * e0;
    const ImVec2 ha(centerX - curW * 0.5f, top), hb(centerX + curW * 0.5f, top + curH);
    const bool hov = ImGui::IsMouseHoveringRect(ha, hb) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    g_wxLinger = hov ? 0.3f : g_wxLinger - dt;
    Theme::Motion::To(g_wxOpen, g_wxLinger > 0 && bigH > h0 + Px(40) ? 1.0f : 0.0f, dt, Theme::Motion::kNormal);
    const float e = g_wxOpen * g_wxOpen * (3.0f - 2.0f * g_wxOpen);
    const float W = miniW + (bigW - miniW) * e, H = h0 + (bigH - h0) * e;
    const ImVec2 a(std::round(centerX - W * 0.5f), std::round(top)), b(std::round(centerX + W * 0.5f), std::round(top + H));
    Theme::Glass(dl, a, b, Px(20), e * 0.3f);
    dl->PushClipRect(a, b, true);

    // блок в покое: гаснет в первой трети раскрытия
    const float miniA = std::clamp(1.0f - e * 3.0f, 0.0f, 1.0f);
    if (miniA > 0.01f) {
        const int v0 = dl->VtxBuffer.Size;
        const float x0 = std::round(centerX - miniW * 0.5f) + Px(18), cy = a.y + h0 * 0.5f;
        SkyLine(dl, w.sky, w.night, ImVec2(x0 + Px(22), cy), Px(40), Theme::kInk);
        const float tx = x0 + Px(44) + Px(12);
        TextAt(dl, Theme::num, Px(26), tx, cy - Px(24), Theme::kInk, nowT.c_str());
        TextAt(dl, Theme::ui, Px(13), tx, cy + Px(6), Sec(), desc.c_str());
        float x = x0 + leftW + Px(18);
        const ImU32 line = Theme::Light() ? IM_COL32(20, 20, 40, 26) : IM_COL32(255, 255, 255, 26);
        dl->AddLine(ImVec2(x - Px(9), cy - Px(20)), ImVec2(x - Px(9), cy + Px(20)), line, Px(1));
        for (int i = 1; i <= hours; ++i) {
            const auto& hh = w.next[i];
            const float mid = x + colW * 0.5f;
            snprintf(buf, sizeof(buf), "%02d:00", hh.hour);
            TextC(dl, Theme::ui, Px(11), mid, cy - Px(26), Ter(), buf);
            SkyLine(dl, hh.sky, hh.night, ImVec2(mid, cy - Px(1)), Px(16), Sec());
            snprintf(buf, sizeof(buf), "%+d°", static_cast<int>(std::lround(hh.temperature)));
            TextC(dl, Theme::num, Px(13), mid, cy + Px(10), Theme::kInk, buf);
            x += colW;
        }
        dl->AddLine(ImVec2(x + Px(1), cy - Px(20)), ImVec2(x + Px(1), cy + Px(20)), line, Px(1));
        TextAt(dl, Theme::ui, Px(20), x + Px(10), cy - Px(13), Theme::kInk, wear.c_str());
        FadeFrom(dl, v0, miniA);
    }

    // раскрытая карточка: проявляется во второй половине раскрытия
    const float bigA = std::clamp((e - 0.4f) / 0.6f, 0.0f, 1.0f);
    if (bigA > 0.01f) {
        const int v0 = dl->VtxBuffer.Size;
        const float pad = Px(20), x0 = a.x + pad, x1 = b.x - pad;
        float y = a.y + Px(16);
        // сейчас: крупно
        SkyLine(dl, w.sky, w.night, ImVec2(x0 + Px(24), y + Px(28)), Px(42), Theme::kInk);
        TextAt(dl, Theme::num, Px(40), x0 + Px(60), y + Px(4), Theme::kInk, nowT.c_str());
        const float tx = x0 + Px(60) + TextW(Theme::num, Px(40), nowT.c_str()) + Px(14);
        TextAt(dl, Theme::ui, Px(15), tx, y + Px(8), Theme::kInk, w.description.c_str());
        snprintf(buf, sizeof(buf), "%s %+d°", Lang::Tr("ощущается"), static_cast<int>(std::lround(w.feelsLike)));
        TextAt(dl, Theme::ui, Px(13), tx, y + Px(30), Sec(), buf);
        TextR(dl, Theme::ui, Px(14), x1, y + Px(4), Theme::kInk, w.city.c_str());
        snprintf(buf, sizeof(buf), "%s %d %s · %s %d%%", Lang::Tr("ветер"), static_cast<int>(std::lround(w.wind)), Lang::Tr("км/ч"), Lang::Tr("влажность"), w.humidity);
        TextR(dl, Theme::ui, Px(13), x1, y + Px(24), Sec(), buf);
        if (!w.sunrise.empty()) {
            snprintf(buf, sizeof(buf), "%s %s · %s %s", Lang::Tr("восход"), w.sunrise.c_str(), Lang::Tr("закат"), w.sunset.c_str());
            TextR(dl, Theme::ui, Px(13), x1, y + Px(42), Ter(), buf);
        }
        y += Px(70);
        const ImU32 line = Theme::Light() ? IM_COL32(20, 20, 40, 22) : IM_COL32(255, 255, 255, 22);
        dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), line, Px(1));
        // по часам: 8 часов вперёд
        {
            const int n = std::min<int>(8, static_cast<int>(w.next.size()));
            const float cw = (x1 - x0) / std::max(1, n);
            for (int i = 0; i < n; ++i) {
                const auto& hh = w.next[i];
                const float mid = x0 + cw * (i + 0.5f);
                if (i == 0) snprintf(buf, sizeof(buf), "%s", Lang::Tr("сейчас"));
                else snprintf(buf, sizeof(buf), "%02d:00", hh.hour);
                TextC(dl, Theme::ui, Px(12), mid, y + Px(10), i == 0 ? Theme::kInk : Ter(), buf);
                SkyLine(dl, hh.sky, hh.night, ImVec2(mid, y + Px(40)), Px(20), i == 0 ? Theme::kInk : Sec());
                snprintf(buf, sizeof(buf), "%+d°", static_cast<int>(std::lround(hh.temperature)));
                TextC(dl, Theme::num, Px(14), mid, y + Px(56), Theme::kInk, buf);
                if (hh.rainChance >= 30) { snprintf(buf, sizeof(buf), "%d%%", hh.rainChance); TextC(dl, Theme::ui, Px(11), mid, y + Px(74), Theme::Accent().WithAlpha(1.0f), buf); }
            }
            y += Px(92);
        }
        dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), line, Px(1));
        // по дням
        if (w.week.size() > 1) {
            static const char* kDays[] = { "вс", "пн", "вт", "ср", "чт", "пт", "сб" };
            const int n = std::min<int>(6, static_cast<int>(w.week.size()) - 1);
            const float cw = (x1 - x0) / std::max(1, n);
            for (int i = 0; i < n; ++i) {
                const auto& d = w.week[i + 1];
                const float mid = x0 + cw * (i + 0.5f);
                TextC(dl, Theme::ui, Px(12), mid, y + Px(10), Ter(), Lang::Tr(kDays[std::clamp(d.weekday, 0, 6)]));
                SkyLine(dl, d.sky, false, ImVec2(mid, y + Px(38)), Px(18), Sec());
                snprintf(buf, sizeof(buf), "%+d° / %+d°", static_cast<int>(std::lround(d.high)), static_cast<int>(std::lround(d.low)));
                TextC(dl, Theme::ui, Px(12), mid, y + Px(52), Theme::kInk, buf);
            }
            y += Px(74);
            dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), line, Px(1));
        }
        // что надеть
        TextAt(dl, Theme::ui, Px(20), x0, y + Px(10), Theme::kInk, wear.c_str());
        std::string advice = std::string(Lang::Tr("надень")) + ": " + Lang::Tr(outfit.text);
        if (rainSoon) advice += std::string(" · ") + Lang::Tr("возьми зонт");
        TextAt(dl, Theme::ui, Px(14), x0 + TextW(Theme::ui, Px(20), wear.c_str()) + Px(10), y + Px(13), Sec(), FitSize(Theme::ui, Px(14), advice, x1 - x0 - Px(80)).c_str());
        FadeFrom(dl, v0, bigA);
    }
    dl->PopClipRect();
    g_bottomRects.push_back(ImVec4(a.x, a.y, b.x, b.y));
}

void HomeWidgets::DrawCapsuleRow(ImDrawList* dl, ImVec2 a, ImVec2 b, float dt) {
    (void)dt;
    const float cy = std::round((a.y + b.y) * 0.5f), fs = Px(14);
    const auto ty = [&](float size) { return std::round(cy - size * 0.62f); };
    const float x = a.x;
    const auto t = MediaNow::Snapshot();
    if (!(On("media", "1") && t.present && !t.title.empty())) return;
    // справа — управление: ⏮ ▶ ⏭
    const float btn = Px(28), gap = Px(4);
    const ImVec2 next(b.x - btn * 0.5f, cy), play(next.x - btn - gap, cy), prev(play.x - btn - gap, cy);
    if (RoundIcon("##capNext", dl, next, btn, Icon::Next, false)) MediaNow::Control(MediaNow::Action::Next);
    if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("следующий трек"));
    if (RoundIcon("##capPlay", dl, play, btn, t.playing ? Icon::Pause : Icon::Play, true)) MediaNow::Control(MediaNow::Action::PlayPause);
    if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr(t.playing ? "пауза" : "играть"));
    if (RoundIcon("##capPrev", dl, prev, btn, Icon::Previous, false)) MediaNow::Control(MediaNow::Action::Previous);
    if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("предыдущий трек"));
    // левее кнопок — обложка и чистое название трека
    const float right = prev.x - btn * 0.5f - Px(12);
    const std::string title = CleanTrackTitle(t.title);
    const float cx = x, tx = x + Px(32);
    const float textW = std::max(0.0f, right - tx);
    if (textW < Px(30)) return;
    UpdateCover();
    const ImVec2 c0(cx, cy - Px(11)), c1(cx + Px(22), cy + Px(11));
    if (g_coverTex) dl->AddImageRounded(reinterpret_cast<ImTextureID>(g_coverTex), c0, c1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, Px(6));
    else {
        dl->AddRectFilled(c0, c1, Theme::Light() ? IM_COL32(20, 20, 40, 14) : IM_COL32(255, 255, 255, 16), Px(6));
        Widgets::DrawIcon(dl, Icon::Music, ImVec2(cx + Px(11), cy), Px(10), Sec());
    }
    const std::string shown = FitSize(Theme::ui, fs, title, textW);
    TextAt(dl, Theme::ui, fs, tx, ty(fs), Theme::kInk, shown.c_str());
    const float after = tx + TextW(Theme::ui, fs, shown.c_str());
    const std::string by = t.artist.empty() ? t.app : t.artist; // кто играет или откуда
    if (!by.empty() && right - after > Px(50)) TextAt(dl, Theme::ui, fs, after, ty(fs), Ter(), FitSize(Theme::ui, fs, "  ·  " + by, right - after).c_str());
}

float HomeWidgets::TilesHeight() { return Px(120); }

bool HomeWidgets::DrawTiles(ImDrawList* dl, ImVec2 leftTop, ImVec2 rightTop, float bottom, float sideRoom, ImVec2 timeMin, ImVec2 timeMax, float dt, float appear) {
    // Раскладка по его схеме: погода (и система, календарь, заметки) — в левом верхнем углу под логотипом, время — крупными цифрами
    // без рамки сверху по центру (между вкладками и именем), музыка (и курс) — в правом верхнем углу. Под полем ввода плиток нет.
    // sideRoom — ширина угловой колонки до центра: плитки не наезжают на имя и поле; узко — плитка ниже и без строки подробностей.
    g_compactRects.clear();
    if (!Visible()) return false;
    const float alpha = std::clamp(appear, 0.0f, 1.0f);
    struct Tile { int slot = 0; Glyphs::Id glyph; Glyphs::Tone tone; std::string label, value, sub; float bar1 = -1, bar2 = -1; const char* bar1Name = nullptr; const char* bar2Name = nullptr; int kind = 0; }; // kind: 1 погода, 2 медиа
    std::vector<Tile> tiles;
    const std::tm now = Now();
    char buf[96];
    if (On("clock", "1")) {
        snprintf(buf, sizeof(buf), "%02d:%02d", now.tm_hour, now.tm_min);
        tiles.push_back({ 2, Glyphs::Id::Clock, Glyphs::Tone::Blu, Lang::Tr("Время"), buf, std::string(WeekDay(now.tm_wday)) + ", " + ShortDate(now) });
    }
    // погода, музыка и остальное — колонками карточек слева и справа (DrawColumns)
    // календарь и заметки — карточками в колонке (DrawColumns), не плитками в углу
    if (tiles.empty()) return true;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const bool compact = screen.x < Px(1100);
    const float gap = Px(16), h = compact ? Px(88) : TilesHeight();
    const float w = std::min(compact ? Px(196) : Px(240), sideRoom);
    const float weatherW = std::min(Px(360), sideRoom), mediaW = std::min(Px(400), sideRoom);
    const ImU32 under = Theme::Light() ? Theme::SurfaceSolid() : Theme::Background(0).WithAlpha(1.0f);
    float colY[2] = { leftTop.y, rightTop.y };
    int slotIndex = 0;
    ImVec2 weatherAt(-1, -1);
    for (const Tile& t : tiles) {
        if (t.slot == 2) { // время: крупные цифры без рамки, под ними день — если между вкладками и именем есть место
            const float room = timeMax.y - timeMin.y;
            const float vs = std::clamp(room * 0.6f, Px(24), Px(48)), ds = Px(14);
            const bool withDate = room >= vs + ds + Px(10);
            if (room < Px(24)) continue;
            const float total = vs + (withDate ? ds + Px(4) : 0.0f);
            const float cy = std::round((timeMin.y + timeMax.y) * 0.5f - total * 0.5f + (1.0f - alpha) * Px(8));
            const ImVec2 vsz = Theme::num->CalcTextSizeA(vs, FLT_MAX, 0.0f, t.value.c_str());
            const float cx = (timeMin.x + timeMax.x) * 0.5f;
            dl->AddText(Theme::num, vs, ImVec2(std::round(cx - vsz.x * 0.5f), cy), Fade(Theme::kInk, alpha), t.value.c_str());
            if (withDate) {
                const ImVec2 dsz = Theme::num->CalcTextSizeA(ds, FLT_MAX, 0.0f, t.sub.c_str());
                dl->AddText(Theme::num, ds, ImVec2(std::round(cx - dsz.x * 0.5f), cy + vs + Px(4)), Fade(Sec(), alpha), t.sub.c_str());
            }
            g_compactRects.push_back(ImVec4(cx - vsz.x * 0.5f, cy, cx + vsz.x * 0.5f, cy + total));
            continue;
        }
        float& y = colY[t.slot];
        if (t.kind == 1 || t.kind == 2) { // погода и медиа — свои плитки по содержимому
            const float tw = t.kind == 1 ? weatherW : mediaW, th = t.kind == 1 ? WeatherBaseH() : MediaH();
            if (tw < Px(t.kind == 1 ? 260 : 280) || y + th > bottom) continue; // в углу нет места — не наезжаем на центр
            const ImVec2 a(std::round(t.slot == 0 ? leftTop.x : rightTop.x - tw), std::round(y + (1.0f - alpha) * Px(10)));
            y += th + gap;
            if (t.kind == 1) weatherAt = a; // погода — последней: раскрытая неделя ложится поверх
            else MediaTile(dl, MediaNow::Snapshot(), a, tw, g_mediaTileHover, dt, alpha);
            continue;
        }
        if (w < Px(128)) continue; // в углу нет места — плитка не наезжает на центр
        if (y + h > bottom) continue;
        const float x = t.slot == 0 ? leftTop.x : rightTop.x - w;
        const ImVec2 a(std::round(x), std::round(y + (1.0f - alpha) * Px(10))), b(a.x + w, a.y + h);
        y += h + gap;
        const bool hover = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered();
        Theme::Motion::To(g_tileHover[slotIndex], hover ? 1.0f : 0.0f, dt, Theme::Motion::kFast);
        const int v0 = dl->VtxBuffer.Size;
        TileBg(dl, a, b, g_tileHover[slotIndex]);
        const float pad = Px(16), inner = w - pad * 2;
        // значок в кружке + подпись
        Glyphs::Badge(dl, t.glyph, t.tone, ImVec2(a.x + pad + Px(13), a.y + pad + Px(13)), Px(26), under);
        const float ls = Px(13);
        dl->AddText(Theme::ui, ls, ImVec2(a.x + pad + Px(34), a.y + pad + Px(13) - ls * 0.6f), Sec(), FitSize(Theme::ui, ls, t.label, inner - Px(34)).c_str());
        // значение: число — крупно, текст (название песни, заметка) — помельче
        const bool numeric = !t.value.empty() && (std::isdigit(static_cast<unsigned char>(t.value[0])) || t.value[0] == '+' || t.value[0] == '-');
        const float vs = numeric ? Px(26) : Px(17);
        const float vy = a.y + (compact ? Px(40) : Px(46));
        dl->AddText(Theme::num, vs, ImVec2(a.x + pad, vy + (numeric ? 0.0f : Px(5))), Theme::kInk, FitSize(Theme::num, vs, t.value, inner).c_str());
        // подробности или полоски
        const float sy = b.y - pad - Px(13);
        if (t.bar1 >= 0) {
            const float bh = Px(4), by = b.y - pad - bh;
            const auto bar = [&](float yy, float v, float x0, float x1) {
                dl->AddRectFilled(ImVec2(x0, yy), ImVec2(x1, yy + bh), Theme::Overlay(Theme::Light() ? 10 : 18), bh * 0.5f);
                dl->AddRectFilled(ImVec2(x0, yy), ImVec2(x0 + (x1 - x0) * std::clamp(v, 0.0f, 1.0f), yy + bh), Theme::Accent().WithAlpha(1.0f), bh * 0.5f);
            };
            if (t.bar2 >= 0) { // система: ЦП и ОЗУ двумя полосками рядом
                const float half = (inner - Px(10)) * 0.5f;
                bar(by, t.bar1, a.x + pad, a.x + pad + half);
                bar(by, t.bar2, a.x + pad + half + Px(10), b.x - pad);
                if (!compact) dl->AddText(Theme::ui, Px(12), ImVec2(a.x + pad, by - Px(18)), Sec(), FitSize(Theme::ui, Px(12), t.sub, inner).c_str());
            } else {
                bar(by, t.bar1, a.x + pad, b.x - pad);
                if (!compact) dl->AddText(Theme::ui, Px(12), ImVec2(a.x + pad, by - Px(18)), Sec(), FitSize(Theme::ui, Px(12), t.sub, inner).c_str());
            }
        } else if (!t.sub.empty() && !compact) {
            dl->AddText(Theme::ui, Px(13), ImVec2(a.x + pad, sy), Sec(), FitSize(Theme::ui, Px(13), t.sub, inner).c_str());
        }
        if (alpha < 0.999f) for (int k = v0; k < dl->VtxBuffer.Size; ++k) dl->VtxBuffer[k].col = Fade(dl->VtxBuffer[k].col, alpha);
        g_compactRects.push_back(ImVec4(a.x, a.y, b.x, b.y));
        slotIndex = std::min(slotIndex + 1, 7);
    }
    if (weatherAt.x >= 0) WeatherTile(dl, Weather::Snapshot(), weatherAt, weatherW, bottom, dt, alpha);
    return true;
}
