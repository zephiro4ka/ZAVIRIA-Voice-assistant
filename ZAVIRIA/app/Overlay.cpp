// Окно нагрузки поверх всех окон: блоки показателей, каждый — своё layered-окно GDI+ в отдельном потоке
// (как островок Notch — без Qt и видеокарты, чтобы не мешать играм). Плавающий островок «Время и погода» убран.
#include "ResLines.h"
#include "Watchdog.h"
#include "Overlay.h"
#include "EcoMode.h"

#include "Lang.h"
#include "Platform.h"
#include "Log.h"
#include "Settings.h"
#include "Fps.h"
#include "ResGroups.h"
#include "State.h"
#include "SystemMonitor.h"
#include "TextUtils.h"
#include "ThemeCore.h"


#ifdef _WIN32
#include <objidl.h>
#include <gdiplus.h>
#else // Linux: GDI+ поверх QPainter, окна — layer-shell (см. qt/linux)
#include "../platform/Os.h"
#include "../qt/linux/GdiPlus.h"
#include "../qt/linux/WinShim.h"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#pragma comment(lib, "gdiplus.lib")
#endif

using namespace Gdiplus;

namespace {
    std::atomic<bool> g_dirty{ true };
    std::mutex g_dumpMutex;
    std::string g_dumpFolder;

    struct Options { bool res = false, pinned = false; int opacity = 75; } g_opt;

    float S(float v) { return v * Theme::dpi; }

    Color Argb(int a, const Theme::Color& c) { return Color(static_cast<BYTE>(std::clamp(a, 0, 255)), static_cast<BYTE>(c.r), static_cast<BYTE>(c.g), static_cast<BYTE>(c.b)); }

    void RoundedPath(GraphicsPath& path, REAL x, REAL y, REAL w, REAL h, REAL r) {
        const REAL d = r * 2;
        path.AddArc(x, y, d, d, 180, 90);
        path.AddArc(x + w - d, y, d, d, 270, 90);
        path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
        path.AddArc(x, y + h - d, d, d, 90, 90);
        path.CloseFigure();
    }
#ifdef _WIN32
    struct Surface {
        HWND hwnd = nullptr;
        int width = 0, height = 0;
        HDC dc = nullptr;
        HBITMAP bitmap = nullptr;
        void* bits = nullptr;

        void Resize(int w, int h) {
            if (w == width && h == height && bits) return;
            if (bitmap) DeleteObject(bitmap);
            if (!dc) dc = CreateCompatibleDC(nullptr);
            BITMAPINFO info{};
            info.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
            bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            SelectObject(dc, bitmap);
            width = w;
            height = h;
        }
        ~Surface() {
            if (bitmap) DeleteObject(bitmap);
            if (dc) DeleteDC(dc);
        }
        void Present(int x, int y, int alpha) const {
            POINT source{ 0, 0 }, target{ x, y };
            SIZE size{ width, height };
            BLENDFUNCTION blend{ AC_SRC_OVER, 0, static_cast<BYTE>(std::clamp(alpha, 0, 255)), AC_SRC_ALPHA };
            UpdateLayeredWindow(hwnd, nullptr, &target, &size, dc, &source, 0, &blend, ULW_ALPHA);
        }
    };
#else
    struct Surface {
        HWND hwnd = nullptr;
        int width = 0, height = 0;
        std::vector<uint32_t> buffer;
        void* bits = nullptr;
        void Resize(int w, int h) {
            if (w == width && h == height && bits) return;
            buffer.assign(static_cast<size_t>(w) * h, 0);
            bits = buffer.data();
            width = w;
            height = h;
        }
        void Present(int x, int y, int) const { ShimPresent(hwnd, bits, width, height, x, y); } // прозрачность уже в фоне
    };
#endif

    enum ResItem { kFps = 1, kCpu = 2, kRam = 4, kGpu = 8, kDisk = 16, kNet = 32, kFrame = 64 };
    int ParseItems(const std::string& list) {
        int m = 0;
        for (const auto& [name, bit] : { std::pair<const char*, int>{ "fps", kFps }, { "cpu", kCpu }, { "ram", kRam }, { "gpu", kGpu }, { "disk", kDisk }, { "net", kNet }, { "frame", kFrame } })
            if (list.find(name) != std::string::npos) m |= bit;
        return m ? m : kCpu;
    }

    // Вид окна нагрузки [overlay] res_look: 0 «Капсула» — матовое стекло в строку, крупный FPS и график времени кадра;
    // 1 «Столбик» — показатели столбиком с тонкими полосками загрузки; 2 «Цифры» — без подложки, цифры с мягкой обводкой.
    // Подложка — графит (тёмная тема) или молочная (светлая); акцент — цвет блока. Рисуется одним кодом для окна и предпоказа.
    struct ResLook {
        int items = kFps | kCpu | kRam | kGpu, detail = 1, look = 0, opacity = 85;
        bool row = false, light = false, valueSet = false;
        float scale = 1.0f;
        Theme::Color accent{ 167, 139, 250 };
        Color value{ 255, 255, 255, 255 };
    };
    using Hits = std::vector<std::pair<RECT, std::string>>;
    constexpr int kFrameHist = 40;
    std::array<float, kFrameHist> g_frameHist{}; // время кадра по секундам, от старых к новым
    std::mutex g_histMutex;
    Fps::Reading g_fps;
    int g_resDetail = 1, g_resLook = 0;
    bool g_resRow = false;
    float g_resScale = 1.0f;

    struct Pal { Color bgTop, bgBottom, ink, soft, label, hot, track, accent, accentSoft; };
    Pal Palette(const ResLook& L) {
        const Theme::Color a = L.light ? L.accent.Mix({ 0, 0, 0 }, 0.12f) : L.accent.Mix({ 255, 255, 255 }, 0.22f);
        const auto C = [](int al, const Theme::Color& c) { return Argb(al, c); };
        const int al = 165 + static_cast<int>((std::clamp(L.opacity, 20, 100) - 20) * 0.95f); // не прозрачнее 65 % — читается над любой игрой
        if (L.light)
            return { Color(static_cast<BYTE>(al), 252, 250, 247), Color(static_cast<BYTE>(al), 241, 238, 234), L.valueSet ? L.value : Color(255, 22, 22, 26),
                     Color(255, 96, 98, 110), Color(255, 112, 112, 124), Color(255, 214, 52, 64), Color(34, 20, 20, 30), C(255, a), C(90, a) };
        return { Color(static_cast<BYTE>(al), 36, 36, 42), Color(static_cast<BYTE>(al), 20, 20, 24), L.valueSet ? L.value : Color(255, 246, 246, 248),
                 Color(255, 168, 170, 182), Color(255, 150, 152, 166), Color(255, 255, 118, 118), Color(40, 255, 255, 255), C(255, a), C(90, a) };
    }

    // Шрифты по базовой линии — цифры разных размеров встают ровно
    struct Fonts {
        FontFamily semi{ L"Segoe UI Semibold" }, ui{ L"Segoe UI" };
        bool hasSemi = semi.GetLastStatus() == Ok;
        std::unique_ptr<Font> Make(float px, bool strong) {
            if (strong && hasSemi) return std::make_unique<Font>(&semi, px, FontStyleRegular, UnitPixel);
            return std::make_unique<Font>(&ui, px, strong ? FontStyleBold : FontStyleRegular, UnitPixel);
        }
        float Ascent(Font& f) {
            FontFamily fam; f.GetFamily(&fam);
            const int st = f.GetStyle();
            return f.GetSize() * fam.GetCellAscent(st) / std::max<UINT16>(1, fam.GetEmHeight(st));
        }
    };

    float Pct(const ResLines::Line& l, const SystemMonitor::Stats& s) {
        const std::string k = l.key;
        if (l.label == "VRAM") return s.vramTotalGb > 0 ? s.vramUsedGb / s.vramTotalGb * 100 : -1;
        if (k == "cpu") return s.cpu;
        if (k == "gpu") return s.gpu;
        if (k == "ram") return s.ramTotalGb > 0 ? s.ramUsedGb / s.ramTotalGb * 100 : -1;
        if (k == "disk") return s.diskActive;
        return -1;
    }

    void RoundedRect(GraphicsPath& p, REAL x, REAL y, REAL w, REAL h, REAL r) { RoundedPath(p, x, y, w, h, std::min(r, std::min(w, h) / 2)); }

    // Матовое стекло: мягкая тень в несколько слоёв, заливка сверху светлее, тонкий блик по верхней кромке
    void Glass(Graphics& g, const Pal& p, REAL x, REAL y, REAL w, REAL h, REAL r, REAL k, bool light) {
        GraphicsPath inner; RoundedRect(inner, x, y, w, h, r);
        Region outside(&inner);
        g.SetClip(&outside, CombineModeExclude); // тень только снаружи — сквозь полупрозрачное стекло не темнеет
        for (int i = 6; i >= 1; --i) {
            GraphicsPath sh; const REAL d = i * 1.6f * k;
            RoundedRect(sh, x - d * 0.6f, y - d * 0.3f + 2 * k, w + d * 1.2f, h + d * 1.2f, r + d);
            SolidBrush b(Color(static_cast<BYTE>(light ? 7 : 12), 0, 0, 0)); g.FillPath(&b, &sh);
        }
        g.ResetClip();
        GraphicsPath body; RoundedRect(body, x, y, w, h, r);
        LinearGradientBrush fill(PointF(0, y), PointF(0, y + h), p.bgTop, p.bgBottom);
        g.FillPath(&fill, &body);
        GraphicsPath edge; RoundedRect(edge, x + 0.5f, y + 0.5f, w - 1, h - 1, r - 0.5f);
        LinearGradientBrush shine(PointF(0, y), PointF(0, y + h * 0.6f), Color(light ? 200 : 46, 255, 255, 255), Color(0, 255, 255, 255));
        Pen pen(&shine, 1.0f); g.DrawPath(&pen, &edge);
    }

    // График времени кадра: линия цветом блока и заливка, тает книзу; нет данных — тихий пунктир
    void Spark(Graphics& g, const Pal& p, const std::array<float, kFrameHist>& h, REAL x, REAL y, REAL w, REAL ht, REAL k) {
        float lo = 1e9f, hi = 0; int n = 0;
        for (float v : h) if (v > 0) { lo = std::min(lo, v); hi = std::max(hi, v); ++n; }
        if (n < 2) {
            Pen dash(Color(70, p.soft.GetR(), p.soft.GetG(), p.soft.GetB()), 1.2f * k); dash.SetDashStyle(DashStyleDot);
            g.DrawLine(&dash, x, y + ht / 2, x + w, y + ht / 2);
            return;
        }
        const float mid = (lo + hi) / 2, span = std::max(hi - lo, 4.0f) * 1.3f; // ровные 16,7 мс — ровная линия, скачок — пик
        std::vector<PointF> pts;
        for (int i = 0; i < kFrameHist; ++i) {
            const float v = h[i] > 0 ? h[i] : mid;
            pts.emplace_back(x + w * i / (kFrameHist - 1), y + ht * (0.5f - (v - mid) / span));
        }
        GraphicsPath area; area.AddLines(pts.data(), static_cast<INT>(pts.size()));
        area.AddLine(pts.back(), PointF(x + w, y + ht)); area.AddLine(PointF(x + w, y + ht), PointF(x, y + ht)); area.CloseFigure();
        LinearGradientBrush fill(PointF(0, y), PointF(0, y + ht + 1), p.accentSoft, Color(0, p.accent.GetR(), p.accent.GetG(), p.accent.GetB()));
        g.FillPath(&fill, &area);
        Pen line(p.accent, 1.5f * k); line.SetLineJoin(LineJoinRound);
        g.DrawLines(&line, pts.data(), static_cast<INT>(pts.size()));
        SolidBrush dot(p.accent); g.FillEllipse(&dot, pts.back().X - 2 * k, pts.back().Y - 2 * k, 4 * k, 4 * k);
    }

    // Возвращает размер окна (с полями под тень). draw = false — только измерить.
    SizeF Paint(Graphics& g, const ResLook& L, const SystemMonitor::Stats& s, const Fps::Reading& f, const std::array<float, kFrameHist>& hist, Hits* hits, bool draw) {
        const float k = S(1) * L.scale;
        const auto lines = ResLines::Build(L.items, std::max(L.detail, L.look == 1 ? 1 : 0), s, f);
        const Pal p = Palette(L);
        Fonts fonts;
        const StringFormat* tf = StringFormat::GenericTypographic();
        auto W = [&](const std::wstring& t, Font& font) { if (t.empty()) return 0.0f; RectF r; g.MeasureString(t.c_str(), -1, &font, PointF(0, 0), tf, &r); return static_cast<float>(r.Width); };
        const bool outline = L.look == 2;
        auto T = [&](const std::wstring& t, Font& font, REAL x, REAL base, const Color& c) { // текст по базовой линии
            if (!draw || t.empty()) return;
            const REAL y = base - fonts.Ascent(font);
            if (outline) {
                FontFamily fam; font.GetFamily(&fam);
                GraphicsPath path; path.AddString(t.c_str(), -1, &fam, font.GetStyle(), font.GetSize(), PointF(x, y), tf);
                // мягкий тёмный ореол слоями — цифры читаются и над светлой игрой, и над тёмным столом
                for (const auto& [wd, al] : { std::pair{ 9.0f, 20 }, { 6.0f, 42 }, { 3.6f, 90 }, { 1.8f, 200 } }) {
                    Pen o(Color(static_cast<BYTE>(al), 0, 0, 0), wd * k); o.SetLineJoin(LineJoinRound);
                    g.DrawPath(&o, &path);
                }
                SolidBrush b(c); g.FillPath(&b, &path);
            } else { SolidBrush b(c); g.DrawString(t.c_str(), -1, &font, PointF(x, y), tf, &b); }
        };
        auto Hit = [&](REAL x0, REAL y0, REAL x1, REAL y1, const char* key) { if (draw && hits) hits->push_back({ RECT{ (LONG)x0, (LONG)y0, (LONG)std::ceil(x1), (LONG)std::ceil(y1) }, key }); };
        auto valColor = [&](const ResLines::Line& l) { return l.muted ? p.soft : l.hot ? p.hot : p.ink; };
        const REAL M = outline ? 7 * k : 14 * k; // поля под тень (у цифр — под ореол)
        const ResLines::Line* fpsLine = nullptr;
        std::vector<const ResLines::Line*> rest;
        for (const auto& l : lines) { if (std::string(l.key) == "fps" && !fpsLine) fpsLine = &l; else rest.push_back(&l); }
        const bool spark = (L.items & kFrame) || fpsLine;

        if (L.look == 0) { // ---------------- капсула
            const REAL H = 54 * k, padL = 20 * k, padR = 22 * k, gap = 20 * k;
            auto big = fonts.Make(30 * k, true), tag = fonts.Make(10 * k, true), lab = fonts.Make(10 * k, true), val = fonts.Make(16 * k, true), sub = fonts.Make(11 * k, false);
            // сначала ширина
            REAL x = padL;
            const REAL fpsW = fpsLine ? W(Text::ToWide(fpsLine->value), *big) : 0;
            const REAL sparkW = 54 * k;
            REAL headW = 0;
            if (fpsLine) headW = fpsW + 8 * k + std::max(W(L"FPS", *tag), spark ? sparkW : 0.0f);
            else if (spark) headW = sparkW;
            struct Cell { const ResLines::Line* l; REAL w; };
            std::vector<Cell> cells;
            for (auto* l : rest) {
                if (std::string(l->key) == "frame" && fpsLine) continue; // время кадра — в графике под FPS и подписью
                const std::wstring v = Text::ToWide(l->value), sb = Text::ToWide(l->sub);
                cells.push_back({ l, std::max(W(Text::ToWide(l->label), *lab), W(v, *val) + (sb.empty() ? 0 : 4 * k + W(sb, *sub))) });
            }
            REAL total = padL + headW + padR;
            if (headW > 0 && !cells.empty()) total += gap * 2 + 1;
            for (size_t i = 0; i < cells.size(); ++i) total += cells[i].w + (i ? gap : 0);
            if (!draw) return SizeF(total + 2 * M, H + 2 * M);

            Glass(g, p, M, M, total, H, H / 2, k, L.light);
            x = M + padL;
            const REAL mid = M + H / 2;
            if (fpsLine) {
                const std::wstring v = Text::ToWide(fpsLine->value);
                T(v, *big, x, mid + 11 * k, valColor(*fpsLine));
                const REAL tx = x + fpsW + 8 * k;
                T(L"FPS", *tag, tx, mid - 5 * k, p.accent);
                std::array<float, kFrameHist> h = hist;
                Spark(g, p, h, tx, mid + 0 * k, sparkW, 11 * k, k);
                Hit(x, M, x + headW, M + H, "fps");
                x += headW;
            } else if (spark) {
                Spark(g, p, hist, x, mid - 6 * k, sparkW, 12 * k, k);
                x += headW;
            }
            if (headW > 0 && !cells.empty()) {
                x += gap;
                SolidBrush div(p.track); g.FillRectangle(&div, x, mid - 13 * k, 1.0f * k, 26 * k);
                x += 1 + gap;
            }
            for (size_t i = 0; i < cells.size(); ++i) {
                const auto* l = cells[i].l;
                if (i) x += gap;
                T(Text::ToWide(l->label), *lab, x, mid - 6 * k, p.label);
                const std::wstring v = Text::ToWide(l->value);
                T(v, *val, x, mid + 13 * k, valColor(*l));
                if (!l->sub.empty()) T(Text::ToWide(l->sub), *sub, x + W(v, *val) + 4 * k, mid + 13 * k, p.soft);
                Hit(x, M, x + cells[i].w, M + H, l->key);
                x += cells[i].w;
            }
            return SizeF(total + 2 * M, H + 2 * M);
        }

        if (L.look == 1) { // ---------------- столбик
            const REAL pad = 16 * k, rowH = 34 * k, colW = 196 * k;
            auto big = fonts.Make(32 * k, true), tag = fonts.Make(10.5f * k, true), lab = fonts.Make(10.5f * k, true), val = fonts.Make(15 * k, true), sub = fonts.Make(11 * k, false);
            REAL wMax = colW;
            for (auto* l : rest) wMax = std::max(wMax, W(Text::ToWide(l->label), *lab) + W(Text::ToWide(l->sub), *sub) + W(Text::ToWide(l->value), *val) + 30 * k + 2 * pad);
            const REAL headH = fpsLine ? 62 * k : 0;
            const REAL H = pad * 0.75f + headH + rest.size() * rowH + pad * 0.6f;
            const REAL Wd = wMax;
            if (!draw) return SizeF(Wd + 2 * M, H + 2 * M);
            Glass(g, p, M, M, Wd, H, 16 * k, k, L.light);
            REAL y = M + pad * 0.75f;
            const REAL x0 = M + pad, x1 = M + Wd - pad;
            if (fpsLine) {
                const std::wstring v = Text::ToWide(fpsLine->value);
                T(v, *big, x0, y + 36 * k, valColor(*fpsLine));
                T(L"FPS", *tag, x0 + W(v, *big) + 6 * k, y + 36 * k, p.accent);
                const REAL sw = std::min(78 * k, x1 - (x0 + W(v, *big) + 6 * k + W(L"FPS", *tag) + 14 * k));
                if (sw > 20 * k) Spark(g, p, hist, x1 - sw, y + 12 * k, sw, 22 * k, k);
                if (!fpsLine->sub.empty()) T(Text::ToWide(fpsLine->sub), *sub, x0, y + 54 * k, p.soft);
                Hit(x0, y, x1, y + headH, "fps");
                y += headH;
            }
            for (auto* l : rest) {
                const std::wstring v = Text::ToWide(l->value), sb = Text::ToWide(l->sub);
                const REAL base = y + 19 * k;
                T(Text::ToWide(l->label), *lab, x0, base, p.label);
                const REAL vw = W(v, *val);
                T(v, *val, x1 - vw, base + 1 * k, valColor(*l));
                if (!sb.empty()) T(sb, *sub, x1 - vw - 8 * k - W(sb, *sub), base, p.soft);
                const float pc = Pct(*l, s);
                SolidBrush tr(p.track); g.FillRectangle(&tr, x0, y + 26 * k, x1 - x0, 2 * k);
                if (pc >= 0) { SolidBrush fl(l->hot ? p.hot : p.accent); g.FillRectangle(&fl, x0, y + 26 * k, (x1 - x0) * std::clamp(pc, 0.0f, 100.0f) / 100.0f, 2 * k); }
                Hit(x0, y, x1, y + rowH, l->key);
                y += rowH;
            }
            return SizeF(Wd + 2 * M, H + 2 * M);
        }

        // ---------------- «Парящие цифры» (вариант C, 12.12): без подложки, тёмный ореол, под значением шкала из 8 делений
        auto big = fonts.Make(24 * k, true), tag = fonts.Make(10 * k, true), lab = fonts.Make(9 * k, true), val = fonts.Make(15 * k, true), sub = fonts.Make(11 * k, false);
        const Color white = L.valueSet ? L.value : Color(255, 246, 246, 248), soft(255, 214, 216, 224), hot(255, 255, 138, 122);
        const Color acc = Argb(255, L.accent.Mix({ 255, 255, 255 }, 0.35f));
        auto vcol = [&](const ResLines::Line& l) { return l.muted ? soft : l.hot ? hot : white; };
        constexpr int kSegs = 8;
        const REAL segW = 5 * k, segH = 3 * k, segGap = 2 * k, segsW = kSegs * segW + (kSegs - 1) * segGap;
        auto Segs = [&](REAL x, REAL y, float pc, bool isHot) { // деления: включённые — цветом, остальные — тихие
            if (!draw || pc < 0) return;
            const int on = static_cast<int>(std::lround(std::clamp(pc, 0.0f, 100.0f) / (100.0f / kSegs)));
            const Color c = isHot || pc > 85 ? hot : acc;
            for (int i = 0; i < kSegs; ++i) {
                const REAL sx = x + i * (segW + segGap);
                GraphicsPath sh; RoundedRect(sh, sx - 1 * k, y - 1 * k, segW + 2 * k, segH + 2 * k, 2.5f * k);
                SolidBrush shb(Color(120, 0, 0, 0)); g.FillPath(&shb, &sh);
                GraphicsPath seg; RoundedRect(seg, sx, y, segW, segH, 1.5f * k);
                SolidBrush b(i < on ? c : Color(72, 255, 255, 255)); g.FillPath(&b, &seg);
            }
        };
        auto Upper = [](std::wstring t) { for (wchar_t& c : t) c = static_cast<wchar_t>(std::towupper(c)); return t; };
        const REAL itemGap = 16 * k, rowH = 28 * k;
        REAL x = M, right = M, bottom = M;
        // строка: всё по одной базовой линии значений; деления под значениями; FPS крупнее, низ — по делениям
        const REAL rowBase = M + 22 * k; // базовая линия FPS (в строку)
        REAL y = M;
        if (fpsLine) {
            const std::wstring v = Text::ToWide(fpsLine->value);
            const REAL w = W(v, *big) + 3 * k + W(L"FPS", *tag);
            const REAL base = L.row ? rowBase : y + 22 * k;
            T(v, *big, x, base, vcol(*fpsLine));
            T(L"FPS", *tag, x + W(v, *big) + 3 * k, base, acc);
            Hit(x, base - 22 * k, x + w, base + 4 * k, "fps");
            if (L.row) { x += w + itemGap; right = x; bottom = base + 4 * k; }
            else { y = base + 10 * k; right = std::max(right, x + w); bottom = y; }
        }
        for (auto* l : rest) {
            const std::wstring lb = Upper(Text::ToWide(l->label)), v = Text::ToWide(l->value), sb = Text::ToWide(l->sub);
            const float pc = Pct(*l, s);
            const REAL base = L.row ? rowBase - 6 * k : y + 15 * k; // значение; деления — на 4 px ниже базовой линии
            REAL cx = x;
            T(lb, *lab, cx, base, acc); cx += W(lb, *lab) + 5 * k;
            T(v, *val, cx, base, vcol(*l)); cx += W(v, *val);
            if (!sb.empty()) { cx += 5 * k; T(sb, *sub, cx, base, soft); cx += W(sb, *sub); }
            if (pc >= 0) { Segs(x, base + 4 * k, pc, l->hot); cx = std::max(cx, x + segsW); }
            Hit(x, base - 15 * k, cx, base + 8 * k, l->key);
            right = std::max(right, cx);
            if (L.row) { x = cx + itemGap; bottom = std::max(bottom, base + 8 * k); }
            else { y += rowH; bottom = y; }
        }
        return SizeF(right + M, std::max(bottom, M + 24 * k) + M);
    }

    ResLook LookFor(int items, const Theme::Color& accent, bool valueSet, const Color& value) {
        ResLook L;
        L.items = items; L.detail = g_resDetail; L.look = g_resLook; L.row = g_resRow; L.scale = g_resScale;
        L.light = Theme::Light(); L.accent = accent; L.valueSet = valueSet; L.value = value; L.opacity = g_opt.opacity;
        return L;
    }
    std::array<float, kFrameHist> History() { std::lock_guard lock(g_histMutex); return g_frameHist; }
    SizeF Measure(const ResLook& L, const SystemMonitor::Stats& s, const Fps::Reading& f) {
        static std::mutex m;
        std::lock_guard lock(m);
        static Bitmap* measure = new Bitmap(1, 1, PixelFormat32bppPARGB); // живёт до выхода (после GdiplusShutdown не удаляем)
        Graphics g(measure);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        return Paint(g, L, s, f, History(), nullptr, false);
    }
    void DrawRes(Graphics& g, const ResLook& L, const SystemMonitor::Stats& s, const Fps::Reading& f, Hits* hits) {
        g.Clear(Color(0, 0, 0, 0));
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        if (hits) hits->clear();
        Paint(g, L, s, f, History(), hits, true);
    }
    float R(float v) { return S(v) * g_resScale; }

    void Render(Surface& surface, const std::function<void(Graphics&)>& paint) {
        Bitmap bitmap(surface.width, surface.height, surface.width * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(surface.bits));
        Graphics g(&bitmap);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        paint(g);
    }

    // ---------------------------------------------------------------- блоки нагрузки: каждый — своё окно
    struct ResWin { ResGroups::Group cfg; int items = 0; Theme::Color color{ 167, 139, 250 }; bool valueSet = false; Color value{ 255, 255, 255, 255 }; Surface surf; bool shown = false; ULONGLONG drawn = 0; float alpha = 1;
                    std::vector<std::pair<RECT, std::string>> hits; };
    struct Detach { bool active = false; int win = -1; int dx = 0, dy = 0; } g_detach; // тянут оторванный показатель
#ifndef _WIN32
    Detach g_move; // тянут весь блок (в Windows это делает система)
#endif
    std::vector<std::unique_ptr<ResWin>> g_wins;
    int WinOf(HWND h) { for (size_t i = 0; i < g_wins.size(); ++i) if (g_wins[i]->surf.hwnd == h) return static_cast<int>(i); return -1; }
    HWND MakeWindow(const wchar_t* title);
    void SaveGroups() {
        std::vector<ResGroups::Group> groups;
        for (const auto& w : g_wins) groups.push_back(w->cfg);
        Config::SetValue("overlay", "res_groups", ResGroups::Serialize(groups));
    }
    void ReadOptions() {
        const bool eco = EcoMode::Active(); // режим экономии прячет окно нагрузки
        g_opt.res = !eco && Config::Value("overlay", "res", "0") == "1" && Config::Value("overlay", "all", "1") == "1";
        g_opt.pinned = Config::Value("overlay", "pinned", "0") == "1";
        g_opt.opacity = std::clamp(std::atoi(Config::Value("overlay", "opacity", "85").c_str()), 20, 100);
        g_resScale = std::clamp(std::atoi(Config::Value("overlay", "res_scale", "100").c_str()), 70, 160) / 100.0f;
        g_resDetail = std::clamp(std::atoi(Config::Value("overlay", "res_detail", "1").c_str()), 0, 2);
        g_resLook = 2; // 03.12 его решение: остаётся только вид «Цифры» (капсула и столбик убраны из настроек)
        g_resRow = Config::Value("overlay", "res_row", "0") == "1";
        auto groups = ResGroups::Parse(Config::Value("overlay", "res_groups", ""));
        if (groups.empty()) { // старые ключи — один блок
            ResGroups::Group g;
            g.items = ResGroups::FromList(Config::Value("overlay", "res_items", "fps,cpu,ram,gpu"));
            g.x = std::atoi(Config::Value("overlay", "x", "-1").c_str());
            g.y = std::atoi(Config::Value("overlay", "y", "-1").c_str());
            g.pos = std::clamp(std::atoi(Config::Value("overlay", "res_pos", "0").c_str()), 0, 5);
            groups.push_back(g);
        }
            while (g_wins.size() > groups.size()) { DestroyWindow(g_wins.back()->surf.hwnd); g_wins.pop_back(); }
            while (g_wins.size() < groups.size()) { auto w = std::make_unique<ResWin>(); w->surf.hwnd = MakeWindow(L"ZAVIRIA: нагрузка"); g_wins.push_back(std::move(w)); }
            bool fps = false;
            for (size_t i = 0; i < groups.size(); ++i) {
                ResWin& w = *g_wins[i];
                w.cfg = groups[i];
                w.items = ParseItems(groups[i].items);
                bool ok = false;
                const unsigned c = ResGroups::HexColor(groups[i].color, ok);
                w.color = ok ? Theme::Color{ static_cast<float>((c >> 16) & 255), static_cast<float>((c >> 8) & 255), static_cast<float>(c & 255) } : Theme::Accent();
                bool vok = false;
                const unsigned vc = ResGroups::HexColor(groups[i].values, vok);
                w.valueSet = vok;
                w.value = Color(255, static_cast<BYTE>((vc >> 16) & 255), static_cast<BYTE>((vc >> 8) & 255), static_cast<BYTE>(vc & 255));
                w.drawn = 0;
                LONG_PTR wex = GetWindowLongPtrW(w.surf.hwnd, GWL_EXSTYLE);
                wex = g_opt.pinned ? wex | WS_EX_TRANSPARENT : wex & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
                SetWindowLongPtrW(w.surf.hwnd, GWL_EXSTYLE, wex);
                fps = fps || (w.items & kFps);
            }
            if (g_opt.res && fps) Fps::Start();
    }

    // Отпустили блок вплотную к другому — вливается в него: показатели вместе, цвет и место — того, к которому поднесли
    bool MergeIfNear(int src) {
        if (src < 0 || src >= static_cast<int>(g_wins.size())) return false;
        RECT a{}; GetWindowRect(g_wins[src]->surf.hwnd, &a);
        const int pad = static_cast<int>(R(18));
        for (int i = 0; i < static_cast<int>(g_wins.size()); ++i) {
            if (i == src || !g_wins[i]->shown) continue;
            RECT b{}; GetWindowRect(g_wins[i]->surf.hwnd, &b);
            InflateRect(&b, pad, pad);
            RECT both{};
            if (!IntersectRect(&both, &a, &b)) continue;
            std::vector<ResGroups::Group> groups;
            for (const auto& w : g_wins) groups.push_back(w->cfg);
            for (const std::string& key : ResGroups::Split(groups[src].items, '+'))
                if (!key.empty() && !ResGroups::Has(groups[i].items, key.c_str())) groups[i].items += "+" + key;
            groups.erase(groups.begin() + src);
            Config::SetValue("overlay", "res_groups", ResGroups::Serialize(groups));
            ReadOptions();
            return true;
        }
        return false;
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        switch (message) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_LBUTTONDOWN:
            if (const int wi = WinOf(hwnd); wi >= 0) {
                const POINT pt{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
                if (ResGroups::Split(g_wins[wi]->cfg.items, '+').size() > 1)
                    for (const auto& [r, key] : g_wins[wi]->hits)
                        if (!key.empty() && PtInRect(&r, pt)) {
                            POINT cur{}; GetCursorPos(&cur);
                            std::vector<ResGroups::Group> groups;
                            for (const auto& wp : g_wins) groups.push_back(wp->cfg);
                            ResGroups::Group part = g_wins[wi]->cfg;
                            part.items = key; part.pos = 0;
                            part.x = cur.x - static_cast<int>(R(24)); part.y = cur.y - static_cast<int>(R(14));
                            groups[wi].items = ResGroups::Remove(groups[wi].items, key.c_str());
                            groups.push_back(part);
                            Config::SetValue("overlay", "res_groups", ResGroups::Serialize(groups));
                            ReadOptions(); // появится окошко оторванного показателя
                            g_detach = { true, static_cast<int>(g_wins.size()) - 1, cur.x - part.x, cur.y - part.y };
                            SetCapture(hwnd);
                            return 0;
                        }
#ifdef _WIN32
                ReleaseCapture(); // не на подписи — тянем весь блок
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
#else // в Wayland окно двигает не KWin, а мы сами: блок едет за мышью, пока кнопка зажата
                {
                    POINT cur{}; GetCursorPos(&cur);
                    RECT r{}; GetWindowRect(hwnd, &r);
                    g_wins[wi]->cfg.x = r.left; g_wins[wi]->cfg.y = r.top; g_wins[wi]->cfg.pos = 0;
                    g_move = { true, wi, cur.x - r.left, cur.y - r.top };
                }
#endif
                return 0;
            }
            break;
        case WM_MOUSEMOVE:
#ifndef _WIN32
            if (g_move.active && g_move.win >= 0 && g_move.win < static_cast<int>(g_wins.size())) {
                POINT cur{}; GetCursorPos(&cur);
                g_wins[g_move.win]->cfg.x = cur.x - g_move.dx;
                g_wins[g_move.win]->cfg.y = cur.y - g_move.dy;
                return 0;
            }
#endif
            if (g_detach.active && g_detach.win >= 0 && g_detach.win < static_cast<int>(g_wins.size())) {
                POINT cur{}; GetCursorPos(&cur);
                g_wins[g_detach.win]->cfg.x = cur.x - g_detach.dx;
                g_wins[g_detach.win]->cfg.y = cur.y - g_detach.dy;
                return 0;
            }
            break;
        case WM_EXITSIZEMOVE:
            if (const int wi = WinOf(hwnd); wi >= 0) { // утащили мышкой — теперь этот блок «где оставила» (или влился в соседний)
                RECT r{}; GetWindowRect(hwnd, &r);
                g_wins[wi]->cfg.x = r.left; g_wins[wi]->cfg.y = r.top; g_wins[wi]->cfg.pos = 0;
                if (!MergeIfNear(wi)) SaveGroups();
            }
            return 0;
        case WM_LBUTTONUP:
#ifndef _WIN32
            if (g_move.active) { // отпустили — блок «где оставила» (или влился в соседний)
                g_move.active = false;
                if (!MergeIfNear(g_move.win)) SaveGroups();
                return 0;
            }
#endif
            if (g_detach.active) { // отпустили — показатель остаётся тут или вливается в блок рядом
                g_detach.active = false; ReleaseCapture();
                if (!MergeIfNear(g_detach.win)) SaveGroups();
                return 0;
            }
            break;
        default: break;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    HWND MakeWindow(const wchar_t* title) {
        return CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"ZaviriaOverlay", title, WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    }

#ifndef _WIN32
    RECT MonitorWork(int) { // окна поверх экрана в Linux — только на основном экране
        MONITORINFO mi{};
        GetMonitorInfoW(nullptr, &mi);
        return mi.rcWork;
    }
#else
    RECT MonitorWork(int index) { // рабочая область экрана по номеру: 0 — основной, дальше по порядку
        struct Ctx { std::vector<RECT> list; RECT primary{}; } ctx;
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(p);
            MONITORINFO mi{ sizeof(mi) };
            if (GetMonitorInfoW(m, &mi)) { if (mi.dwFlags & MONITORINFOF_PRIMARY) c->primary = mi.rcWork; else c->list.push_back(mi.rcWork); }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
        if (index <= 0 || index > static_cast<int>(ctx.list.size())) return ctx.primary;
        return ctx.list[index - 1];
    }
#endif

    void UpdateRes(ULONGLONG now, POINT cursor) {
        if (!g_opt.res) {
            for (auto& w : g_wins) if (w->shown) { ShowWindow(w->surf.hwnd, SW_HIDE); w->shown = false; }
            return;
        }
        const auto stats = SystemMonitor::Snapshot();
        if (!stats.ready) return;
        static ULONGLONG s_fpsAt = 0;
        bool anyFps = false;
        for (auto& w : g_wins) anyFps = anyFps || (w->items & (kFps | kFrame));
        if (anyFps && now - s_fpsAt >= 1000) { // FPS — раз в секунду, общий для всех блоков
            s_fpsAt = now;
            g_fps = Fps::Sample();
            std::lock_guard lock(g_histMutex);
            std::rotate(g_frameHist.begin(), g_frameHist.begin() + 1, g_frameHist.end());
            g_frameHist.back() = g_fps.state == Fps::State::Ok || g_fps.state == Fps::State::Approx || g_fps.state == Fps::State::Desktop ? g_fps.frameMs : 0.0f;
        }
        int offset = 0;
        for (auto& wp : g_wins) {
            ResWin& w = *wp;
            const ResLook L = LookFor(w.items, w.color, w.valueSet, w.value);
            const SizeF sz = Measure(L, stats, g_fps);
            const int W = static_cast<int>(std::ceil(sz.Width)), H = static_cast<int>(std::ceil(sz.Height));
            if (now - w.drawn > 1000 || w.surf.width != W || w.surf.height != H) {
                w.surf.Resize(W, H);
                Render(w.surf, [&](Graphics& g) { DrawRes(g, L, stats, g_fps, &w.hits); });
                w.drawn = now;
            }
            int x = w.cfg.x, y = w.cfg.y;
            if (w.cfg.pos > 0) {
                const RECT wr = MonitorWork(w.cfg.monitor); const int m = static_cast<int>(S(16));
                x = w.cfg.pos == 1 || w.cfg.pos == 4 ? wr.left + m : w.cfg.pos == 2 ? (wr.left + wr.right - W) / 2 : wr.right - W - m;
                y = w.cfg.pos <= 3 ? wr.top + m : wr.bottom - H - m;
            } else if (x < -30000 || (x == -1 && y == -1)) { // ещё не ставили — справа сверху, блоки друг под другом
                const RECT wr = MonitorWork(0);
                x = wr.right - W - static_cast<int>(S(16));
                y = wr.top + static_cast<int>(S(16)) + offset;
                offset += H + static_cast<int>(S(8));
            } else {
                MONITORINFO mi{ sizeof(mi) };
                const RECT r{ x, y, x + W, y + H };
                if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi)) {
                    x = std::clamp(x, static_cast<int>(mi.rcWork.left), std::max(static_cast<int>(mi.rcWork.left), static_cast<int>(mi.rcWork.right) - W));
                    y = std::clamp(y, static_cast<int>(mi.rcWork.top), std::max(static_cast<int>(mi.rcWork.top), static_cast<int>(mi.rcWork.bottom) - H));
                }
            }
            w.alpha = 1.0f; (void)cursor;
            w.surf.Present(x, y, static_cast<int>(255 * w.alpha)); // прозрачность уже в фоне — цифры не тают
            if (!w.shown) { ShowWindow(w.surf.hwnd, SW_SHOWNOACTIVATE); w.shown = true; }
        }
    }

    void SavePng(Surface& s, const std::string& path) {
#ifdef _WIN32
        CLSID png;
        CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}", &png);
        Bitmap bitmap(s.width, s.height, s.width * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(s.bits));
        bitmap.Save(Text::ToWide(path).c_str(), &png);
#else
        Bitmap bitmap(s.width, s.height, s.width * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(s.bits));
        bitmap.Q().save(QString::fromStdString(path));
#endif
    }

    void SaveDump(const std::string& folder) {
        SystemMonitor::Stats stats = SystemMonitor::Snapshot();
        // картинка для сравнения видов: если FPS сейчас не считается (режим снимков), — образец 144 к/с с одним подтормаживанием
        Fps::Reading f = Fps::Peek();
        if (f.state != Fps::State::Ok && f.state != Fps::State::Approx && f.state != Fps::State::Desktop) {
            f.state = Fps::State::Ok; f.fps = 144; f.frameMs = 6.9f; f.low1 = 97;
            std::lock_guard lock(g_histMutex);
            for (int i = 0; i < kFrameHist; ++i) g_frameHist[i] = 6.9f + 0.5f * std::sin(i * 0.9f) + (i == 27 ? 9.0f : 0.0f);
        }
        if (stats.cpu <= 0) { stats.cpu = 41; stats.cpuTemp = 62; }
        if (stats.ramUsedGb <= 0) { stats.ramUsedGb = 9.4f; stats.ramTotalGb = 16; }
        if (!stats.hasGpu) { stats.hasGpu = true; stats.gpu = 63; stats.gpuTemp = 58; }
        for (int n = 0; n < 6; ++n) { // все три вида, тёмные и светлые — для сравнения
            const int look = n % 3;
            ResLook L = LookFor(kFps | kCpu | kRam | kGpu, g_wins.empty() ? Theme::Accent() : g_wins[0]->color, false, Color(255, 255, 255, 255));
            L.look = look; L.light = n >= 3;
            const SizeF sz = Measure(L, stats, f);
            Surface res;
            res.Resize(static_cast<int>(std::ceil(sz.Width)), static_cast<int>(std::ceil(sz.Height)));
            Render(res, [&](Graphics& g) { DrawRes(g, L, stats, f, nullptr); });
            SavePng(res, folder + Text::ToUtf8(Os::kSepStr) + "overlay_res_" + std::to_string(look) + (n >= 3 ? "_light" : "") + ".png");
        }
    }

    void Loop() {
#ifdef _WIN32
        ULONG_PTR token = 0;
        GdiplusStartupInput input;
        GdiplusStartup(&token, &input, nullptr);
#endif
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ZaviriaOverlay";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&wc);

        while (g_app.running) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
            if (g_dirty.exchange(false)) ReadOptions();
            {
                std::lock_guard lock(g_dumpMutex);
                if (!g_dumpFolder.empty()) { SaveDump(g_dumpFolder); g_dumpFolder.clear(); }
            }
            POINT cursor{};
            GetCursorPos(&cursor);
            const ULONGLONG now = GetTickCount64();
            UpdateRes(now, cursor);
            Watchdog::Beat("оверлей");
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 40, QS_ALLINPUT);
        }
        Watchdog::Done("оверлей");
        for (auto& w : g_wins) ShowWindow(w->surf.hwnd, SW_HIDE);
    }
}

void Overlay::Start() { std::thread(Loop).detach(); }
void Overlay::Reload() { g_dirty = true; }
bool Overlay::IslandShown() { return false; }

void Overlay::Dump(const std::string& folder) {
    std::lock_guard lock(g_dumpMutex);
    g_dumpFolder = folder;
}

Overlay::Picture Overlay::Preview(const std::string& items, const std::string& color, int look) {
#ifdef _WIN32
    static ULONG_PTR token = [] { ULONG_PTR tk = 0; GdiplusStartupInput in; GdiplusStartup(&tk, &in, nullptr); return tk; }();
    (void)token;
#endif
    bool ok = false;
    const unsigned c = ResGroups::HexColor(color, ok);
    ResLook L;
    L.items = ParseItems(items);
    L.detail = std::clamp(std::atoi(Config::Value("overlay", "res_detail", "1").c_str()), 0, 2);
    L.look = look >= 0 ? std::clamp(look, 0, 2) : 2;
    L.row = Config::Value("overlay", "res_row", "0") == "1";
    L.opacity = std::clamp(std::atoi(Config::Value("overlay", "opacity", "85").c_str()), 20, 100);
    L.light = Theme::Light();
    L.accent = ok ? Theme::Color{ static_cast<float>((c >> 16) & 255), static_cast<float>((c >> 8) & 255), static_cast<float>(c & 255) } : Theme::Accent();
    const auto stats = SystemMonitor::Snapshot();
    const Fps::Reading f = Fps::Peek();
    const SizeF sz = Measure(L, stats, f);
    Picture pic;
    pic.width = std::max(1, static_cast<int>(std::ceil(sz.Width)));
    pic.height = std::max(1, static_cast<int>(std::ceil(sz.Height)));
    pic.bgra.assign(static_cast<size_t>(pic.width) * pic.height * 4, 0);
    Bitmap bitmap(pic.width, pic.height, pic.width * 4, PixelFormat32bppPARGB, pic.bgra.data());
    Graphics g(&bitmap);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    DrawRes(g, L, stats, f, nullptr);
    return pic;
}
