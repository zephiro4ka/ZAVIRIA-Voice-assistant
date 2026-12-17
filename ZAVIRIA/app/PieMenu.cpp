#include "PieMenu.h"
#include "KeyBinds.h"

#include "Launcher.h"
#include "MediaNow.h"
#include "Pc.h"
#include "SysCtl.h"
#include "../platform/Desktop.h"
#include "Lang.h"
#include "Log.h"
#include "Settings.h"
#include "TextUtils.h"
#include "../platform/Os.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellscalingapi.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#else // Linux: GDI+ поверх QPainter, окно — layer-shell, открывается сочетанием KDE (см. qt/linux)
#include "../platform/Os.h"
#include "../qt/linux/GdiPlus.h"
#include "../qt/linux/WinShim.h"
#endif

#include "../third_party/nlohmann/json.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#ifdef _WIN32
#pragma comment(lib, "Shcore.lib")
#endif

using namespace Gdiplus;
using PieMenu::Node;

namespace {
    constexpr ULONG_PTR kMarker = 0x5A415649;  // «ZAVI»: свои нажатия хук пропускает
    constexpr UINT kHoldMs = 280;               // столько держать среднюю кнопку
    constexpr UINT kOpenMsg = WM_APP + 1, kClickMsg = WM_APP + 2, kReleaseMsg = WM_APP + 3, kPickMsg = WM_APP + 4,
                   kCloseMsg = WM_APP + 5, kPreviewMsg = WM_APP + 6, kBackMsg = WM_APP + 7, kDownMsg = WM_APP + 8, kWheelMsg = WM_APP + 9;
    constexpr float kPi = 3.14159265f;
    constexpr int kCenter = -2;                  // «наведено на середину»: колесо — громкость, щелчок — пауза/играть
    constexpr int kPrev = -3, kNext = -4, kUp = -5; // тонкое кольцо у середины: прошлый трек, следующий, наверх из папки

    // ---------------------------------------------------------------- дерево пунктов (pie.json)
    std::mutex g_treeMutex;
    Node g_root;
    bool g_loaded = false, g_haveFile = false;

    std::wstring TreeFile() { return Text::DataFile(L"pie.json"); }

    nlohmann::json ToJson(const Node& n) {
        nlohmann::json j = { { "kind", n.kind }, { "name", n.name } };
        if (!n.target.empty()) j["target"] = n.target;
        if (n.kind == "folder") {
            j["items"] = nlohmann::json::array();
            for (const auto& c : n.items) j["items"].push_back(ToJson(c));
        }
        return j;
    }
    Node FromJson(const nlohmann::json& j, int depth = 0) {
        Node n;
        n.kind = j.value("kind", "app");
        n.name = j.value("name", "");
        n.target = j.value("target", "");
        if (depth < 32 && j.contains("items") && j["items"].is_array())
            for (const auto& c : j["items"]) n.items.push_back(FromJson(c, depth + 1));
        return n;
    }

    void LoadLocked() {
        g_loaded = true;
        g_root = Node{ "folder", "root" };
        std::ifstream in(Os::FsPath(TreeFile()), std::ios::binary);
        if (in) {
            try { g_root = FromJson(nlohmann::json::parse(in)); g_root.kind = "folder"; g_haveFile = true; return; }
            catch (...) { Log::Write("круговое меню: pie.json не читается — начинаю заново"); }
        }
        // прошлый вариант хранил список в настройках: [pie] apps через «|»
        const std::string list = Config::Value("pie", "apps", "");
        size_t from = 0;
        while (from < list.size()) {
            const size_t bar = list.find('|', from);
            const std::string name = Text::Trim(list.substr(from, bar == std::string::npos ? std::string::npos : bar - from));
            if (!name.empty()) g_root.items.push_back(Node{ "app", name });
            if (bar == std::string::npos) break;
            from = bar + 1;
        }
        g_haveFile = !g_root.items.empty();
    }

    Node RootCopy() {
        std::lock_guard lock(g_treeMutex);
        if (!g_loaded) LoadLocked();
        static bool s_guessed = false;
        if (!g_haveFile && g_root.items.empty() && !s_guessed && !Launcher::AppNames().empty()) // своего набора ещё нет — частые программы, какие нашлись в «Пуске» (один раз)
            if ((s_guessed = true))
            for (const char* guess : { "Проводник", "Steam", "Discord", "Telegram", "Яндекс Музыка", "Google Chrome", "Microsoft Edge", "Spotify" }) {
                const auto r = Launcher::Find(guess);
                if (r.found && std::none_of(g_root.items.begin(), g_root.items.end(), [&](const Node& n) { return n.name == r.name; })) g_root.items.push_back(Node{ "app", r.name });
                if (g_root.items.size() >= 6) break;
            }
        return g_root;
    }

    const Node* Level(const Node& root, const std::vector<int>& path) {
        const Node* n = &root;
        for (int i : path) {
            if (i < 0 || i >= static_cast<int>(n->items.size()) || n->items[i].kind != "folder") return nullptr;
            n = &n->items[i];
        }
        return n;
    }

    // ---------------------------------------------------------------- значки программ
    struct Icon { std::vector<uint32_t> px; std::unique_ptr<Bitmap> bmp; };
    using IconCache = std::map<std::string, std::unique_ptr<Icon>>;

#ifdef _WIN32
    std::unique_ptr<Icon> LoadIcon(const Node& n, int size) {
        const std::wstring target = n.kind == "app" ? Launcher::TargetOf(n.name) : n.kind == "path" ? Text::ToWide(n.target) : L"";
        if (target.empty()) return nullptr;
        IShellItemImageFactory* factory = nullptr;
        if (FAILED(SHCreateItemFromParsingName(target.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return nullptr;
        HBITMAP hb = nullptr;
        const HRESULT hr = factory->GetImage(SIZE{ size, size }, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &hb);
        factory->Release();
        if (FAILED(hr) || !hb) return nullptr;
        BITMAP bm{};
        GetObjectW(hb, sizeof(bm), &bm);
        const int w = bm.bmWidth, h = std::abs(bm.bmHeight);
        if (w <= 0 || h <= 0) { DeleteObject(hb); return nullptr; }
        auto icon = std::make_unique<Icon>();
        icon->px.resize(static_cast<size_t>(w) * h);
        BITMAPINFO bi{};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
        HDC dc = GetDC(nullptr);
        GetDIBits(dc, hb, 0, h, icon->px.data(), &bi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        DeleteObject(hb);
        if (std::none_of(icon->px.begin(), icon->px.end(), [](uint32_t p) { return (p >> 24) != 0; }))
            for (auto& p : icon->px) p |= 0xFF000000;
        icon->bmp = std::make_unique<Bitmap>(w, h, w * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(icon->px.data()));
        return icon;
    }
#else
    std::unique_ptr<Icon> LoadIcon(const Node& n, int size) { // программа — значок из .desktop, файл — по типу из темы значков
        const std::wstring target = n.kind == "app" ? Launcher::TargetOf(n.name) : n.kind == "path" ? Text::ToWide(n.target) : L"";
        auto icon = std::make_unique<Icon>();
        int w = 0, h = 0;
        if (target.empty() || !ShimIcon(target, size, icon->px, w, h) || w <= 0 || h <= 0) return nullptr;
        icon->bmp = std::make_unique<Bitmap>(w, h, w * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(icon->px.data()));
        return icon;
    }
#endif

    Icon* IconFor(IconCache& cache, const Node& n, int size) {
        const std::string key = n.kind + "|" + n.name + "|" + n.target;
        auto it = cache.find(key);
        if (it != cache.end() && it->second) return it->second.get();
        // не нашёлся — пробуем снова, но не чаще раза в 4 с: при запуске список «Пуска» ещё собирается, и значков сначала нет
        thread_local std::map<std::string, ULONGLONG> failedAt;
        const ULONGLONG now = GetTickCount64();
        if (it != cache.end() && now - failedAt[key] < 4000) return nullptr;
        auto icon = LoadIcon(n, size);
        if (!icon) failedAt[key] = now;
        Icon* raw = icon.get();
        cache[key] = std::move(icon);
        return raw;
    }

    // ---------------------------------------------------------------- рисование
    float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
    float EaseOut(float t) { t = Clamp01(t); return 1.0f - std::pow(1.0f - t, 4.0f); } // quart: мягкий разгон и долгое «дотягивание»
    float EaseBack(float t) { t = Clamp01(t); const float c = 0.7f; /* лёгкий, едва заметный перелёт */ return 1.0f + (c + 1.0f) * std::pow(t - 1.0f, 3.0f) + c * std::pow(t - 1.0f, 2.0f); }

    float Bubble(float s) { return 25.0f * s; }   // радиус кружка
    float Hub(float s) { return 24.0f * s; }      // середина: громкость и пауза
    float Inner(float s) { return 17.0f * s; }    // ширина кольца «назад / далее» вокруг середины
    float RingFor(size_t n, float s) { return (std::max)(92.0f * s, n * Bubble(s) * 2.35f / (2.0f * kPi)); } // больше пунктов — шире круг
    float Extent(size_t n, float s) { return RingFor(n, s) + Bubble(s) * 1.25f + 36.0f * s; } // половина стороны окна

    PointF ItemPos(int i, size_t n, REAL cx, REAL cy, float radius, float spin = 0.0f) {
        const float a = -kPi / 2 + i * 2.0f * kPi / static_cast<float>(n ? n : 1) + spin;
        return PointF(cx + std::cos(a) * radius, cy + std::sin(a) * radius);
    }

    Color Lerp(const Color& a, const Color& b, float t) {
        t = Clamp01(t);
        auto m = [&](BYTE x, BYTE y) { return static_cast<BYTE>(x + (y - x) * t); };
        return Color(m(a.GetA(), b.GetA()), m(a.GetR(), b.GetR()), m(a.GetG(), b.GetG()), m(a.GetB(), b.GetB()));
    }
    Color Fade(const Color& c, float a) { return Color(static_cast<BYTE>(c.GetA() * Clamp01(a)), c.GetR(), c.GetG(), c.GetB()); }
    const Color kLight(226, 250, 249, 252), kDark(238, 22, 20, 27), kInkDark(255, 24, 22, 30), kInkLight(255, 250, 250, 252);

    struct RPen : Pen {
        RPen(const Color& c, REAL w) : Pen(c, w) { SetStartCap(LineCapRound); SetEndCap(LineCapRound); SetLineJoin(LineJoinRound); }
    };

    void Label(Graphics& g, const std::wstring& text, REAL size, const RectF& box, const Color& color, bool shadow) {
        thread_local std::unique_ptr<FontFamily> family;
        thread_local std::map<int, std::unique_ptr<Font>> fonts;
        if (!family) family = std::make_unique<FontFamily>(L"Segoe UI Semibold");
        auto& slot = fonts[static_cast<int>(size * 4)];
        if (!slot) slot = std::make_unique<Font>(family.get(), size, FontStyleRegular, UnitPixel);
        Font& font = *slot;
        StringFormat f;
        f.SetAlignment(StringAlignmentCenter);
        f.SetLineAlignment(StringAlignmentCenter);
        f.SetTrimming(StringTrimmingEllipsisCharacter);
        if (shadow) { // подпись висит прямо над чем угодно — мягкая тень, чтобы читалась на любом фоне
            for (int k = 0; k < 2; ++k) {
                SolidBrush sb(Color(static_cast<BYTE>(color.GetA() * (k ? 0.45f : 0.25f)), 0, 0, 0));
                RectF b = box;
                b.Offset(0, size * (k ? 0.06f : 0.12f));
                g.DrawString(text.c_str(), -1, &font, b, &f, &sb);
            }
        }
        SolidBrush b(color);
        g.DrawString(text.c_str(), -1, &font, box, &f, &b);
    }

    // Простые значки для папки, сайта, файла и середины — тонкими линиями
    void Glyph(Graphics& g, const std::string& kind, PointF p, REAL r, const Color& c) {
        RPen pen(c, r * 0.09f);
        const REAL u = r * 0.42f;
        if (kind == "folder") {
            GraphicsPath path;
            path.AddLine(p.X - u, p.Y - u * 0.55f, p.X - u * 0.25f, p.Y - u * 0.55f);
            path.AddLine(p.X - u * 0.25f, p.Y - u * 0.55f, p.X - u * 0.05f, p.Y - u * 0.3f);
            path.AddLine(p.X - u * 0.05f, p.Y - u * 0.3f, p.X + u, p.Y - u * 0.3f);
            path.AddLine(p.X + u, p.Y - u * 0.3f, p.X + u, p.Y + u * 0.7f);
            path.AddLine(p.X + u, p.Y + u * 0.7f, p.X - u, p.Y + u * 0.7f);
            path.CloseFigure();
            g.DrawPath(&pen, &path);
        } else if (kind == "site") {
            g.DrawEllipse(&pen, p.X - u, p.Y - u, u * 2, u * 2);
            g.DrawEllipse(&pen, p.X - u * 0.42f, p.Y - u, u * 0.84f, u * 2);
            g.DrawLine(&pen, p.X - u, p.Y, p.X + u, p.Y);
        } else if (kind == "path") {
            PointF doc[] = { { p.X - u * 0.7f, p.Y - u }, { p.X + u * 0.25f, p.Y - u }, { p.X + u * 0.7f, p.Y - u * 0.55f }, { p.X + u * 0.7f, p.Y + u }, { p.X - u * 0.7f, p.Y + u } };
            g.DrawPolygon(&pen, doc, 5);
        } else if (kind == "close") {
            const REAL d = u * 0.55f;
            g.DrawLine(&pen, p.X - d, p.Y - d, p.X + d, p.Y + d);
            g.DrawLine(&pen, p.X + d, p.Y - d, p.X - d, p.Y + d);
        } else if (kind == "play") {
            const PointF tri[] = { { p.X - u * 0.45f, p.Y - u * 0.7f }, { p.X + u * 0.75f, p.Y }, { p.X - u * 0.45f, p.Y + u * 0.7f } };
            SolidBrush b(c);
            g.FillPolygon(&b, tri, 3);
        } else if (kind == "pause") {
            SolidBrush b(c);
            g.FillRectangle(&b, p.X - u * 0.55f, p.Y - u * 0.65f, u * 0.38f, u * 1.3f);
            g.FillRectangle(&b, p.X + u * 0.17f, p.Y - u * 0.65f, u * 0.38f, u * 1.3f);
        } else if (kind == "next" || kind == "prev") {
            const REAL k = kind == "next" ? 1.0f : -1.0f;
            const PointF tri[] = { { p.X - k * u * 0.6f, p.Y - u * 0.55f }, { p.X + k * u * 0.25f, p.Y }, { p.X - k * u * 0.6f, p.Y + u * 0.55f } };
            SolidBrush b(c);
            g.FillPolygon(&b, tri, 3);
            g.FillRectangle(&b, k > 0 ? p.X + u * 0.3f : p.X - u * 0.48f, p.Y - u * 0.55f, u * 0.18f, u * 1.1f);
        } else if (kind == "sys:brightness") { // солнце
            g.DrawEllipse(&pen, p.X - u * 0.42f, p.Y - u * 0.42f, u * 0.84f, u * 0.84f);
            for (int k = 0; k < 8; ++k) {
                const REAL a = k * kPi / 4, c0 = std::cos(a), s0 = std::sin(a);
                g.DrawLine(&pen, p.X + c0 * u * 0.68f, p.Y + s0 * u * 0.68f, p.X + c0 * u, p.Y + s0 * u);
            }
        } else if (kind == "sys:mic") {
            g.DrawLine(&pen, p.X, p.Y - u * 0.75f, p.X, p.Y + u * 0.05f);
            RPen fat(c, u * 0.5f);
            g.DrawLine(&fat, p.X, p.Y - u * 0.55f, p.X, p.Y - u * 0.1f);
            g.DrawArc(&pen, p.X - u * 0.55f, p.Y - u * 0.7f, u * 1.1f, u * 1.1f, 20.0f, 140.0f);
            g.DrawLine(&pen, p.X, p.Y + u * 0.42f, p.X, p.Y + u * 0.75f);
            g.DrawLine(&pen, p.X - u * 0.35f, p.Y + u * 0.75f, p.X + u * 0.35f, p.Y + u * 0.75f);
        } else if (kind == "sys:wifi") {
            for (int k = 1; k <= 3; ++k) {
                const REAL rr = u * 0.36f * k;
                g.DrawArc(&pen, p.X - rr, p.Y + u * 0.55f - rr, rr * 2, rr * 2, 225.0f, 90.0f);
            }
            SolidBrush dot(c);
            g.FillEllipse(&dot, p.X - u * 0.11f, p.Y + u * 0.44f, u * 0.22f, u * 0.22f);
        } else if (kind == "sys:bluetooth") {
            const PointF pts[] = { { p.X - u * 0.45f, p.Y - u * 0.4f }, { p.X + u * 0.45f, p.Y + u * 0.4f }, { p.X, p.Y + u * 0.85f }, { p.X, p.Y - u * 0.85f },
                                   { p.X + u * 0.45f, p.Y - u * 0.4f }, { p.X - u * 0.45f, p.Y + u * 0.4f } };
            g.DrawLines(&pen, pts, 6);
        } else if (kind == "sys:nightlight") { // месяц
            GraphicsPath m;
            m.AddArc(p.X - u * 0.7f, p.Y - u * 0.7f, u * 1.4f, u * 1.4f, 60.0f, 260.0f);
            m.AddArc(p.X - u * 0.25f, p.Y - u * 0.85f, u * 1.1f, u * 1.1f, 245.0f, -230.0f);
            m.CloseFigure();
            g.DrawPath(&pen, &m);
        } else if (kind == "sys:dnd") { // колокольчик
            GraphicsPath b;
            b.AddArc(p.X - u * 0.5f, p.Y - u * 0.7f, u, u, 180.0f, 180.0f);
            b.AddLine(p.X + u * 0.5f, p.Y - u * 0.2f, p.X + u * 0.62f, p.Y + u * 0.45f);
            b.AddLine(p.X + u * 0.62f, p.Y + u * 0.45f, p.X - u * 0.62f, p.Y + u * 0.45f);
            b.CloseFigure();
            g.DrawPath(&pen, &b);
            g.DrawLine(&pen, p.X - u * 0.15f, p.Y + u * 0.7f, p.X + u * 0.15f, p.Y + u * 0.7f);
        } else if (kind == "cmd") { // своя настройка: шестерёнка
            g.DrawEllipse(&pen, p.X - u * 0.32f, p.Y - u * 0.32f, u * 0.64f, u * 0.64f);
            for (int k = 0; k < 6; ++k) {
                const REAL a = k * kPi / 3, c0 = std::cos(a), s0 = std::sin(a);
                g.DrawLine(&pen, p.X + c0 * u * 0.55f, p.Y + s0 * u * 0.55f, p.X + c0 * u * 0.85f, p.Y + s0 * u * 0.85f);
            }
            g.DrawEllipse(&pen, p.X - u * 0.62f, p.Y - u * 0.62f, u * 1.24f, u * 1.24f);
        } else if (kind == "up") {
            const REAL d = u * 0.5f;
            g.DrawLine(&pen, p.X - d, p.Y + d * 0.4f, p.X, p.Y - d * 0.4f);
            g.DrawLine(&pen, p.X, p.Y - d * 0.4f, p.X + d, p.Y + d * 0.4f);
        } else if (kind == "back") {
            const REAL d = u * 0.6f;
            g.DrawLine(&pen, p.X - d, p.Y, p.X + d, p.Y);
            g.DrawLine(&pen, p.X - d, p.Y, p.X - d * 0.2f, p.Y - d * 0.75f);
            g.DrawLine(&pen, p.X - d, p.Y, p.X - d * 0.2f, p.Y + d * 0.75f);
        }
    }

    struct SysState { SysCtl::Info info; bool read = false; }; // системный пункт: что узнали у системы

    struct Frame {
        const std::vector<Node>* items = nullptr;
        const std::vector<float>* hoverT = nullptr;
        float centerT = 0;       // середина под мышкой
        float prevT = 0, nextT = 0, upT = 0; // кнопки кольца под мышкой
        int volume = -1;         // громкость 0…100 (-1 — не знаем)
        float volFlash = 0;      // только что крутили колесо — в середине проценты вместо значка
        bool playing = false, hasTrack = false;
        std::wstring track;      // «Исполнитель — Название» для подписи над кругом
        const std::vector<SysState>* sys = nullptr; // состояние системных пунктов (по номеру пункта)
        int lit = -1, picked = -1;
        float openT = 1, closeT = 0;
        bool nested = false;     // внутри папки — в середине «назад»
        bool label = true;
    };

    // Как на её примере: никакой подложки и рамок — только светлые кружки с мягкой тенью; выбранный — тёмный
    void DrawLevel(Graphics& g, REAL cx, REAL cy, float s, IconCache& icons, const Frame& f) {
        const auto& items = *f.items;
        const size_t n = items.size();
        const REAL ring = RingFor(n, s);
        const bool closing = f.closeT > 0;
        const float shown = EaseOut(f.openT * 1.6f) * (1.0f - EaseOut(f.closeT));

        // появление: волна-кольцо от середины, кружки вылетают по спирали (закручиваясь к своему месту) и чуть «пружинят»
        const float ripple = Clamp01(f.openT / 0.75f);
        if (!closing && ripple < 1.0f) {
            Pen wave(Color(static_cast<BYTE>(90 * (1.0f - ripple)), 255, 255, 255), s * (3.0f - 2.0f * ripple));
            const REAL wr = Hub(s) + (ring + Bubble(s) * 0.6f - Hub(s)) * EaseOut(ripple);
            g.DrawEllipse(&wave, cx - wr, cy - wr, wr * 2, wr * 2);
        }
        for (int i = 0; i < static_cast<int>(n); ++i) {
            const float local = Clamp01((f.openT - i * 0.05f) / 0.8f);
            const float h = f.hoverT ? (*f.hoverT)[i] : 0.0f;
            float radius = ring * EaseBack(local), spin = -0.9f * (1.0f - EaseOut(local));
            float scale = (0.3f + 0.7f * EaseBack(local)) * (1.0f + 0.1f * h), alpha = EaseOut(local * 1.6f);
            if (closing) { // исчезание: выбранный «вспыхивает» и тает, остальные затягиваются в середину по спирали
                const float c = EaseOut(f.closeT), cin = Clamp01(f.closeT) * Clamp01(f.closeT);
                if (i == f.picked) { scale *= 1.0f + 0.4f * c; alpha *= 1.0f - c; }
                else { radius *= 1.0f - 0.75f * cin; spin += 0.8f * cin; scale *= 1.0f - 0.55f * cin; alpha *= 1.0f - EaseOut(f.closeT * 1.3f); }
            }
            if (alpha <= 0.01f) continue;
            const PointF p = ItemPos(i, n, cx, cy, radius, spin);
            if (closing && i == f.picked) { // кольцо от выбранного
                const float c = EaseOut(f.closeT);
                Pen pop(Color(static_cast<BYTE>(140 * (1.0f - c)), 255, 255, 255), s * 2.0f);
                const REAL pr = Bubble(s) * (1.0f + 0.9f * c);
                g.DrawEllipse(&pop, p.X - pr, p.Y - pr, pr * 2, pr * 2);
            }
            const REAL r = Bubble(s) * scale;
            for (int k = 2; k >= 1; --k) { // мягкая тень под кружком
                SolidBrush sh(Color(static_cast<BYTE>((k == 1 ? 34 : 14) * alpha), 0, 0, 0));
                const REAL sr = r + s * (k == 1 ? 1.5f : 5.0f);
                g.FillEllipse(&sh, p.X - sr, p.Y - sr + s * 3.0f, sr * 2, sr * 2);
            }
            const Node& node = items[i];
            const SysCtl::Info* st = node.kind == "sys" && f.sys && i < static_cast<int>(f.sys->size()) && (*f.sys)[i].read ? &(*f.sys)[i].info : nullptr;
            const float off = st && (!st->available || (!st->on && st->canToggle)) ? 0.45f : 1.0f; // нет на компьютере или выключено — бледнее
            SolidBrush fill(Fade(Lerp(kLight, kDark, h), alpha * (0.55f + 0.45f * off)));
            g.FillEllipse(&fill, p.X - r, p.Y - r, r * 2, r * 2);
            if (st && st->available && st->hasLevel && st->level >= 0) { // уровень — дугой по краю кружка
                const REAL lr = r + s * 3.5f;
                RPen trackPen(Color(static_cast<BYTE>(60 * alpha), 255, 255, 255), s * 2.4f);
                g.DrawEllipse(&trackPen, p.X - lr, p.Y - lr, lr * 2, lr * 2);
                if (st->level > 0) {
                    RPen lvl(Color(static_cast<BYTE>(255 * alpha), 138, 108, 255), s * 2.4f);
                    g.DrawArc(&lvl, p.X - lr, p.Y - lr, lr * 2, lr * 2, -90.0f, 3.6f * st->level);
                }
            }
            if (node.kind == "sys" || node.kind == "cmd") {
                Glyph(g, node.kind == "sys" ? "sys:" + node.target : "cmd", p, r, Fade(Lerp(kInkDark, kInkLight, h), alpha * off));
                if (node.kind == "sys" && st && st->available && !st->on && st->canToggle) { // выключено — косая черта
                    RPen slash(Fade(Lerp(kInkDark, kInkLight, h), alpha * 0.8f), r * 0.08f);
                    g.DrawLine(&slash, p.X - r * 0.42f, p.Y + r * 0.42f, p.X + r * 0.42f, p.Y - r * 0.42f);
                }
                continue;
            }
            Icon* icon = node.kind == "app" || node.kind == "path" ? IconFor(icons, node, static_cast<int>(64 * s)) : nullptr;
            if (icon && icon->bmp) {
                const REAL is = r * 1.15f;
                ImageAttributes ia;
                ColorMatrix cm = { { { 1, 0, 0, 0, 0 }, { 0, 1, 0, 0, 0 }, { 0, 0, 1, 0, 0 }, { 0, 0, 0, alpha, 0 }, { 0, 0, 0, 0, 1 } } };
                ia.SetColorMatrix(&cm);
                g.DrawImage(icon->bmp.get(), RectF(p.X - is * 0.5f, p.Y - is * 0.5f, is, is), 0, 0, static_cast<REAL>(icon->bmp->GetWidth()),
                            static_cast<REAL>(icon->bmp->GetHeight()), UnitPixel, &ia);
            } else if (node.kind == "app") {
                Label(g, Text::ToWide(node.name).substr(0, 1), r * 0.85f, RectF(p.X - r, p.Y - r, r * 2, r * 2), Fade(Lerp(kInkDark, kInkLight, h), alpha), false);
            } else Glyph(g, node.kind, p, r, Fade(Lerp(kInkDark, kInkLight, h), alpha));
        }

        // кольцо у середины: слева «прошлый трек», справа «следующий», сверху (в папке) — «наверх»
        const float grow = (0.4f + 0.6f * EaseBack(f.openT * 1.4f)) * (1.0f - 0.6f * EaseOut(f.closeT));
        {
            const REAL ro = (Hub(s) + Inner(s)) * grow, rm = (Hub(s) + Inner(s) * 0.5f) * grow;
            SolidBrush ringFill(Fade(Color(150, 250, 249, 252), shown));
            g.FillEllipse(&ringFill, cx - ro, cy - ro, ro * 2, ro * 2);
            const auto button = [&](const char* glyph, PointF at, float t, float dim) {
                if (t > 0.01f) { SolidBrush hl(Fade(kDark, shown * t)); const REAL hr = Inner(s) * 0.62f * grow; g.FillEllipse(&hl, at.X - hr, at.Y - hr, hr * 2, hr * 2); }
                Glyph(g, glyph, at, Inner(s) * 0.95f * grow, Fade(Lerp(kInkDark, kInkLight, t), shown * dim));
            };
            const float media = f.hasTrack ? 0.9f : 0.35f;
            button("prev", PointF(cx - rm, cy), f.prevT, media);
            button("next", PointF(cx + rm, cy), f.nextT, media);
            if (f.nested) button("up", PointF(cx, cy - rm), f.upT, 0.9f);
        }
        // середина: громкость дугой по краю, внутри — пауза/играть (пока крутят колесо — проценты)
        const REAL hub = Hub(s) * grow * (1.0f + 0.06f * f.centerT);
        SolidBrush hubFill(Fade(Lerp(Color(235, 250, 249, 252), kDark, f.centerT), shown));
        g.FillEllipse(&hubFill, cx - hub, cy - hub, hub * 2, hub * 2);
        if (f.volume >= 0) {
            const REAL vr = hub - s * 3.0f;
            RPen track(Fade(Lerp(Color(40, 24, 22, 30), Color(60, 250, 250, 252), f.centerT), shown), s * 2.6f);
            g.DrawEllipse(&track, cx - vr, cy - vr, vr * 2, vr * 2);
            if (f.volume > 0) {
                RPen level(Fade(Color(255, 138, 108, 255), shown), s * 2.6f);
                g.DrawArc(&level, cx - vr, cy - vr, vr * 2, vr * 2, -90.0f, 360.0f * f.volume / 100.0f);
            }
        }
        const Color ink = Fade(Lerp(kInkDark, kInkLight, f.centerT), shown * 0.9f);
        if (f.volFlash > 0.01f && f.volume >= 0)
            Label(g, std::to_wstring(f.volume), s * 13.0f, RectF(cx - hub, cy - hub, hub * 2, hub * 2), Fade(ink, f.volFlash), false);
        if (f.volFlash < 0.99f) Glyph(g, f.playing ? "pause" : "play", PointF(cx, cy), hub * 1.1f, Fade(ink, 1.0f - f.volFlash));

        // подпись выбранного — над кругом, без плашки
        if (f.label && (f.lit == kCenter || f.lit == kPrev || f.lit == kNext) && !f.track.empty()) {
            const REAL top = cy - ring - Bubble(s) - s * 24.0f;
            Label(g, f.track, s * 13.0f, RectF(cx - ring - Bubble(s), top - s * 12.0f, (ring + Bubble(s)) * 2, s * 24.0f), Fade(kInkLight, shown * (std::max)(f.centerT, (std::max)(f.prevT, f.nextT))), true);
        } else if (f.label && f.lit >= 0 && f.lit < static_cast<int>(n)) {
            const float la = shown * (f.hoverT ? (*f.hoverT)[f.lit] : 1.0f);
            const REAL top = cy - ring - Bubble(s) - s * 24.0f;
            std::wstring caption = Text::ToWide(items[f.lit].name);
            if (items[f.lit].kind == "sys" && f.sys && f.lit < static_cast<int>(f.sys->size()) && (*f.sys)[f.lit].read) {
                const SysCtl::Info& st = (*f.sys)[f.lit].info;
                if (!st.available) caption += L" · " + Text::ToWide(Lang::Tr("нет на этом компьютере"));
                else if (st.hasLevel && st.level >= 0) caption += L" · " + std::to_wstring(st.level) + L"%" + (st.on ? L"" : L" · " + Text::ToWide(Lang::Tr("выкл")));
                else if (st.canToggle) caption += L" · " + Text::ToWide(Lang::Tr(st.on ? "вкл" : "выкл"));
                else caption += L" · " + Text::ToWide(Lang::Tr("откроет настройки"));
            }
            Label(g, caption, s * 13.0f, RectF(cx - ring - Bubble(s), top - s * 12.0f, (ring + Bubble(s)) * 2, s * 24.0f), Fade(kInkLight, la), true);
        } else if (f.label && n == 0) {
            Label(g, Text::ToWide(Lang::Tr("Добавь программы в настройках")), s * 14.0f, RectF(cx - s * 160, cy - Hub(s) - s * 40, s * 320, s * 24), Fade(kInkLight, shown), true);
        }
    }

    // ---------------------------------------------------------------- само меню (свой поток)
    enum class St { Idle, Pending, Open, Closing };
    std::atomic<St> g_state{ St::Idle }; // хуки мыши — в своём потоке, рисование — в своём: кадр меню не задерживает курсор
    HWND g_hwnd = nullptr;
#ifdef _WIN32
    HHOOK g_mouseHook = nullptr, g_keyHook = nullptr;
#endif
    POINT g_down{};
    bool g_eatLeftUp = false, g_eatRightUp = false, g_eatMiddleUp = false;
    std::atomic<bool> g_enabled{ true }, g_fullscreen{ false };
    std::atomic<bool> g_fromDrag{ false }; // открыли рывком мыши — отпускание выбирает сразу
    std::atomic<bool> g_treeDirty{ true };  // пункты поменяли — заранее загрузить значки
    // сочетание, которым открывается меню (см. PieMenu.h)
    // несколько сочетаний ([pie] trigger через «;»), любое открывает меню
    constexpr int kMaxTrig = 8;
    std::atomic<int> g_tMods[kMaxTrig], g_tCode[kMaxTrig], g_tCount{ 1 };
    std::atomic<char> g_tKind[kMaxTrig];
    bool MouseTrigger(int button, int mods) { for (int i = 0; i < g_tCount; ++i) if (g_tKind[i] == 'm' && g_tCode[i] == button && (mods < 0 || g_tMods[i] == mods)) return true; return false; }
    bool KeyTrigger(int vk, int mods) { for (int i = 0; i < g_tCount; ++i) if (g_tKind[i] == 'k' && g_tCode[i] == vk && (mods < 0 || g_tMods[i] == mods)) return true; return false; }
    std::atomic<int> g_heldButton{ 0 };   // какая кнопка мыши сейчас держит меню (1…5)
    std::atomic<bool> g_keyOpened{ false }; // открыли клавишей — отпускание клавиши выбирает
    std::atomic<bool> g_tapOpen{ false };   // [pie] tap_open: короткое нажатие (касание тачпада тремя пальцами) тоже открывает меню
    std::atomic<ULONGLONG> g_downTick{ 0 };
    bool g_eatUp[6] = {};                 // отпускание этих кнопок мыши проглотить (нажатие уже съели)
    std::atomic<bool> g_capture{ false };
    std::mutex g_captureMutex;
    std::string g_captured;
    bool g_capturedReady = false;

#ifdef _WIN32
    int Mods() {
        int m = 0;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) m |= 1;
        if (GetAsyncKeyState(VK_MENU) & 0x8000) m |= 2;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000) m |= 4;
        if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) m |= 8;
        return m;
    }
    bool IsModifierKey(DWORD vk) {
        return vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
               vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_LWIN || vk == VK_RWIN;
    }
    // кнопка мыши из сообщения хука: 1 левая, 2 правая, 3 колёсико, 4/5 боковые; down — нажатие или отпускание
    int ButtonOf(WPARAM wp, const MSLLHOOKSTRUCT* m, bool& down) {
        down = wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN || wp == WM_MBUTTONDOWN || wp == WM_XBUTTONDOWN;
        if (wp == WM_LBUTTONDOWN || wp == WM_LBUTTONUP) return 1;
        if (wp == WM_RBUTTONDOWN || wp == WM_RBUTTONUP) return 2;
        if (wp == WM_MBUTTONDOWN || wp == WM_MBUTTONUP) return 3;
        if (wp == WM_XBUTTONDOWN || wp == WM_XBUTTONUP) return HIWORD(m->mouseData) == XBUTTON1 ? 4 : 5;
        return 0;
    }
#endif

    void ParseTrigger(const std::string& list) {
        int n = 0;
        size_t from = 0;
        while (from <= list.size() && n < kMaxTrig) {
            const size_t semi = list.find(';', from);
            const std::string t = list.substr(from, semi == std::string::npos ? std::string::npos : semi - from);
            int mods = 0, code = 3;
            char kind = 'm';
            if (std::sscanf(t.c_str(), "%d|%c|%d", &mods, &kind, &code) == 3 && (kind == 'm' || kind == 'k') && !(kind == 'm' && (code < 1 || code > 5)) &&
                !(kind == 'm' && code == 1 && mods == 0)) { // просто левая кнопка — нельзя: ей кликают всё
                g_tMods[n] = mods; g_tKind[n] = kind; g_tCode[n] = code;
                ++n;
            }
            if (semi == std::string::npos) break;
            from = semi + 1;
        }
        if (n == 0) { g_tMods[0] = 0; g_tKind[0] = 'm'; g_tCode[0] = 3; n = 1; }
        g_tCount = n;
    }

    IconCache g_icons;              // значки для меню (у картинки в настройках — свои: другой поток)
    Node g_tree;                    // копия дерева на время показа
    std::vector<int> g_path;        // в какой папке сейчас
    std::vector<Node> g_items;      // пункты этой папки
    std::vector<float> g_hoverT;
    float g_centerT = 0, g_prevT = 0, g_nextT = 0, g_upT = 0;
    int g_hover = -1, g_picked = -1;
    // громкость: читаем при открытии, колесо меняет сразу на экране, а в систему уходит в фоне (последнее значение)
    std::atomic<int> g_volume{ -1 }, g_volWant{ -1 };
    std::atomic<bool> g_volBusy{ false };
    double g_volAt = -10;                 // когда крутили колесо — показать проценты
    MediaNow::Track g_media;              // что играет (обновляется раз в ~0,3 с, пока меню открыто)
    // системные пункты уровня: состояние читается в фоне (система может отвечать десятки миллисекунд)
    std::mutex g_sysMutex;
    std::vector<SysState> g_sys;
    std::atomic<unsigned> g_sysGen{ 0 };  // меняется при смене уровня — опоздавшие ответы старого уровня не пишем
    std::map<int, int> g_sysWant;         // колесо над регулятором: номер пункта → желаемый уровень (в систему — в фоне)
    std::atomic<bool> g_sysBusy{ false };

    void ReadSys(int index, SysCtl::Kind kind, unsigned gen) {
        std::thread([index, kind, gen] {
            const SysCtl::Info info = SysCtl::Read(kind);
            std::lock_guard lock(g_sysMutex);
            if (gen != g_sysGen || index >= static_cast<int>(g_sys.size())) return;
            if (g_sysWant.count(index)) return; // пока крутят колесо — не сбивать уровень на экране
            g_sys[index].info = info;
            g_sys[index].read = true;
        }).detach();
    }
    void ReadAllSys(const std::vector<Node>& items) {
        const unsigned gen = ++g_sysGen;
        {
            std::lock_guard lock(g_sysMutex);
            g_sys.assign(items.size(), SysState{});
            g_sysWant.clear();
        }
        for (int i = 0; i < static_cast<int>(items.size()); ++i)
            if (items[i].kind == "sys") ReadSys(i, SysCtl::FromName(items[i].target), gen);
    }
    double g_mediaAt = -10;
    POINT g_center{};
    int g_winX = 0, g_winY = 0, g_w = 0, g_h = 0;
    float g_s = 1.0f;
    double g_openAt = 0, g_closeAt = 0, g_lastFrame = 0;
#ifdef _WIN32
    HDC g_dc = nullptr;
    HBITMAP g_bitmap = nullptr;
#else
    std::vector<uint32_t> g_buffer;
    double g_waitAt = 0;            // ждём, где мышь (Wayland скажет, когда окно встанет под неё)
#endif
    void* g_bits = nullptr;
    std::string g_dumpFile;         // DevProbe: сохранить кадр
    int g_dumpHover = -1;

    double Now() {
        static LARGE_INTEGER f{};
        if (!f.QuadPart) QueryPerformanceFrequency(&f);
        LARGE_INTEGER c{};
        QueryPerformanceCounter(&c);
        return static_cast<double>(c.QuadPart) / f.QuadPart;
    }

#ifdef _WIN32
    void Resize(int w, int h) {
        if (w == g_w && h == g_h && g_bits) return;
        if (g_bitmap) DeleteObject(g_bitmap);
        if (!g_dc) g_dc = CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        info.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
        g_bitmap = CreateDIBSection(g_dc, &info, DIB_RGB_COLORS, &g_bits, nullptr, 0);
        SelectObject(g_dc, g_bitmap);
        g_w = w;
        g_h = h;
    }
#else
    void Resize(int w, int h) {
        if (w == g_w && h == g_h && g_bits) return;
        g_buffer.assign(static_cast<size_t>(w) * h, 0);
        g_bits = g_buffer.data();
        g_w = w;
        g_h = h;
    }
#endif

    int HoverAt(POINT cursor) {
        const float dx = static_cast<float>(cursor.x - g_center.x), dy = static_cast<float>(cursor.y - g_center.y);
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist < Hub(g_s) * 1.05f) return kCenter;
        if (dist < (Hub(g_s) + Inner(g_s)) * 1.12f) { // кольцо: по направлению
            if (std::fabs(dx) >= std::fabs(dy)) return dx < 0 ? kPrev : kNext;
            if (dy < 0 && !g_path.empty()) return kUp;
            return kCenter;
        }
        if (g_items.empty()) return -1;
        const float step = 2.0f * kPi / g_items.size();
        float a = std::atan2(dy, dx) + kPi / 2 + step / 2; // по направлению: от верха по часовой
        while (a < 0) a += 2 * kPi;
        return static_cast<int>(a / step) % static_cast<int>(g_items.size());
    }

    void SaveDump() {
        std::vector<uint8_t> out(static_cast<size_t>(g_w) * g_h * 3);
        const auto* px = static_cast<const uint32_t*>(g_bits);
        for (int y = 0; y < g_h; ++y)
            for (int x = 0; x < g_w; ++x) { // поверх «неба», как на её примере, — видно прозрачность
                const uint32_t p = px[static_cast<size_t>(y) * g_w + x];
                const int a = p >> 24, bg[3] = { 225 - y * 60 / g_h, 190 - y * 40 / g_h, 150 };
                uint8_t* o = &out[(static_cast<size_t>(g_h - 1 - y) * g_w + x) * 3];
                for (int c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>((std::min)(255, static_cast<int>((p >> (8 * c)) & 255) + bg[c] * (255 - a) / 255));
            }
#ifdef _WIN32
        BITMAPFILEHEADER fh{ 0x4D42 };
        BITMAPINFOHEADER ih{ sizeof(ih), g_w, g_h, 1, 24, BI_RGB };
        const int stride = (g_w * 3 + 3) & ~3;
        fh.bfOffBits = sizeof(fh) + sizeof(ih);
        fh.bfSize = fh.bfOffBits + stride * g_h;
        if (FILE* f = _wfopen(Text::ToWide(g_dumpFile).c_str(), L"wb")) {
            fwrite(&fh, sizeof(fh), 1, f);
            fwrite(&ih, sizeof(ih), 1, f);
            const uint8_t pad[3] = {};
            for (int y = 0; y < g_h; ++y) { fwrite(&out[static_cast<size_t>(y) * g_w * 3], 1, g_w * 3, f); fwrite(pad, 1, stride - g_w * 3, f); }
            fclose(f);
        }
#else
        QImage(out.data(), g_w, g_h, g_w * 3, QImage::Format_BGR888).mirrored().save(QString::fromStdString(g_dumpFile));
#endif

        g_dumpFile.clear();
        g_dumpHover = -1;
    }

    void Close(int picked); // ниже
    void Render() {
        const double now = Now();
        const float dt = static_cast<float>((std::min)(0.05, now - g_lastFrame));
        g_lastFrame = now;
        const bool closing = g_state == St::Closing;
        POINT cursor{};
        GetCursorPos(&cursor);
#ifdef _WIN32
        constexpr bool known = true;
#else
        const bool known = cursor.x > -50000; // мышь ещё не двигалась над меню — где она, Wayland не говорит
#endif
        if (!closing) g_hover = !g_dumpFile.empty() && g_dumpHover >= 0 ? g_dumpHover : known ? HoverAt(cursor) : -1;
        if (!closing && g_dumpFile.empty() && known) {
            static double s_outSince = 0;
            const float dx = static_cast<float>(cursor.x - g_center.x), dy = static_cast<float>(cursor.y - g_center.y);
            const bool out = std::sqrt(dx * dx + dy * dy) > RingFor(g_items.size(), g_s) + Bubble(g_s) * 1.9f;
            if (!out || now - g_openAt < 0.3) s_outSince = 0;
            else if (s_outSince == 0) s_outSince = now;
            else if (now - s_outSince > 0.12) { s_outSince = 0; g_hover = -1; Close(-1); return; }
        }
        const float k = 1.0f - std::exp(-dt * 11.0f); // подсветка перетекает мягче
        for (size_t i = 0; i < g_hoverT.size(); ++i) g_hoverT[i] += ((static_cast<int>(i) == (closing ? g_picked : g_hover) ? 1.0f : 0.0f) - g_hoverT[i]) * k;
        g_centerT += ((!closing && g_hover == kCenter ? 1.0f : 0.0f) - g_centerT) * k;
        g_prevT += ((!closing && g_hover == kPrev ? 1.0f : 0.0f) - g_prevT) * k;
        g_nextT += ((!closing && g_hover == kNext ? 1.0f : 0.0f) - g_nextT) * k;
        g_upT += ((!closing && g_hover == kUp ? 1.0f : 0.0f) - g_upT) * k;
        if (now - g_mediaAt > 0.3) { g_mediaAt = now; g_media = MediaNow::Snapshot(); }

        Bitmap canvas(g_w, g_h, g_w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(g_bits));
        Graphics g(&canvas);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.Clear(Color(0, 0, 0, 0));
        Frame f;
        f.items = &g_items;
        f.hoverT = &g_hoverT;
        f.centerT = g_centerT;
        f.lit = closing ? g_picked : g_hover;
        f.picked = g_picked;
        f.openT = static_cast<float>((now - g_openAt) / 0.55);
        f.closeT = closing ? static_cast<float>((now - g_closeAt) / 0.32) : 0.0f;
        f.nested = !g_path.empty();
        f.prevT = g_prevT; f.nextT = g_nextT; f.upT = g_upT;
        std::vector<SysState> sysNow;
        { std::lock_guard lock(g_sysMutex); sysNow = g_sys; }
        f.sys = &sysNow;
        f.volume = g_volume;
        f.volFlash = Clamp01(static_cast<float>(1.0 - (now - g_volAt - 0.9) / 0.3));
        f.hasTrack = g_media.present;
        f.playing = g_media.present && g_media.playing;
        if (g_media.present && !g_media.title.empty())
            f.track = Text::ToWide(g_media.artist.empty() ? g_media.title : g_media.artist + " — " + g_media.title);
        DrawLevel(g, static_cast<REAL>(g_center.x - g_winX), static_cast<REAL>(g_center.y - g_winY), g_s, g_icons, f);
        g.Flush();
        if (!g_dumpFile.empty() && now - g_openAt > 0.8) SaveDump();
#ifdef _WIN32
        POINT source{ 0, 0 }, target{ g_winX, g_winY };
        SIZE size{ g_w, g_h };
        BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        UpdateLayeredWindow(g_hwnd, nullptr, &target, &size, g_dc, &source, 0, &blend, ULW_ALPHA);
#else // окно — во весь экран (щелчок мимо круга закрывает меню), круг — внутри
        ShimPresent(g_hwnd, g_bits, g_w, g_h, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), g_winX, g_winY);
#endif
    }

    // Показать папку по пути g_path: пункты заново вылетают из середины
    void ShowLevel() {
        const Node* level = Level(g_tree, g_path);
        if (!level) { g_path.clear(); level = &g_tree; }
        g_items = level->items;
        g_hoverT.assign(g_items.size(), 0.0f);
        ReadAllSys(g_items);
        g_hover = g_picked = -1;
        const int half = static_cast<int>(Extent(g_items.size(), g_s));
        Resize(half * 2, half * 2);
        g_winX = g_center.x - half;
        g_winY = g_center.y - half;
        g_openAt = Now();
    }

    void OpenAt(POINT pt) {
#ifdef _WIN32
        HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        UINT dx = 96, dy = 96;
        GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy);
        g_s = dx / 96.0f;
#else
        void* mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        g_s = ShimScale();
#endif
        g_tree = RootCopy();
        g_path.clear();
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(mon, &mi);
        const int half = static_cast<int>(Extent(g_tree.items.size(), g_s)) - static_cast<int>(30 * g_s);
        g_center.x = std::clamp(pt.x, mi.rcWork.left + half, mi.rcWork.right - half); // круг целиком на экране
        g_center.y = std::clamp(pt.y, mi.rcWork.top + half, mi.rcWork.bottom - half);
#ifdef _WIN32
        if (g_center.x != pt.x || g_center.y != pt.y) SetCursorPos(g_center.x, g_center.y);
#endif
        g_centerT = g_prevT = g_nextT = g_upT = 0;
        g_mediaAt = -10;
        g_volAt = -10;
        std::thread([] { if (g_volWant < 0) g_volume = Pc::Volume().value_or(-1); }).detach(); // системный вызов — не в потоке рисования
        g_state = St::Open;
        g_lastFrame = Now();
        ShowLevel();
        Render();
        ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
#ifdef _WIN32
        SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#endif
    }

    void Launch(const Node& n) {
        std::thread([n] {
            if (n.kind == "app") Launcher::Open(n.name);
            else if (n.kind == "site") {
                std::string url = Text::Trim(n.target);
                if (url.find("://") == std::string::npos) url = "https://" + url;
                ShellExecuteW(nullptr, L"open", Text::ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            } else if (n.kind == "path") ShellExecuteW(nullptr, L"open", Text::ToWide(n.target).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            else if (n.kind == "cmd") { // своя настройка: команда или ссылка на страницу настроек (ms-settings:…, systemsettings …)
                const std::string cmd = Text::Trim(n.target);
                if (cmd.empty()) return;
#ifdef _WIN32
                if (cmd.find(':') != std::string::npos && cmd.find(' ') == std::string::npos) // ms-settings:display, https://… — открыть ссылкой
                    ShellExecuteW(nullptr, L"open", Text::ToWide(cmd).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                else
                    ShellExecuteW(nullptr, L"open", L"cmd.exe", (L"/c " + Text::ToWide(cmd)).c_str(), nullptr, SW_HIDE);
#else
                Desktop::Run({ "sh", "-c", cmd });
#endif
            }
        }).detach();
        Log::Write("круговое меню: " + n.name);
    }

    void Close(int picked) {
        if (g_state != St::Open) return;
        g_picked = picked;
        g_state = St::Closing;
        g_closeAt = Now();
        if (picked >= 0 && picked < static_cast<int>(g_items.size())) Launch(g_items[picked]);
    }

    void Back() { // из папки — на круг выше; с верхнего — закрыть
        if (g_path.empty()) { Close(-1); return; }
        g_path.pop_back();
        ShowLevel();
    }

    // Колесо над серединой (и вообще над меню) — громкость; шаг 2 % на щелчок колеса, в систему — в фоне
    void Wheel(int delta) {
        if (g_state != St::Open || delta == 0) return;
        const int notches = delta / 120 != 0 ? delta / 120 : (delta > 0 ? 1 : -1);
        if (g_hover >= 0 && g_hover < static_cast<int>(g_items.size()) && g_items[g_hover].kind == "sys") { // над регулятором — его уровень
            const int index = g_hover;
            const SysCtl::Kind kind = SysCtl::FromName(g_items[index].target);
            {
                std::lock_guard lock(g_sysMutex);
                if (index >= static_cast<int>(g_sys.size()) || !g_sys[index].read || !g_sys[index].info.hasLevel) return;
                SysCtl::Info& info = g_sys[index].info;
                info.level = std::clamp(info.level + notches * (kind == SysCtl::Kind::Brightness ? 5 : 2), 0, 100);
                g_sysWant[index] = info.level;
            }
            if (g_sysBusy.exchange(true)) return;
            const unsigned gen = g_sysGen;
            std::thread([index, kind, gen] {
                for (;;) {
                    int want;
                    {
                        std::lock_guard lock(g_sysMutex);
                        const auto it = g_sysWant.find(index);
                        if (it == g_sysWant.end() || gen != g_sysGen) break;
                        want = it->second;
                    }
                    SysCtl::SetLevel(kind, want);
                    std::lock_guard lock(g_sysMutex);
                    const auto it = g_sysWant.find(index);
                    if (it != g_sysWant.end() && it->second == want) { g_sysWant.erase(it); break; }
                }
                g_sysBusy = false;
            }).detach();
            return;
        }
        int now = g_volWant >= 0 ? g_volWant.load() : g_volume.load();
        if (now < 0) return; // громкость ещё не прочитали
        now = std::clamp(now + notches * 2, 0, 100);
        g_volume = now;
        g_volWant = now;
        g_volAt = Now();
        if (g_volBusy.exchange(true)) return;
        std::thread([] {
            for (int applied = -1;;) {
                const int want = g_volWant;
                if (want == applied) break;
                if (want > 0) Pc::SetMute(false);
                Pc::SetVolume(want);
                applied = want;
            }
            g_volWant = -1;
            g_volBusy = false;
        }).detach();
    }

    void Activate(int i) {
        if (i == kCenter) { MediaNow::Control(MediaNow::Action::PlayPause); g_mediaAt = -10; return; }
        if (i == kPrev) { MediaNow::Control(MediaNow::Action::Previous); g_mediaAt = -10; return; }
        if (i == kNext) { MediaNow::Control(MediaNow::Action::Next); g_mediaAt = -10; return; }
        if (i == kUp) { Back(); return; }
        if (i < 0 || i >= static_cast<int>(g_items.size())) return;
        if (g_items[i].kind == "sys") { // переключатель: меню остаётся открытым, состояние перечитываем
            const SysCtl::Kind kind = SysCtl::FromName(g_items[i].target);
            const unsigned gen = g_sysGen;
            std::thread([i, kind, gen] {
                SysCtl::Toggle(kind);
                Sleep(250); // система применяет не мгновенно
                ReadSys(i, kind, gen);
            }).detach();
            return;
        }
        if (g_items[i].kind == "folder") { // папка — следующий круг на том же месте
            g_path.push_back(i);
            g_fromDrag = false;
            ShowLevel();
        } else Close(i);
    }

#ifdef _WIN32
    // Хуки мыши и клавиатуры — в своём потоке, который только ждёт сообщений: Windows ждёт ответа хука на каждое
    // движение мыши, и если бы он стоял в потоке рисования, курсор подтормаживал бы на каждом кадре меню
    LRESULT CALLBACK MouseHook(int code, WPARAM wp, LPARAM lp);
    LRESULT CALLBACK KeyHook(int code, WPARAM wp, LPARAM lp);
    void HookLoop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseHook, GetModuleHandleW(nullptr), 0);
        g_keyHook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyHook, GetModuleHandleW(nullptr), 0);
        if (!g_mouseHook) Log::Write("круговое меню: не удалось поставить хук мыши");
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
        if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);
        if (g_keyHook) UnhookWindowsHookEx(g_keyHook);
    }
#endif

    // Заранее: дерево и значки всех пунктов (на всех уровнях) — чтобы меню открывалось сразу, без загрузки
    void PrewarmNode(const Node& n, int size) {
        for (const auto& c : n.items) {
            if (c.kind == "app" || c.kind == "path") IconFor(g_icons, c, size);
            if (c.kind == "folder") PrewarmNode(c, size);
        }
    }
    void Prewarm() {
        POINT p{};
        GetCursorPos(&p);
#ifdef _WIN32
        UINT dx = 96, dy = 96;
        GetDpiForMonitor(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dx, &dy);
        PrewarmNode(RootCopy(), static_cast<int>(64 * dx / 96.0f));
#else
        PrewarmNode(RootCopy(), static_cast<int>(64 * ShimScale()));
#endif
    }

    void Refresh() {
        g_enabled = Config::Value("pie", "enabled", "1") == "1" && Config::Value("overlay", "all", "1") == "1";
        ParseTrigger(Config::Value("pie", "trigger", "0|m|3"));
        g_tapOpen = Config::Value("pie", "tap_open", "0") == "1";
#ifdef _WIN32
        QUERY_USER_NOTIFICATION_STATE q{};
        g_fullscreen = SUCCEEDED(SHQueryUserNotificationState(&q)) && (q == QUNS_RUNNING_D3D_FULL_SCREEN || q == QUNS_BUSY || q == QUNS_PRESENTATION_MODE);
#endif
    }

#ifdef _WIN32
    LRESULT CALLBACK MouseHook(int code, WPARAM wp, LPARAM lp) {
        if (code != HC_ACTION) return CallNextHookEx(nullptr, code, wp, lp);
        const auto* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        if (m->dwExtraInfo == kMarker) return CallNextHookEx(nullptr, code, wp, lp);
        bool down = false;
        const int button = ButtonOf(wp, m, down);
        if (g_capture && button) { // записываем сочетание: кнопка мыши (левая — только с клавишей)
            if (down && (button != 1 || Mods())) {
                std::lock_guard lock(g_captureMutex);
                g_captured = std::to_string(Mods()) + "|m|" + std::to_string(button);
                g_capturedReady = true;
                g_capture = false;
                g_eatUp[button] = true;
                return 1;
            }
            if (down) return CallNextHookEx(nullptr, code, wp, lp);
        }
        switch (g_state.load()) {
        case St::Idle:
            if (down && button && MouseTrigger(button, Mods()) && g_enabled && !g_fullscreen) { // в игре на весь экран — кнопки игре
                g_state = St::Pending;
                g_heldButton = button;
                g_keyOpened = false;
                g_down = m->pt;
                g_downTick = GetTickCount64();
                PostMessageW(g_hwnd, kDownMsg, 0, 0); // таймер ставит поток меню
                return 1;
            }
            break;
        case St::Pending:
            if (!down && button && button == g_heldButton) {
                if (g_tapOpen) { // короткое нажатие открывает меню — оно остаётся, выбор щелчком
                    g_heldButton = 0;
                    g_fromDrag = false;
                    g_state = St::Open;
                    PostMessageW(g_hwnd, kOpenMsg, 0, 0);
                    return 1;
                }
                g_state = St::Idle; // коротко нажали — обычный щелчок этой кнопкой
                PostMessageW(g_hwnd, kClickMsg, static_cast<WPARAM>(button), 0);
                return 1;
            }
            // рванули мышью с зажатой кнопкой — открыть сразу; но не на быстром касании, пока мышь и так едет (тачпад)
            if (wp == WM_MOUSEMOVE && GetTickCount64() - g_downTick > 150 && (std::abs(m->pt.x - g_down.x) > 40 || std::abs(m->pt.y - g_down.y) > 40)) {
                g_fromDrag = true;
                g_state = St::Open;
                PostMessageW(g_hwnd, kOpenMsg, 0, 0);
            }
            break;
        case St::Open:
            if (!down && button && button == g_heldButton) { g_heldButton = 0; PostMessageW(g_hwnd, kReleaseMsg, 0, 0); return 1; }
            if (down && button) {
                g_eatUp[button] = true;
                if (MouseTrigger(button, -1)) PostMessageW(g_hwnd, kCloseMsg, 0, 0); // ещё раз кнопкой-сочетанием — закрыть
                else if (button == 1) PostMessageW(g_hwnd, kPickMsg, 0, 0);
                else if (button == 2) PostMessageW(g_hwnd, kBackMsg, 0, 0);
                else PostMessageW(g_hwnd, kCloseMsg, 0, 0);
                return 1;
            }
            if (wp == WM_MOUSEWHEEL) { PostMessageW(g_hwnd, kWheelMsg, static_cast<WPARAM>(static_cast<short>(HIWORD(m->mouseData))), 0); return 1; }
            if (wp == WM_MOUSEHWHEEL) return 1;
            break;
        case St::Closing:
            break;
        }
        if (!down && button && g_eatUp[button]) { g_eatUp[button] = false; return 1; }
        return CallNextHookEx(nullptr, code, wp, lp);
    }

    LRESULT CALLBACK KeyHook(int code, WPARAM wp, LPARAM lp) {
        if (code != HC_ACTION) return CallNextHookEx(nullptr, code, wp, lp);
        const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
        if (k->dwExtraInfo == kMarker || (k->flags & LLKHF_INJECTED)) return CallNextHookEx(nullptr, code, wp, lp);
        const bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN, up = wp == WM_KEYUP || wp == WM_SYSKEYUP;
        const DWORD vk = k->vkCode;
        if (g_capture && down && !IsModifierKey(vk)) { // записываем сочетание клавиш; Esc — отмена
            std::lock_guard lock(g_captureMutex);
            g_captured = vk == VK_ESCAPE ? std::string() : std::to_string(Mods()) + "|k|" + std::to_string(vk);
            g_capturedReady = true;
            g_capture = false;
            return 1;
        }
        const bool keyTrigger = KeyTrigger(static_cast<int>(vk), -1);
        if (keyTrigger && down && g_state == St::Idle && KeyTrigger(static_cast<int>(vk), Mods()) && g_enabled && !g_fullscreen) {
            POINT p{};
            GetCursorPos(&p);
            g_down = p;
            g_keyOpened = true;
            g_fromDrag = false;   // отпустили клавишу посередине — меню остаётся, можно щёлкнуть
            g_state = St::Open;
            PostMessageW(g_hwnd, kOpenMsg, 0, 0);
            return 1;
        }
        static DWORD s_eatKeyUp = 0;
        if (up && s_eatKeyUp == vk) { s_eatKeyUp = 0; return 1; }
        if (keyTrigger && down && !g_keyOpened && g_state == St::Open) { // меню открыто, нажали сочетание ещё раз — убрать
            s_eatKeyUp = vk;
            PostMessageW(g_hwnd, kCloseMsg, 0, 0);
            return 1;
        }
        if (keyTrigger && g_keyOpened && (g_state == St::Open || g_state == St::Closing)) { // держим клавишу: повторы глотаем, отпустили — выбор
            if (up) { g_keyOpened = false; PostMessageW(g_hwnd, kReleaseMsg, 0, 0); }
            return 1;
        }
        if (g_state == St::Open && down) {
            if (vk == VK_ESCAPE) { PostMessageW(g_hwnd, kCloseMsg, 0, 0); return 1; }
            if (vk == VK_BACK) { PostMessageW(g_hwnd, kBackMsg, 0, 0); return 1; }
        }
        return CallNextHookEx(nullptr, code, wp, lp);
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_TIMER:
            if (wp == 1) {
                KillTimer(hwnd, 1);
                if (g_state == St::Pending) { g_fromDrag = false; OpenAt(g_down); }
            } else if (wp == 2) { Refresh(); if (g_state == St::Idle && g_treeDirty.exchange(false)) Prewarm(); }
            return 0;
        case kDownMsg:
            if (g_state == St::Pending) SetTimer(hwnd, 1, kHoldMs, nullptr);
            return 0;
        case kOpenMsg:
            KillTimer(hwnd, 1);
            OpenAt(g_down);
            return 0;
        case kPreviewMsg:
            if (lp) { std::unique_ptr<std::string> file(reinterpret_cast<std::string*>(lp)); g_dumpFile = *file; g_dumpHover = static_cast<int>(wp) - 1; }
            if (g_state == St::Idle) {
                POINT p{};
                GetCursorPos(&p);
                g_fromDrag = false;
                OpenAt(p);
            }
            return 0;
        case kClickMsg: {
            KillTimer(hwnd, 1);
            INPUT in[2] = {};
            in[0].type = in[1].type = INPUT_MOUSE;
            const int b = static_cast<int>(wp);
            in[0].mi.dwFlags = b == 1 ? MOUSEEVENTF_LEFTDOWN : b == 2 ? MOUSEEVENTF_RIGHTDOWN : b >= 4 ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_MIDDLEDOWN;
            in[1].mi.dwFlags = b == 1 ? MOUSEEVENTF_LEFTUP : b == 2 ? MOUSEEVENTF_RIGHTUP : b >= 4 ? MOUSEEVENTF_XUP : MOUSEEVENTF_MIDDLEUP;
            if (b >= 4) in[0].mi.mouseData = in[1].mi.mouseData = b == 4 ? XBUTTON1 : XBUTTON2;
            in[0].mi.dwExtraInfo = in[1].mi.dwExtraInfo = kMarker;
            SendInput(2, in, sizeof(INPUT));
            return 0;
        }
        case kReleaseMsg:
            // отпустили над пунктом — выбрать; в середине сразу после зажатия — меню остаётся, можно щёлкать
            if (g_state != St::Open) return 0;
            if (g_hover >= 0) Activate(g_hover);
            // отпустили почти сразу и ничего не выбрали (касание тачпада тремя пальцами, быстрый рывок) — меню остаётся, выбираешь щелчком
            else if (g_fromDrag && Now() - g_openAt > 0.45) Close(-1);
            return 0;
        case kPickMsg:
            if (g_state == St::Open) Activate(g_hover);
            return 0;
        case kBackMsg:
            if (g_state == St::Open) Back();
            return 0;
        case kWheelMsg:
            Wheel(static_cast<short>(wp));
            return 0;
        case kCloseMsg:
            Close(-1);
            return 0;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void Loop() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ULONG_PTR token = 0;
        GdiplusStartupInput input;
        GdiplusStartup(&token, &input, nullptr);
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ZaviriaPieMenu";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        g_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, wc.lpszClassName, L"",
                                 WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
        Refresh();
        SetTimer(g_hwnd, 2, 2000, nullptr); // раз в 2 с: включено ли меню и не идёт ли игра на весь экран
        Prewarm();
        g_treeDirty = false;
        std::thread(HookLoop).detach();
        MSG msg{};
        for (;;) {
            if (g_state == St::Open || g_state == St::Closing) { // анимация: кадр в такт монитору, сообщения — между кадрами
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    if (msg.message == WM_QUIT) return;
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                if (g_state == St::Closing && Now() - g_closeAt > 0.36) {
                    ShowWindow(g_hwnd, SW_HIDE);
                    g_state = St::Idle;
                    continue;
                }
                if (g_state == St::Open || g_state == St::Closing) Render();
                if (FAILED(DwmFlush())) Sleep(16);
            } else {
                if (GetMessageW(&msg, nullptr, 0, 0) <= 0) break;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }
#else
    // Linux: меню открывает сочетание KDE (Meta+Пробел). Окно встаёт во весь экран, Wayland сообщает, где мышь, — там и круг.
    // Выбор — щелчком; правая кнопка или Backspace — на круг выше; Esc, щелчок мимо или повторное сочетание — закрыть.
    void Wait() { // окно уже на экране (прозрачное), ждём первое событие мыши
        g_tree = RootCopy();
        g_path.clear();
        g_state = St::Pending;
        g_waitAt = Now();
        const uint32_t clear = 0;
        ShimSetKeyboard(g_hwnd, true);
        ShimPresent(g_hwnd, &clear, 1, 1, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), 0, 0);
        ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    }

    void Pressed() { if (g_hwnd) PostMessageW(g_hwnd, kOpenMsg, 0, 0); } // из главного потока (KGlobalAccel)

    // в Linux меню открывает клавиатура (мышь Wayland чужим программам не отдаёт): первое сочетание из [pie] trigger, если оно клавишное
    std::string LinuxTrigger() {
        const std::string all = Config::Value("pie", "trigger", "0|m|3");
        const std::string first = all.substr(0, all.find(';'));
        return first.find("|k|") != std::string::npos ? first : "8|k|32"; // Win + Пробел
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case kOpenMsg:
            if (g_state == St::Open) { Close(-1); return 0; } // повторное сочетание — закрыть
            if (g_state != St::Idle || !g_enabled) return 0;
            g_fromDrag = false;
            Wait();
            return 0;
        case kPreviewMsg:
            if (lp) { std::unique_ptr<std::string> file(reinterpret_cast<std::string*>(lp)); g_dumpFile = *file; g_dumpHover = static_cast<int>(wp) - 1; }
            if (g_state == St::Idle) { g_fromDrag = false; Wait(); }
            return 0;
        case WM_MOUSEMOVE:
            // окно меню — во весь экран с угла (0,0): координаты в сообщении и есть место мыши на экране
            if (g_state == St::Pending) OpenAt({ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) });
            return 0;
        case WM_LBUTTONUP:
            if (g_state != St::Open) return 0;
            if (g_hover == -1) { POINT p{}; GetCursorPos(&p); g_hover = HoverAt(p); }
            Activate(g_hover);
            return 0;
        case WM_RBUTTONUP:
            if (g_state == St::Open) Back();
            return 0;
        case WM_MOUSEWHEEL:
            Wheel(static_cast<short>(HIWORD(wp)));
            return 0;
        case WM_KEYDOWN:
            if (g_state == St::Pending) { g_state = St::Idle; ShimSetKeyboard(g_hwnd, false); ShowWindow(g_hwnd, SW_HIDE); }
            else if (g_state == St::Open) {
                if (wp == VK_ESCAPE) Close(-1);
                else if (wp == VK_BACK) Back();
                else if (wp == VK_RETURN && g_hover != -1) Activate(g_hover);
            }
            return 0;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void Loop() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ZaviriaPieMenu";
        RegisterClassW(&wc);
        g_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, L"ZAVIRIA: круговое меню",
                                 WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
        ShimGlobalShortcut("pie-menu", Text::ToWide(Lang::Tr("Круговое меню")), LinuxTrigger(), Pressed);
        Refresh();
        Prewarm();
        g_treeDirty = false;
        double refreshAt = Now() + 2;
        MSG msg{};
        for (;;) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            const double now = Now();
            // KWin сообщает, где мышь, когда окно меню появится на экране — это бывает и через полсекунды; ждём до 1,2 с, потом — посередине
            if (g_state == St::Pending && now - g_waitAt > 1.2) {
                MONITORINFO mi{};
                GetMonitorInfoW(nullptr, &mi);
                OpenAt({ (mi.rcWork.left + mi.rcWork.right) / 2, (mi.rcWork.top + mi.rcWork.bottom) / 2 });
            }
            if (g_state == St::Closing && now - g_closeAt > 0.36) {
                ShimSetKeyboard(g_hwnd, false);
                ShowWindow(g_hwnd, SW_HIDE);
                g_state = St::Idle;
            }
            if (g_state == St::Open || g_state == St::Closing) { Render(); DwmFlush(); continue; }
            if (now > refreshAt) { // раз в 2 с: включено ли меню, не поменялись ли пункты
                refreshAt = now + 2;
                Refresh();
                if (g_state == St::Idle && g_treeDirty.exchange(false)) Prewarm();
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, g_state == St::Pending ? 20 : 500, QS_ALLINPUT);
        }
    }
#endif
}

void PieMenu::Start() {
    std::thread(Loop).detach();
    // Один раз: папка «Система» с регуляторами, которые есть на этом компьютере (что нет — не добавляем)
    if (Config::Value("pie", "sys_added", "0") != "1") std::thread([] {
        Sleep(6000); // после запуска: системе и списку программ — время подняться
        Node folder{ "folder", Lang::Tr("Система") };
        for (const char* name : { "brightness", "mic", "wifi", "bluetooth", "nightlight", "dnd" })
            if (SysCtl::Read(SysCtl::FromName(name)).available) folder.items.push_back(Node{ "sys", "", name });
        Config::SetValue("pie", "sys_added", "1");
        if (folder.items.empty()) return;
        Node root = RootCopy();
        const bool has = std::any_of(root.items.begin(), root.items.end(), [](const Node& n) {
            return n.kind == "sys" || (n.kind == "folder" && std::any_of(n.items.begin(), n.items.end(), [](const Node& c) { return c.kind == "sys"; }));
        });
        if (has) return;
        root.items.push_back(std::move(folder));
        PieMenu::SetRoot(root);
        Log::Write("круговое меню: добавила папку «Система»");
    }).detach();
}

Node PieMenu::Root() { return RootCopy(); }

void PieMenu::SetRoot(const Node& root) {
    std::lock_guard lock(g_treeMutex);
    g_root = root;
    g_root.kind = "folder";
    g_loaded = g_haveFile = true;
    g_treeDirty = true;
    std::ofstream out(Os::FsPath(TreeFile()), std::ios::binary | std::ios::trunc);
    out << ToJson(g_root).dump(1);
}

void PieMenu::Preview() { if (g_hwnd) PostMessageW(g_hwnd, kPreviewMsg, 0, 0); }

void PieMenu::Dump(const std::string& file, int hover) {
    if (g_hwnd) PostMessageW(g_hwnd, kPreviewMsg, static_cast<WPARAM>(hover + 1), reinterpret_cast<LPARAM>(new std::string(file)));
}

std::vector<unsigned char> PieMenu::RenderPicture(const std::vector<int>& path, int size) {
    static IconCache s_icons; // значки для картинки в настройках — в потоке окна
    const Node root = RootCopy();
    const Node* level = Level(root, path);
    if (!level) level = &root;
    const float s = size / (2.0f * Extent(level->items.size(), 1.0f));
    std::vector<unsigned char> px(static_cast<size_t>(size) * size * 4, 0);
    {
        Bitmap canvas(size, size, size * 4, PixelFormat32bppPARGB, px.data());
        Graphics g(&canvas);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        Frame f;
        f.items = &level->items;
        f.nested = !path.empty();
        f.label = false;
        DrawLevel(g, size * 0.5f, size * 0.5f, s, s_icons, f);
    }
    for (size_t i = 0; i < px.size(); i += 4) { // ImGui ждёт обычную (не умноженную) прозрачность
        const unsigned a = px[i + 3];
        if (a && a < 255) for (int c = 0; c < 3; ++c) px[i + c] = static_cast<unsigned char>((std::min)(255u, px[i + c] * 255u / a));
    }
    return px;
}

std::vector<unsigned char> PieMenu::IconPicture(const Node& n, int size, int& width, int& height) {
    width = height = 0;
    if (n.kind == "sys" || n.kind == "cmd") { // системный пункт и своя команда — тот же значок, что в самом меню
        size = std::clamp(size, 16, 256);
        std::vector<unsigned char> px(static_cast<size_t>(size) * size * 4, 0);
        {
            Bitmap canvas(size, size, size * 4, PixelFormat32bppPARGB, px.data());
            Graphics g(&canvas);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            Glyph(g, n.kind == "sys" ? "sys:" + n.target : "cmd", PointF(size * 0.5f, size * 0.5f), size * 0.5f, Color(255, 138, 108, 255));
            g.Flush();
        }
        for (size_t i = 0; i < px.size(); i += 4) {
            const unsigned al = px[i + 3];
            if (al && al < 255) for (int c = 0; c < 3; ++c) px[i + c] = static_cast<unsigned char>((std::min)(255u, px[i + c] * 255u / al));
        }
        width = height = size;
        return px;
    }
    const auto icon = LoadIcon(n, size);
    if (!icon || icon->px.empty()) return {};
    width = static_cast<int>(icon->bmp->GetWidth());
    height = static_cast<int>(icon->bmp->GetHeight());
    std::vector<unsigned char> px(icon->px.size() * 4);
    memcpy(px.data(), icon->px.data(), px.size());
    for (size_t i = 0; i < px.size(); i += 4) { // у значков Windows прозрачность умножена — ImGui ждёт обычную
        const unsigned a = px[i + 3];
        if (a && a < 255) for (int c = 0; c < 3; ++c) px[i + c] = static_cast<unsigned char>((std::min)(255u, px[i + c] * 255u / a));
    }
    return px;
}

#ifndef _WIN32
// Linux: сочетание из настроек программы — она сама ставит его в KDE. Мышиные сочетания Windows здесь не работают — показываем Win + Пробел
std::string PieMenu::TriggerName(const std::string& t) {
    const std::string first = t.substr(0, t.find(';'));
    const std::string name = ShimHotkeyName(first.find("|k|") != std::string::npos ? first : "8|k|32");
    return name.empty() ? Lang::Tr("не назначено") : name;
}
#else
std::string PieMenu::TriggerName(const std::string& t) {
    int mods = 0, code = 3;
    char kind = 'm';
    if (std::sscanf(t.c_str(), "%d|%c|%d", &mods, &kind, &code) != 3) { mods = 0; kind = 'm'; code = 3; }
    std::string out;
    if (mods & 1) out += "Ctrl + ";
    if (mods & 2) out += "Alt + ";
    if (mods & 4) out += "Shift + ";
    if (mods & 8) out += "Win + ";
    if (kind == 'm') {
        static const char* kNames[] = { "", "левая кнопка мыши", "правая кнопка мыши", "колёсико мыши", "боковая кнопка мыши 1", "боковая кнопка мыши 2" };
        out += Lang::Tr(kNames[std::clamp(code, 1, 5)]);
    } else {
        wchar_t name[64] = {};
        UINT scan = MapVirtualKeyW(static_cast<UINT>(code), MAPVK_VK_TO_VSC);
        const bool ext = code == VK_INSERT || code == VK_DELETE || code == VK_HOME || code == VK_END || code == VK_PRIOR || code == VK_NEXT ||
                         code == VK_LEFT || code == VK_RIGHT || code == VK_UP || code == VK_DOWN;
        if (GetKeyNameTextW(static_cast<LONG>((scan << 16) | (ext ? (1 << 24) : 0)), name, 64) > 0) out += Text::ToUtf8(name);
        else out += "#" + std::to_string(code);
    }
    return out;
}
#endif

std::atomic<int> g_captureOwner{ 0 };
void PieMenu::StartCapture(int owner) {
#ifndef _WIN32 // следующее нажатие в окне программы; сочетание она потом сама передаст KDE (ReloadTrigger / ScreenTranslate::Reload)
    {
        std::lock_guard lock(g_captureMutex);
        g_capturedReady = false;
        g_captureOwner = owner;
        g_capture = true;
    }
    ShimCaptureHotkey([](const std::string& trigger) {
        std::lock_guard lock(g_captureMutex);
        g_captured = trigger; // пусто — отменили (Esc)
        g_capturedReady = true;
        g_capture = false;
    });
#else
    std::lock_guard lock(g_captureMutex);
    g_capturedReady = false;
    g_captureOwner = owner;
    g_capture = true;
#endif
}
bool PieMenu::Capturing(int owner) { return g_capture.load() && g_captureOwner == owner; }
bool PieMenu::TakeCaptured(std::string& trigger, int owner) {
    std::lock_guard lock(g_captureMutex);
    if (!g_capturedReady || g_captureOwner != owner) return false;
    g_capturedReady = false;
    trigger = g_captured;
    return true;
}
void PieMenu::ReloadTrigger() {
    ParseTrigger(Config::Value("pie", "trigger", "0|m|3"));
    g_tapOpen = Config::Value("pie", "tap_open", "0") == "1";
#ifndef _WIN32
    if (g_hwnd) ShimGlobalShortcut("pie-menu", Text::ToWide(Lang::Tr("Круговое меню")), LinuxTrigger(), Pressed);
    { // колёсико мыши (как в Windows): KeyBinds читает мышь из /dev/input — зажал на 0,3 с, и меню открылось
        const std::string all = Config::Value("pie", "trigger", "0|m|3");
        const bool middle = all.substr(0, all.find(';')) == "0|m|3" || all.find(";0|m|3") != std::string::npos;
        KeyBinds::OnMiddleHold(middle && g_hwnd ? Pressed : nullptr);
    }
#endif
}
