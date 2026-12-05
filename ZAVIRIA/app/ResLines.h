#pragma once
// Строки окна нагрузки (в духе оверлея видеокарты): одни и те же для самого окна (Overlay.cpp) и предпоказа в настройках.
// detail: 0 — базовый (только цифры, FPS крупно), 1 — стандартный (+ температура, «1 % низких»), 2 — подробный (частоты, ватты, память видеокарты…)

#include "Fps.h"
#include "Lang.h"
#include "SystemMonitor.h"

#include <cstdio>
#include <string>
#include <vector>

namespace ResLines {
    enum Item { kFps = 1, kCpu = 2, kRam = 4, kGpu = 8, kDisk = 16, kNet = 32, kFrame = 64 };
    struct Line { const char* key; std::string label, value, sub; bool hot = false, big = false, muted = false; };

    inline int Mask(const std::string& list) {
        int m = 0;
        for (const auto& [name, bit] : { std::pair<const char*, int>{ "fps", kFps }, { "cpu", kCpu }, { "ram", kRam }, { "gpu", kGpu }, { "disk", kDisk }, { "net", kNet }, { "frame", kFrame } })
            if (list.find(name) != std::string::npos) m |= bit;
        return m ? m : kCpu;
    }

    inline std::vector<Line> Build(int items, int detail, const SystemMonitor::Stats& s, const Fps::Reading& f) {
        std::vector<Line> out;
        char v[48], sub[96];
        auto join = [](std::string& to, const std::string& part) { if (!part.empty()) to += (to.empty() ? "" : " · ") + part; };
        auto temp = [](float t) { char b[16]; if (t <= 0) return std::string(); snprintf(b, sizeof(b), "%d°C", static_cast<int>(t)); return std::string(b); };
        if (items & kFps) {
            Line l{ "fps", "FPS" };
            l.big = detail == 0;
            const bool counted = f.state == Fps::State::Ok || f.state == Fps::State::Desktop || f.state == Fps::State::Approx;
            if (counted) {
                snprintf(v, sizeof(v), "%s%d", f.state == Fps::State::Approx ? "≈" : "", static_cast<int>(f.fps + 0.5f));
                l.value = v;
                if (detail >= 2 && f.frameMs > 0) { snprintf(sub, sizeof(sub), "%.1f %s", f.frameMs, Lang::Tr("мс")); join(l.sub, sub); }
                if (detail >= 1 && f.low1 > 0) { snprintf(sub, sizeof(sub), "1%% %d", static_cast<int>(f.low1 + 0.5f)); join(l.sub, sub); }
                if (detail >= 1 && f.state == Fps::State::Desktop) join(l.sub, Lang::Tr("рабочий стол"));
                if (detail >= 1 && f.state == Fps::State::Approx) join(l.sub, Lang::Tr("примерно"));
            } else {
                l.value = "—";
                l.muted = true;
                if (detail >= 1) l.sub = Lang::Tr(f.state == Fps::State::NeedRights ? "нет прав" : "нет данных");
            }
            out.push_back(l);
        }
        if (items & kFrame) { // время кадра: ровное ~16,7 мс при 60 к/с; скачки — подтормаживания
            Line l{ "frame", Lang::Tr("Кадр") };
            const bool counted = (f.state == Fps::State::Ok || f.state == Fps::State::Desktop || f.state == Fps::State::Approx) && f.frameMs > 0;
            if (counted) {
                snprintf(v, sizeof(v), "%.1f", f.frameMs);
                l.value = v;
                l.sub = Lang::Tr("мс");
                l.hot = f.frameMs > 33.4f;
                if (detail >= 1 && f.low1 > 0) { snprintf(sub, sizeof(sub), "%s %.1f", Lang::Tr("худший"), 1000.0f / f.low1); join(l.sub, sub); }
            } else { l.value = "—"; l.muted = true; }
            out.push_back(l);
        }
        if ((items & kGpu) && s.hasGpu) {
            Line l{ "gpu", "GPU" };
            snprintf(v, sizeof(v), "%d%%", static_cast<int>(s.gpu)); l.value = v;
            if (detail >= 2 && s.gpuClockMHz > 0) { snprintf(sub, sizeof(sub), "%d %s", static_cast<int>(s.gpuClockMHz), Lang::Tr("МГц")); join(l.sub, sub); }
            if (detail >= 1) join(l.sub, temp(s.gpuTemp));
            if (detail >= 2 && s.gpuPowerW > 0) { snprintf(sub, sizeof(sub), "%d %s", static_cast<int>(s.gpuPowerW + 0.5f), Lang::Tr("Вт")); join(l.sub, sub); }
            l.hot = s.gpuTemp >= 80;
            out.push_back(l);
            if (detail >= 2 && s.vramTotalGb > 0) {
                Line m{ "gpu", "VRAM" };
                snprintf(v, sizeof(v), "%.1f", s.vramUsedGb); m.value = v;
                snprintf(sub, sizeof(sub), "/ %.0f %s", s.vramTotalGb, Lang::Tr("ГБ")); m.sub = sub;
                out.push_back(m);
            }
        }
        if (items & kCpu) {
            Line l{ "cpu", "CPU" };
            snprintf(v, sizeof(v), "%d%%", static_cast<int>(s.cpu)); l.value = v;
            if (detail >= 2 && s.cpuFreqGhz > 0) { snprintf(sub, sizeof(sub), "%.1f %s", s.cpuFreqGhz, Lang::Tr("ГГц")); join(l.sub, sub); }
            if (detail >= 1) join(l.sub, temp(s.cpuTemp));
            l.hot = s.cpuTemp >= 85;
            out.push_back(l);
        }
        if (items & kRam) {
            Line l{ "ram", "RAM" };
            snprintf(v, sizeof(v), "%.1f", s.ramUsedGb); l.value = v;
            if (detail >= 2) snprintf(sub, sizeof(sub), "/ %.1f %s", s.ramTotalGb, Lang::Tr("ГБ"));
            else snprintf(sub, sizeof(sub), "%s", Lang::Tr("ГБ"));
            l.sub = sub;
            out.push_back(l);
        }
        if (items & kDisk) {
            Line l{ "disk", "DISK" };
            snprintf(v, sizeof(v), "%d%%", static_cast<int>(s.diskActive)); l.value = v;
            if (detail >= 2) { snprintf(sub, sizeof(sub), "%.1f %s", s.diskReadMBs + s.diskWriteMBs, Lang::Tr("МБ/с")); l.sub = sub; }
            out.push_back(l);
        }
        if (items & kNet) {
            Line l{ "net", "NET" };
            auto speed = [&](float kbps, std::string& value, std::string& unit) {
                char b[32];
                if (kbps >= 1024) { snprintf(b, sizeof(b), "%.1f", kbps / 1024.0f); unit = Lang::Tr("МБ/с"); }
                else { snprintf(b, sizeof(b), "%.0f", kbps); unit = Lang::Tr("КБ/с"); }
                value = b;
            };
            std::string unit;
            speed(s.netDownKbps, l.value, unit);
            l.sub = unit;
            if (detail >= 2) { std::string up, upUnit; speed(s.netUpKbps, up, upUnit); join(l.sub, "↑ " + up + " " + upUnit); }
            out.push_back(l);
        }
        return out;
    }
}
