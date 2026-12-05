#ifndef NOMINMAX
#define NOMINMAX // min/max из windows.h ломают std::min и заголовки WinRT
#endif
#include "OfflineTranslate.h"
#include "State.h"
#include "ScreenTranslate.h"

#include "Lang.h"
#include "LocalAi.h"
#include "Log.h"
#include "Screen.h"
#include "Settings.h"
#include "TextUtils.h"
#include "ScreenSearch.h"
#include "ThemeCore.h"

#include <windowsx.h>
#include <windows.h>
#include <dwmapi.h>
#undef GetCurrentTime // мешает заголовкам WinRT
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

#include <algorithm>
#include <cmath>
#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "windowsapp")
#pragma comment(lib, "dwmapi")

namespace {
    constexpr UINT kHotkeyId = 0x5A54, kSearchHotkeyId = 0x5A55;
    constexpr UINT kReloadMsg = WM_APP + 1, kRunMsg = WM_APP + 2, kResultMsg = WM_APP + 3, kRunSearchMsg = WM_APP + 4, kShotMsg = WM_APP + 5;

    const ScreenTranslate::Language kLanguages[] = {
        { "ru", "Русский", "Russian" }, { "en", "English", "English" }, { "uk", "Українська", "Ukrainian" }, { "be", "Беларуская", "Belarusian" },
        { "kk", "Қазақша", "Kazakh" }, { "de", "Deutsch", "German" }, { "fr", "Français", "French" }, { "es", "Español", "Spanish" },
        { "it", "Italiano", "Italian" }, { "pt", "Português", "Portuguese" }, { "pl", "Polski", "Polish" }, { "cs", "Čeština", "Czech" },
        { "tr", "Türkçe", "Turkish" }, { "ja", "日本語", "Japanese" }, { "ko", "한국어", "Korean" }, { "zh", "中文", "Chinese (Simplified)" },
        { "ar", "العربية", "Arabic" }, { "hi", "हिन्दी", "Hindi" }, { "uz", "Oʻzbekcha", "Uzbek" }, { "ka", "ქართული", "Georgian" },
        { "hy", "Հայերեն", "Armenian" }, { "az", "Azərbaycanca", "Azerbaijani" }, { "nl", "Nederlands", "Dutch" }, { "sv", "Svenska", "Swedish" },
        { "fi", "Suomi", "Finnish" }, { "el", "Ελληνικά", "Greek" }, { "he", "עברית", "Hebrew" }, { "vi", "Tiếng Việt", "Vietnamese" },
        { "th", "ไทย", "Thai" }, { "id", "Bahasa Indonesia", "Indonesian" },
    };

    HWND g_msgWnd = nullptr, g_selectWnd = nullptr, g_resultWnd = nullptr;
    // снимок экрана на момент нажатия — выделяем по нему (экран «замирает», как у ножниц Windows)
    std::vector<uint32_t> g_shot, g_dim;
    int g_vx = 0, g_vy = 0, g_vw = 0, g_vh = 0;
    POINT g_from{}, g_to{};
    bool g_dragging = false;
    int g_mode = 0; // 0 — перевод, 1 — поиск по выделению, 2 — снимок области в буфер обмена
    COLORREF g_accent = RGB(170, 120, 255); // любимый цвет — рамка выделения и перевода
    std::mutex g_resultMutex;
    std::wstring g_resultText;
    RECT g_resultNear{};

    std::wstring HotkeyText() { return Text::ToWide(Config::Value("translate", "hotkey", "2|k|84")); }

    // «моды|k|код клавиши» → RegisterHotKey; кнопка мыши или ошибка — сочетание по умолчанию
    void RegisterOne(UINT id, const char* section, const char* fallback) {
        UnregisterHotKey(g_msgWnd, id);
        int mods = 0, vk = 0;
        char kind = 'k';
        if (std::sscanf(Config::Value(section, "hotkey", fallback).c_str(), "%d|%c|%d", &mods, &kind, &vk) != 3 || kind != 'k')
            std::sscanf(fallback, "%d|%c|%d", &mods, &kind, &vk);
        UINT m = MOD_NOREPEAT;
        if (mods & 1) m |= MOD_CONTROL;
        if (mods & 2) m |= MOD_ALT;
        if (mods & 4) m |= MOD_SHIFT;
        if (mods & 8) m |= MOD_WIN;
        if (Config::Value(section, "enabled", "1") == "1" && !RegisterHotKey(g_msgWnd, id, m, static_cast<UINT>(vk)))
            Log::Write(std::string(section) + ": сочетание занято другой программой");
    }
    void Register() {
        RegisterOne(kHotkeyId, "translate", "2|k|84");
        RegisterOne(kSearchHotkeyId, "search", ScreenTranslate::kSearchHotkeyDefault);
    }

    // ---------------------------------------------------------------- распознавание и перевод
    struct OcrLine { RECT r; std::string text; };
    RECT g_copyRect{};                     // кнопка «копировать» в окне перевода
    bool g_copyHover = false, g_copied = false;
    std::vector<OcrLine> g_lines;          // строки последнего выделения (в координатах выделения)
    std::vector<std::wstring> g_done;      // перевод каждой строки (пусто — ещё ждём)
    std::vector<uint32_t> g_crop;          // снимок выделенной области
    int g_cropW = 0, g_cropH = 0;
    bool g_waiting = false;                // перевод ещё идёт
    std::vector<OcrLine> OcrLines(const std::vector<uint32_t>& px, int w, int h);

    std::string Ocr(const std::vector<uint32_t>& px, int w, int h) {
        using namespace winrt;
        using namespace winrt::Windows::Graphics::Imaging;
        using namespace winrt::Windows::Media::Ocr;
        try {
            try { init_apartment(apartment_type::multi_threaded); } catch (...) {}
            auto engine = OcrEngine::TryCreateFromUserProfileLanguages();
            if (!engine) return {};
            // мелкий текст OCR читает плохо — увеличиваем вдвое (но не больше, чем движок принимает)
            const int scale = (h < 400 && w * 2 <= static_cast<int>(OcrEngine::MaxImageDimension()) && h * 2 <= static_cast<int>(OcrEngine::MaxImageDimension())) ? 2 : 1;
            const int W = w * scale, H = h * scale;
            winrt::Windows::Storage::Streams::Buffer buffer(static_cast<uint32_t>(W * H * 4));
            buffer.Length(buffer.Capacity());
            auto* out = reinterpret_cast<uint32_t*>(buffer.data());
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) out[static_cast<size_t>(y) * W + x] = px[static_cast<size_t>(y / scale) * w + x / scale] | 0xFF000000;
            SoftwareBitmap bmp(BitmapPixelFormat::Bgra8, W, H, BitmapAlphaMode::Premultiplied);
            bmp.CopyFromBuffer(buffer);
            const auto result = engine.RecognizeAsync(bmp).get();
            std::wstring text;
            for (const auto& line : result.Lines()) text += std::wstring(line.Text()) + L"\n";
            return Text::Trim(Text::ToUtf8(text));
        } catch (...) {
            return {};
        }
    }

    // то же, но построчно и с рамкой каждой строки — чтобы положить перевод на её место
    std::vector<OcrLine> OcrLines(const std::vector<uint32_t>& px, int w, int h) {
        using namespace winrt;
        using namespace winrt::Windows::Graphics::Imaging;
        using namespace winrt::Windows::Media::Ocr;
        std::vector<OcrLine> out;
        try {
            try { init_apartment(apartment_type::multi_threaded); } catch (...) {}
            auto engine = OcrEngine::TryCreateFromUserProfileLanguages();
            if (!engine) return out;
            const int scale = (h < 400 && w * 2 <= static_cast<int>(OcrEngine::MaxImageDimension()) && h * 2 <= static_cast<int>(OcrEngine::MaxImageDimension())) ? 2 : 1;
            const int W = w * scale, H = h * scale;
            winrt::Windows::Storage::Streams::Buffer buffer(static_cast<uint32_t>(W * H * 4));
            buffer.Length(buffer.Capacity());
            auto* dst = reinterpret_cast<uint32_t*>(buffer.data());
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) dst[static_cast<size_t>(y) * W + x] = px[static_cast<size_t>(y / scale) * w + x / scale] | 0xFF000000;
            SoftwareBitmap bmp(BitmapPixelFormat::Bgra8, W, H, BitmapAlphaMode::Premultiplied);
            bmp.CopyFromBuffer(buffer);
            const auto result = engine.RecognizeAsync(bmp).get();
            for (const auto& line : result.Lines()) {
                RECT r{ 1 << 30, 1 << 30, -1, -1 };
                for (const auto& word : line.Words()) {
                    const auto b = word.BoundingRect();
                    r.left = std::min<LONG>(r.left, static_cast<LONG>(b.X / scale));
                    r.top = std::min<LONG>(r.top, static_cast<LONG>(b.Y / scale));
                    r.right = std::max<LONG>(r.right, static_cast<LONG>((b.X + b.Width) / scale + 1));
                    r.bottom = std::max<LONG>(r.bottom, static_cast<LONG>((b.Y + b.Height) / scale + 1));
                }
                const std::string text = Text::Trim(Text::ToUtf8(std::wstring(line.Text())));
                if (r.right > r.left && !text.empty()) out.push_back({ r, text });
            }
        } catch (...) {}
        return out;
    }

    const ScreenTranslate::Language& Target() {
        const std::string code = Config::Value("translate", "lang", Lang::IsEnglish() ? "en" : "ru");
        for (const auto& l : kLanguages) if (code == l.code) return l;
        return kLanguages[0];
    }

    void ShowResult(const std::wstring& text) {
        { std::lock_guard lock(g_resultMutex); g_resultText = text; }
        PostMessageW(g_msgWnd, kResultMsg, 0, 0);
    }

    void Translate(std::vector<uint32_t> px, int w, int h) {
        std::thread([px = std::move(px), w, h] {
            const auto& to = Target();
            auto lines = OcrLines(px, w, h);
            if (!lines.empty()) { // перевод прямо поверх строк: один короткий запрос, ответ — «номер| перевод»
                { std::lock_guard lock(g_resultMutex); g_lines = lines; g_done.assign(lines.size(), L""); }
                PostMessageW(g_msgWnd, kResultMsg, 0, 0);
                // быстрый перевод (Argos, русский ↔ английский, ~0,3 с) — по умолчанию; нейросеть — если выбрана ([translate] engine=ai),
                // выключена/не готова или язык Argos не знает. Не вышло — переводит нейросеть
                const bool fast = Config::Value("translate", "engine", "fast") != "ai" || !Ai::Enabled() || !g_app.aiReady;
                if (fast && OfflineTranslate::Supports(to.code) && OfflineTranslate::Installed()) {
                    std::string joined;
                    for (const auto& l : lines) joined += (joined.empty() ? "" : "\n") + l.text;
                    std::vector<std::wstring> done(lines.size());
                    const auto out = OfflineTranslate::Translate(joined, to.code);
                    if (out) {
                        size_t start = 0;
                        for (size_t i = 0; i < done.size(); ++i) {
                            const size_t end = out->find('\n', start);
                            done[i] = Text::ToWide(Text::Trim(out->substr(start, end == std::string::npos ? std::string::npos : end - start)));
                            if (end == std::string::npos) break;
                            start = end + 1;
                        }
                    }
                    if (out || !Ai::Enabled() || !g_app.aiReady) {
                        for (size_t i = 0; i < done.size(); ++i) if (done[i].empty()) done[i] = Text::ToWide(lines[i].text);
                        { std::lock_guard lock(g_resultMutex); g_done = done; g_waiting = false; }
                        PostMessageW(g_msgWnd, kResultMsg, 0, 0);
                        return;
                    }
                }
                std::string ask = std::string("Translate each numbered line into ") + to.english + ". Reply with exactly the same numbers, one per line, format: N| translation. No comments. If a line is already in " + to.english + ", repeat it.\n";
                for (size_t i = 0; i < lines.size(); ++i) ask += std::to_string(i + 1) + "| " + lines[i].text + "\n";
                const std::string answer = Ai::Quiet(ask, "", false);
                std::vector<std::wstring> done(lines.size());
                size_t start = 0;
                while (start < answer.size()) {
                    size_t end = answer.find('\n', start);
                    if (end == std::string::npos) end = answer.size();
                    const std::string row = Text::Trim(answer.substr(start, end - start));
                    start = end + 1;
                    const size_t bar = row.find('|');
                    if (bar == std::string::npos) continue;
                    const int n = std::atoi(row.substr(0, bar).c_str());
                    if (n >= 1 && n <= static_cast<int>(done.size())) done[n - 1] = Text::ToWide(Text::Trim(row.substr(bar + 1)));
                }
                bool any = false;
                for (auto& d : done) any = any || !d.empty();
                if (!any && !Text::Trim(answer).empty()) done[0] = Text::ToWide(Text::Trim(answer)); // ответ без номеров — целиком на первую строку
                for (size_t i = 0; i < done.size(); ++i) if (done[i].empty()) done[i] = Text::ToWide(lines[i].text);
                { std::lock_guard lock(g_resultMutex); g_done = done; g_waiting = false; if (!any && Text::Trim(answer).empty()) g_resultText = Text::ToWide(Lang::Tr("Нейросеть не ответила — перевести не получилось.")); }
                PostMessageW(g_msgWnd, kResultMsg, 0, 0);
                return;
            }
            std::string text = Ocr(px, w, h);
            std::string answer;
            if (text.size() >= 2) {
                Log::Write("перевод экрана: распознано " + std::to_string(text.size()) + " байт текста");
                answer = Ai::Quiet(std::string("Translate the following text into ") + to.english +
                                   ". Reply with the translation only, keep line breaks, no comments or quotes. If it is already in " + to.english + ", return it as is.\n\n" + text, "", false);
            } else if (Ai::CanSee()) { // Windows не нашла текст (другой алфавит, стилизованный шрифт) — смотрим «глазами» нейросети
                std::vector<uint8_t> bgr(static_cast<size_t>(w) * h * 4);
                std::memcpy(bgr.data(), px.data(), bgr.size());
                const auto jpeg = Screen::EncodeJpeg(bgr.data(), w, h, 90);
                answer = Ai::Quiet(std::string("Read all text in this image and translate it into ") + to.english +
                                   ". Reply with the translation only, keep line breaks. If there is no text, reply: —", Screen::Base64(jpeg), false);
            }
            answer = Text::Trim(answer);
            { std::lock_guard lock(g_resultMutex); g_waiting = false; }
            if (answer.empty() || answer == "—") ShowResult(Text::ToWide(text.empty() ? Lang::Tr("Текст не нашёлся. Выдели область поточнее.") : Lang::Tr("Нейросеть не ответила — перевести не получилось.")));
            else ShowResult(Text::ToWide(answer));
        }).detach();
    }

    // ---------------------------------------------------------------- выделение области
    RECT Selection() {
        RECT r{ std::min(g_from.x, g_to.x), std::min(g_from.y, g_to.y), std::max(g_from.x, g_to.x), std::max(g_from.y, g_to.y) };
        return r;
    }

    // Смешать пиксель кадра (0x00RRGGBB) с цветом c на долю a
    inline void Mix(uint32_t& px, COLORREF c, float a) {
        if (a <= 0) return;
        a = std::min(a, 1.0f);
        const auto ch = [&](int sh, int v) { const int o = (px >> sh) & 0xFF; return static_cast<uint32_t>(o + (v - o) * a) << sh; };
        px = ch(16, GetRValue(c)) | ch(8, GetGValue(c)) | ch(0, GetBValue(c));
    }

    // Матовая плашка прямо в кадре: скруглённая, заливка с прозрачностью и тонкая светлая кромка
    void Pill(std::vector<uint32_t>& f, int x, int y, int w, int h, COLORREF fill, float a, COLORREF edge, float edgeA) {
        const float rad = h * 0.5f;
        for (int yy = std::max(0, y); yy < std::min(g_vh, y + h); ++yy)
            for (int xx = std::max(0, x); xx < std::min(g_vw, x + w); ++xx) {
                const float px = xx + 0.5f, py = yy + 0.5f;
                const float cx = std::clamp(px, x + rad, x + w - rad), cy = y + rad;
                const float d = std::hypot(px - cx, py - cy) - rad; // < 0 — внутри
                if (d > 0.5f) continue;
                const float cover = std::clamp(0.5f - d, 0.0f, 1.0f);
                uint32_t& p = f[static_cast<size_t>(yy) * g_vw + xx];
                Mix(p, fill, a * cover);
                if (d > -1.2f) Mix(p, edge, edgeA * cover * (yy < y + h / 2 ? 1.0f : 0.45f)); // кромка ярче сверху — свет падает сверху
            }
    }

    void PaintSelect(HDC dc) {
        // кадр: затемнённый снимок; внутри выделения — как есть; вокруг — мягкое свечение любимого цвета
        std::vector<uint32_t> frame = g_dim;
        const RECT r = Selection();
        const int sw = r.right - r.left, sh = r.bottom - r.top;
        const bool sel = g_dragging && sw > 1 && sh > 1;
        if (g_dragging)
            for (int y = std::max(0L, r.top); y < std::min<long>(g_vh, r.bottom); ++y)
                std::memcpy(&frame[static_cast<size_t>(y) * g_vw + std::max(0L, r.left)], &g_shot[static_cast<size_t>(y) * g_vw + std::max(0L, r.left)],
                            sizeof(uint32_t) * std::max(0L, std::min<long>(g_vw, r.right) - std::max(0L, r.left)));
        HFONT big = CreateFontW(-17, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI Variable Text");
        HFONT fSmall = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI Variable Text");
        const COLORREF glass = RGB(18, 18, 22), rim = RGB(255, 255, 255), ink = RGB(242, 242, 244);
        std::wstring label;
        RECT labelBox{};
        std::wstring hint;
        RECT hintBox{};
        if (sel) {
            constexpr int kGlow = 16;
            const auto halo = [&](int x, int y) {
                const int dx = std::max({ static_cast<int>(r.left) - x - 1, x - static_cast<int>(r.right), 0 });
                const int dy = std::max({ static_cast<int>(r.top) - y - 1, y - static_cast<int>(r.bottom), 0 });
                if (!dx && !dy) return;
                const float d = std::hypot(static_cast<float>(dx), static_cast<float>(dy));
                uint32_t& p = frame[static_cast<size_t>(y) * g_vw + x];
                if (d <= 1.5f) Mix(p, g_accent, 0.95f);                       // сама рамка — тонкая и чёткая
                else Mix(p, g_accent, 0.42f * std::exp(-(d - 1.5f) / 5.0f));  // ореол быстро тает
            };
            const int x0 = std::max(0, static_cast<int>(r.left) - kGlow), x1 = std::min(g_vw, static_cast<int>(r.right) + kGlow);
            const int y0 = std::max(0, static_cast<int>(r.top) - kGlow), y1 = std::min(g_vh, static_cast<int>(r.bottom) + kGlow);
            for (int y = y0; y < y1; ++y) { // только полоса вокруг: внутри ничего не трогаем — дёшево даже на 4K
                const bool band = y < r.top || y >= r.bottom;
                if (band) for (int x = x0; x < x1; ++x) halo(x, y);
                else {
                    for (int x = x0; x < std::min<int>(x1, r.left); ++x) halo(x, y);
                    for (int x = std::max<int>(x0, r.right); x < x1; ++x) halo(x, y);
                }
            }
            // размер области — плашка под выделением (нет места — над ним)
            label = std::to_wstring(sw) + L" × " + std::to_wstring(sh);
            HGDIOBJ o = SelectObject(dc, fSmall);
            RECT m{};
            DrawTextW(dc, label.c_str(), -1, &m, DT_SINGLELINE | DT_CALCRECT);
            SelectObject(dc, o);
            const int lw = m.right + 22, lh = 26;
            int lx = (r.left + r.right) / 2 - lw / 2, ly = r.bottom + 12;
            if (ly + lh > g_vh - 4) ly = r.top - lh - 12;
            if (ly < 4) ly = r.bottom - lh - 10; // во весь экран — внутри, у нижнего края
            lx = std::clamp(lx, 4, std::max(4, g_vw - lw - 4));
            labelBox = { lx, ly, lx + lw, ly + lh };
            Pill(frame, lx, ly, lw, lh, glass, 0.78f, rim, 0.12f);
        } else if (!g_dragging) {
            hint = Text::ToWide(Lang::Tr(g_mode == 2 ? "Выдели область для снимка · Esc — отмена" : g_mode == 1 ? "Выдели мышкой то, что найти · Esc — отмена" : "Выдели мышкой текст, который перевести · Esc — отмена"));
            // по центру монитора, где мышка (не на стыке двух экранов)
            POINT cur{};
            GetCursorPos(&cur);
            MONITORINFO mi{ sizeof(mi) };
            GetMonitorInfoW(MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST), &mi);
            const int mx = mi.rcMonitor.left - g_vx, mw = mi.rcMonitor.right - mi.rcMonitor.left, my = mi.rcMonitor.top - g_vy;
            HGDIOBJ o = SelectObject(dc, big);
            RECT m{};
            DrawTextW(dc, hint.c_str(), -1, &m, DT_SINGLELINE | DT_CALCRECT);
            SelectObject(dc, o);
            const int pw = m.right + 64, ph = 46, px = mx + (mw - pw) / 2, py = my + 40;
            hintBox = { px, py, px + pw, py + ph };
            // мягкая тень под плашкой, затем стекло
            for (int k = 3; k >= 1; --k) Pill(frame, px - k * 3, py - k * 2 + 6, pw + k * 6, ph + k * 4, RGB(0, 0, 0), 0.10f, RGB(0, 0, 0), 0);
            Pill(frame, px, py, pw, ph, glass, 0.82f, rim, 0.14f);
            Pill(frame, px + 20, py + ph / 2 - 4, 8, 8, g_accent, 1.0f, rim, 0.35f); // точка любимого цвета — «готова»
        }
        BITMAPINFO bi{};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), g_vw, -g_vh, 1, 32, BI_RGB };
        SetDIBitsToDevice(dc, 0, 0, g_vw, g_vh, 0, 0, 0, g_vh, frame.data(), &bi, DIB_RGB_COLORS);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, ink);
        if (sel) {
            // уголки — белые скобки поверх рамки: видно, за что «держится» выделение
            const int len = std::min({ 18, sw / 3 + 2, sh / 3 + 2 });
            HPEN pen = CreatePen(PS_SOLID, 3, RGB(255, 255, 255));
            HGDIOBJ old = SelectObject(dc, pen);
            const int L0 = r.left - 1, T0 = r.top - 1, R0 = r.right, B0 = r.bottom;
            const POINT c[4][3] = { { { L0, T0 + len }, { L0, T0 }, { L0 + len, T0 } }, { { R0 - len, T0 }, { R0, T0 }, { R0, T0 + len } },
                                    { { L0, B0 - len }, { L0, B0 }, { L0 + len, B0 } }, { { R0 - len, B0 }, { R0, B0 }, { R0, B0 - len } } };
            for (const auto& k : c) Polyline(dc, k, 3);
            SelectObject(dc, old);
            DeleteObject(pen);
            HGDIOBJ o = SelectObject(dc, fSmall);
            DrawTextW(dc, label.c_str(), -1, &labelBox, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, o);
        } else if (!hint.empty()) {
            HGDIOBJ o = SelectObject(dc, big);
            RECT t = hintBox;
            t.left += 22; // место под точку слева
            DrawTextW(dc, hint.c_str(), -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, o);
        }
        DeleteObject(big);
        DeleteObject(fSmall);
    }

    void CopyShot(const std::vector<uint32_t>& px, int w, int h);
    LRESULT CALLBACK SelectProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            PaintSelect(dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_DESTROY: if (g_selectWnd == hwnd) g_selectWnd = nullptr; return 0; // закрыли не нашими путями (Alt+F4) — иначе следующие выделения молча не открывались
        case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr, IDC_CROSS)); return TRUE;
        case WM_LBUTTONDOWN:
            g_from = g_to = POINT{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
            g_dragging = true;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_MOUSEMOVE:
            if (g_dragging) { g_to = POINT{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) }; InvalidateRect(hwnd, nullptr, FALSE); }
            return 0;
        case WM_LBUTTONUP: {
            if (!g_dragging) return 0;
            g_dragging = false;
            ReleaseCapture();
            const RECT r = Selection();
            DestroyWindow(hwnd);
            g_selectWnd = nullptr;
            const int w = r.right - r.left, h = r.bottom - r.top;
            if (w < 8 || h < 8) return 0; // просто щёлкнули — ничего
            std::vector<uint32_t> crop(static_cast<size_t>(w) * h);
            for (int y = 0; y < h; ++y) std::memcpy(&crop[static_cast<size_t>(y) * w], &g_shot[static_cast<size_t>(r.top + y) * g_vw + r.left], sizeof(uint32_t) * w);
            g_resultNear = RECT{ r.left + g_vx, r.top + g_vy, r.right + g_vx, r.bottom + g_vy };
            if (g_mode == 1) { ScreenSearch::Show(std::move(crop), w, h, g_resultNear); return 0; }
            if (g_mode == 2) { CopyShot(crop, w, h); return 0; }
            { std::lock_guard lock(g_resultMutex); g_crop = crop; g_cropW = w; g_cropH = h; g_lines.clear(); g_done.clear(); g_waiting = true; g_copied = false; g_resultText = Text::ToWide(Lang::Tr("перевожу…")); }
            PostMessageW(g_msgWnd, kResultMsg, 0, 0);
            Translate(std::move(crop), w, h);
            return 0;
        }
        case WM_RBUTTONDOWN:
        case WM_KEYDOWN:
            if (msg == WM_RBUTTONDOWN || wp == VK_ESCAPE) { DestroyWindow(hwnd); g_selectWnd = nullptr; }
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // снимок области — в буфер обмена (CF_DIB, строки снизу вверх — так понимают все программы)
    void CopyShot(const std::vector<uint32_t>& px, int w, int h) {
        const size_t bytes = static_cast<size_t>(w) * h * 4;
        HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + bytes);
        if (!mem) return;
        auto* bi = static_cast<BITMAPINFOHEADER*>(GlobalLock(mem));
        *bi = BITMAPINFOHEADER{ sizeof(BITMAPINFOHEADER), w, h, 1, 32, BI_RGB };
        auto* dst = reinterpret_cast<uint32_t*>(bi + 1);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) dst[static_cast<size_t>(h - 1 - y) * w + x] = px[static_cast<size_t>(y) * w + x] | 0xFF000000u;
        GlobalUnlock(mem);
        if (OpenClipboard(g_msgWnd)) {
            EmptyClipboard();
            if (!SetClipboardData(CF_DIB, mem)) GlobalFree(mem);
            CloseClipboard();
            Log::Write("снимок области: " + std::to_string(w) + "×" + std::to_string(h) + " в буфере обмена");
        } else GlobalFree(mem);
    }

    // Ctrl+Alt: нажали вместе и отпустили, ничего больше не трогая, — выделение для снимка ([screenshot] chord, по умолч. вкл)
    HHOOK g_chordHook = nullptr;
    LRESULT CALLBACK ChordHook(int code, WPARAM wp, LPARAM lp) {
        static bool ctrl = false, alt = false, both = false, spoiled = false;
        if (code == HC_ACTION) {
            const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
            const bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
            const DWORD vk = k->vkCode;
            const bool isCtrl = vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_CONTROL, isAlt = vk == VK_LMENU || vk == VK_RMENU || vk == VK_MENU;
            if (k->flags & LLKHF_INJECTED) {}
            else if (isCtrl || isAlt) {
                (isCtrl ? ctrl : alt) = down;
                if (ctrl && alt) both = true;
                if (!ctrl && !alt) {
                    if (both && !spoiled && g_msgWnd) { PostMessageW(g_msgWnd, kShotMsg, 0, 0); Log::Write("снимок: Ctrl+Alt"); }
                    both = spoiled = false;
                }
            } else if (down && (ctrl || alt)) spoiled = true; // это было сочетание (Ctrl+Alt+Del, Ctrl+C…) — не снимок
        }
        return CallNextHookEx(nullptr, code, wp, lp);
    }

    void BeginSelect(int mode) {
        if (g_selectWnd && !IsWindow(g_selectWnd)) g_selectWnd = nullptr;
        if (g_selectWnd) return;
        g_mode = mode;
        {
            const auto c = Theme::Accent();
            g_accent = RGB(static_cast<int>(std::clamp(c.r, 0.0f, 1.0f) * 255), static_cast<int>(std::clamp(c.g, 0.0f, 1.0f) * 255),
                           static_cast<int>(std::clamp(c.b, 0.0f, 1.0f) * 255));
        }
        if (mode == 1) { ScreenSearch::Close(); if (Ai::Enabled() && Ai::CanSee()) Ai::Prewarm(); }
        const bool aiEngine = Config::Value("translate", "engine", "fast") == "ai";
        if (mode == 0 && aiEngine) Ai::Prewarm(); // пока выделяют — модель уже грузится
        if (mode == 0 && (!aiEngine || !Ai::Enabled() || !g_app.aiReady)) OfflineTranslate::Prewarm(); // быстрый перевод — сервер просыпается, пока выделяют
        if (g_resultWnd) { DestroyWindow(g_resultWnd); g_resultWnd = nullptr; }
        g_vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        g_vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        g_vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        g_vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        g_shot.assign(static_cast<size_t>(g_vw) * g_vh, 0);
        HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
        BITMAPINFO bi{};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), g_vw, -g_vh, 1, 32, BI_RGB };
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(mem, bmp);
        BitBlt(mem, 0, 0, g_vw, g_vh, screen, g_vx, g_vy, SRCCOPY | CAPTUREBLT);
        std::memcpy(g_shot.data(), bits, g_shot.size() * 4);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);
        g_dim.resize(g_shot.size());
        for (size_t i = 0; i < g_shot.size(); ++i) { // затемнить с лёгким фиолетовым оттенком
            const uint32_t p = g_shot[i];
            const uint32_t b = (p & 255) * 45 / 100 + 14, g = ((p >> 8) & 255) * 42 / 100 + 6, r = ((p >> 16) & 255) * 45 / 100 + 12;
            g_dim[i] = (std::min(r, 255u) << 16) | (std::min(g, 255u) << 8) | std::min(b, 255u);
        }
        g_dragging = false;
        g_selectWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"ZaviriaTranslateSelect", L"", WS_POPUP, g_vx, g_vy, g_vw, g_vh, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        ShowWindow(g_selectWnd, SW_SHOW);
        SetForegroundWindow(g_selectWnd);
        SetFocus(g_selectWnd);
    }

    // ---------------------------------------------------------------- окошко с переводом
    // Перевод прямо на экране: окно лежит на выделенной области (с рамкой любимого цвета — видно, что переведено),
    // внутри — её снимок, а на месте каждой строки — перевод на фоне того же цвета. Текст выделяется мышкой, как в
    // обычном редакторе (двойной щелчок — слово, Ctrl+A — всё), Ctrl+C или кнопка — скопировать. Закрывается по Esc
    // или щелчку мимо переведённой области.
    constexpr int kFrame = 3; // рамка вокруг области: окно на столько больше выделения с каждой стороны
    uint32_t AverageAround(const RECT& r) { // цвет фона вокруг строки — по краям её рамки
        uint64_t sr = 0, sg = 0, sb = 0, n = 0;
        auto take = [&](int x, int y) {
            if (x < 0 || y < 0 || x >= g_cropW || y >= g_cropH) return;
            const uint32_t p = g_crop[static_cast<size_t>(y) * g_cropW + x];
            sr += (p >> 16) & 255; sg += (p >> 8) & 255; sb += p & 255; ++n;
        };
        for (int x = r.left - 2; x <= r.right + 2; ++x) { take(x, r.top - 2); take(x, r.bottom + 1); }
        for (int y = r.top; y <= r.bottom; ++y) { take(r.left - 3, y); take(r.right + 2, y); }
        if (!n) return 0x202020;
        return static_cast<uint32_t>(((sr / n) << 16) | ((sg / n) << 8) | (sb / n));
    }

    // Раскладка перевода: абзацы (строки OCR или один ответ целиком), каждый разбит на ряды; у каждой буквы — своя x.
    // Выделение хранится как пара «абзац, буква» — так копируется ровно то, что подсвечено.
    struct Row { int start = 0, end = 0; int x = 0, y = 0, h = 0; std::vector<int> dx; }; // dx[k] — правый край буквы start+k от x
    struct Para { std::wstring text; RECT box{}; COLORREF bg = 0, ink = 0; int size = 14; std::vector<Row> rows; };
    std::vector<Para> g_paras;
    struct Caret { int para = -1, pos = 0; };
    Caret g_anchor, g_caret;
    bool g_selecting = false;

    HFONT MakeFont(int size, int weight = FW_NORMAL) {
        return CreateFontW(-size, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    }
    // ряды абзаца: жадный перенос по пробелам в пределах width
    void WrapPara(HDC dc, Para& p, int width, int top, int left, int rowH) {
        p.rows.clear();
        HFONT f = MakeFont(p.size);
        HGDIOBJ old = SelectObject(dc, f);
        const int n = static_cast<int>(p.text.size());
        int at = 0, y = top;
        std::vector<int> ext(static_cast<size_t>(std::max(1, n)));
        while (true) {
            int fit = 0;
            SIZE sz{};
            if (n > at) GetTextExtentExPointW(dc, p.text.c_str() + at, n - at, std::max(1, width), &fit, ext.data(), &sz);
            int end = n;
            if (fit < n - at) {
                end = at + std::max(1, fit);
                for (int k = end; k > at + 1; --k) if (p.text[k - 1] == L' ') { end = k; break; }
            }
            Row row;
            row.start = at; row.end = end; row.x = left; row.y = y; row.h = rowH;
            if (end > at) {
                row.dx.resize(static_cast<size_t>(end - at));
                GetTextExtentExPointW(dc, p.text.c_str() + at, end - at, 0, nullptr, row.dx.data(), &sz);
            }
            p.rows.push_back(std::move(row));
            y += rowH;
            if (end >= n) break;
            at = end;
        }
        SelectObject(dc, old);
        DeleteObject(f);
    }
    // строит g_paras по готовому переводу (под замком g_resultMutex)
    void BuildLayout(HDC dc, const RECT& rc) {
        g_paras.clear();
        const int inner = rc.right - kFrame * 2;
        if (!g_lines.empty()) {
            for (size_t i = 0; i < g_lines.size() && i < g_done.size(); ++i) {
                Para p;
                p.text = g_done[i];
                RECT r = g_lines[i].r;
                const uint32_t bg = AverageAround(r);
                const int br = (bg >> 16) & 255, bgc = (bg >> 8) & 255, bb = bg & 255;
                p.bg = RGB(br, bgc, bb);
                p.ink = br * 299 + bgc * 587 + bb * 114 < 140000 ? RGB(245, 245, 248) : RGB(20, 20, 24);
                // Перевод бывает длиннее оригинала: размер почти как у оригинала (не меньше 85 %), строке можно занять
                // ширину окна, а если и так не влезает — перенос вниз, плашка растёт.
                const int lineH = r.bottom - r.top;
                const int base = std::max(11, static_cast<int>(lineH * 0.95f)), minSize = std::max(11, static_cast<int>(base * 0.85f));
                InflateRect(&r, 2, 2);
                const LONG wideRight = inner - 4;
                int size = base, textW = 0;
                for (; size >= minSize; --size) {
                    HFONT f = MakeFont(size);
                    HGDIOBJ old = SelectObject(dc, f);
                    SIZE sz{};
                    GetTextExtentPoint32W(dc, p.text.c_str(), static_cast<int>(p.text.size()), &sz);
                    SelectObject(dc, old);
                    DeleteObject(f);
                    textW = sz.cx;
                    if (textW <= wideRight - r.left - 2) break;
                }
                p.size = std::max(size, minSize);
                RECT box = r;
                box.right = std::max<LONG>(box.right, std::min<LONG>(wideRight, r.left + textW + 6));
                const int rowH = std::max(lineH + 2, static_cast<int>(p.size * 1.25f));
                WrapPara(dc, p, box.right - box.left - 2, 0, 0, rowH);
                const int textH = static_cast<int>(p.rows.size()) * rowH;
                box.bottom = std::max<LONG>(box.bottom, box.top + textH + 2);
                const int top = p.rows.size() == 1 ? box.top + (box.bottom - box.top - rowH) / 2 : box.top + 1;
                for (auto& row : p.rows) { row.x += box.left + 1 + kFrame; row.y += top + kFrame; }
                OffsetRect(&box, kFrame, kFrame);
                p.box = box;
                g_paras.push_back(std::move(p));
            }
        } else if (!g_waiting && !g_resultText.empty()) { // перевод без строк (нейросеть «глазами») или сообщение — одной плашкой сверху
            Para p;
            p.text = g_resultText;
            p.bg = RGB(30, 26, 38);
            p.ink = RGB(240, 238, 246);
            p.size = 15;
            const int pad = 10;
            WrapPara(dc, p, std::max(80, inner - pad * 2 - 8), 0, 0, 20);
            const int h = static_cast<int>(p.rows.size()) * 20;
            p.box = RECT{ kFrame + 4, kFrame + 4, kFrame + inner - 4, kFrame + 4 + h + pad * 2 };
            for (auto& row : p.rows) { row.x += p.box.left + pad; row.y += p.box.top + pad; }
            g_paras.push_back(std::move(p));
        }
    }
    bool Before(const Caret& a, const Caret& b) { return a.para < b.para || (a.para == b.para && a.pos < b.pos); }
    bool HasSelection() { return g_anchor.para >= 0 && g_caret.para >= 0 && (g_anchor.para != g_caret.para || g_anchor.pos != g_caret.pos); }
    // буква под точкой (или ближайшая); inside — точка над плашкой перевода
    Caret HitTest(POINT pt, bool* inside = nullptr) {
        Caret best;
        int bestDist = INT_MAX;
        if (inside) *inside = false;
        for (int i = 0; i < static_cast<int>(g_paras.size()); ++i) {
            const auto& p = g_paras[i];
            if (inside && PtInRect(&p.box, pt)) *inside = true;
            for (const auto& row : p.rows) {
                const int dy = pt.y < row.y ? row.y - pt.y : pt.y >= row.y + row.h ? pt.y - (row.y + row.h) + 1 : 0;
                const int width = row.dx.empty() ? 0 : row.dx.back();
                const int dxOut = pt.x < row.x ? row.x - pt.x : pt.x > row.x + width ? pt.x - row.x - width : 0;
                const int dist = dy * 4 + dxOut;
                if (dist >= bestDist) continue;
                bestDist = dist;
                int pos = row.start;
                for (size_t k = 0; k < row.dx.size(); ++k) {
                    const int left = k ? row.dx[k - 1] : 0, mid = (left + row.dx[k]) / 2;
                    if (pt.x - row.x > mid) pos = row.start + static_cast<int>(k) + 1;
                }
                best = { i, pos };
            }
        }
        return best;
    }
    std::wstring SelectedText(bool all) {
        std::wstring out;
        if (g_paras.empty()) return out;
        Caret a = g_anchor, b = g_caret;
        if (all || !HasSelection()) { a = { 0, 0 }; b = { static_cast<int>(g_paras.size()) - 1, static_cast<int>(g_paras.back().text.size()) }; }
        if (Before(b, a)) std::swap(a, b);
        for (int i = a.para; i <= b.para && i < static_cast<int>(g_paras.size()); ++i) {
            const auto& t = g_paras[i].text;
            const int from = i == a.para ? a.pos : 0, to = i == b.para ? b.pos : static_cast<int>(t.size());
            if (to > from) out += t.substr(from, to - from);
            if (i < b.para) out += L"\r\n";
        }
        return out;
    }
    void CopyText(HWND hwnd, const std::wstring& text) {
        if (text.empty() || !OpenClipboard(hwnd)) return;
        EmptyClipboard();
        if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
            std::memcpy(GlobalLock(mem), text.c_str(), (text.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
        }
        CloseClipboard();
    }

    void PaintResult(HDC dc, const RECT& rc) {
        std::lock_guard lock(g_resultMutex);
        HBRUSH frameBrush = CreateSolidBrush(g_accent);
        FillRect(dc, &rc, frameBrush); // рамка: всё окно акцентом, сверху — снимок с отступом kFrame
        DeleteObject(frameBrush);
        if (!g_crop.empty()) {
            BITMAPINFO bi{};
            bi.bmiHeader = { sizeof(BITMAPINFOHEADER), g_cropW, -g_cropH, 1, 32, BI_RGB };
            SetDIBitsToDevice(dc, kFrame, kFrame, g_cropW, g_cropH, 0, 0, 0, g_cropH, g_crop.data(), &bi, DIB_RGB_COLORS);
        }
        SetBkMode(dc, TRANSPARENT);
        const bool ready = !g_waiting && (!g_done.empty() || !g_resultText.empty());
        if (ready && g_paras.empty()) BuildLayout(dc, rc);
        Caret a = g_anchor, b = g_caret;
        if (Before(b, a)) std::swap(a, b);
        const bool sel = HasSelection();
        for (int i = 0; ready && i < static_cast<int>(g_paras.size()); ++i) {
            const auto& p = g_paras[i];
            HBRUSH fill = CreateSolidBrush(p.bg);
            FillRect(dc, &p.box, fill);
            DeleteObject(fill);
            HFONT f = MakeFont(p.size);
            HGDIOBJ old = SelectObject(dc, f);
            TEXTMETRICW tm{};
            GetTextMetricsW(dc, &tm);
            for (const auto& row : p.rows) {
                const int ty = row.y + (row.h - tm.tmHeight) / 2;
                const bool rowSel = sel && i >= a.para && i <= b.para;
                const int from = rowSel ? std::max(row.start, i == a.para ? a.pos : row.start) : 0;
                const int to = rowSel ? std::min(row.end, i == b.para ? b.pos : row.end) : 0;
                if (rowSel && to > from) { // подсветка выделенного — любимым цветом, буквы на ней светлые
                    const int x0 = from > row.start ? row.dx[static_cast<size_t>(from - row.start - 1)] : 0;
                    const int x1 = row.dx[static_cast<size_t>(to - row.start - 1)];
                    RECT hl{ row.x + x0, row.y, row.x + x1, row.y + row.h };
                    HBRUSH hb = CreateSolidBrush(g_accent);
                    FillRect(dc, &hl, hb);
                    DeleteObject(hb);
                    for (int k = row.start; k < row.end; ++k) {
                        SetTextColor(dc, k >= from && k < to ? RGB(252, 252, 255) : p.ink);
                        const int x = row.x + (k > row.start ? row.dx[static_cast<size_t>(k - row.start - 1)] : 0);
                        TextOutW(dc, x, ty, p.text.c_str() + k, 1);
                    }
                } else {
                    SetTextColor(dc, p.ink);
                    TextOutW(dc, row.x, ty, p.text.c_str() + row.start, row.end - row.start);
                }
            }
            SelectObject(dc, old);
            DeleteObject(f);
        }
        // кнопка «копировать» — в правом верхнем углу
        if (ready && !g_paras.empty()) {
            HFONT f = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            HGDIOBJ old = SelectObject(dc, f);
            const std::wstring label = Text::ToWide(Lang::Tr(g_copied ? "скопировано ✓" : sel ? "копировать выделенное" : "копировать"));
            RECT calc{ 0, 0, 0, 0 };
            DrawTextW(dc, label.c_str(), -1, &calc, DT_SINGLELINE | DT_CALCRECT | DT_NOPREFIX);
            g_copyRect = RECT{ rc.right - kFrame - calc.right - 26, kFrame + 6, rc.right - kFrame - 6, kFrame + 6 + calc.bottom + 10 };
            HBRUSH bb2 = CreateSolidBrush(g_copyHover ? RGB(70, 52, 110) : RGB(30, 22, 42));
            HPEN pen = CreatePen(PS_SOLID, 1, g_accent);
            HGDIOBJ ob = SelectObject(dc, bb2), op = SelectObject(dc, pen);
            RoundRect(dc, g_copyRect.left, g_copyRect.top, g_copyRect.right, g_copyRect.bottom, 12, 12);
            SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(bb2); DeleteObject(pen);
            SetTextColor(dc, RGB(240, 236, 248));
            RECT tr = g_copyRect;
            DrawTextW(dc, label.c_str(), -1, &tr, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
            SelectObject(dc, old); DeleteObject(f);
        } else g_copyRect = RECT{};
        if (!ready) { // ждём — маленькая плашка с состоянием в углу
            const std::wstring text = g_resultText;
            HFONT f = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            HGDIOBJ old = SelectObject(dc, f);
            RECT calc{ 0, 0, std::max(120L, rc.right - 16), 0 };
            DrawTextW(dc, text.c_str(), -1, &calc, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
            RECT plate{ rc.right - kFrame - calc.right - 22, kFrame + 6, rc.right - kFrame - 6, kFrame + 6 + calc.bottom + 12 };
            if (plate.left < kFrame + 6) plate.left = kFrame + 6;
            HBRUSH b2 = CreateSolidBrush(RGB(30, 22, 42));
            HPEN pn = CreatePen(PS_SOLID, 1, g_accent);
            HGDIOBJ ob = SelectObject(dc, b2), op = SelectObject(dc, pn);
            RoundRect(dc, plate.left, plate.top, plate.right, plate.bottom, 14, 14);
            SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b2); DeleteObject(pn);
            SetTextColor(dc, RGB(240, 236, 248));
            RECT tr{ plate.left + 8, plate.top + 6, plate.right - 8, plate.bottom - 4 };
            DrawTextW(dc, text.c_str(), -1, &tr, DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(dc, old); DeleteObject(f);
        }
    }

    void CloseResult(HWND hwnd) { DestroyWindow(hwnd); g_resultWnd = nullptr; }

    LRESULT CALLBACK ResultProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc; GetClientRect(hwnd, &rc);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
            HGDIOBJ old = SelectObject(mem, bmp);
            PaintResult(mem, rc);
            BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_SETCURSOR: {
            POINT p; GetCursorPos(&p); ScreenToClient(hwnd, &p);
            bool overText = false;
            { std::lock_guard lock(g_resultMutex); HitTest(p, &overText); }
            SetCursor(LoadCursorW(nullptr, PtInRect(&g_copyRect, p) ? IDC_HAND : overText ? IDC_IBEAM : IDC_ARROW));
            return TRUE;
        }
        case WM_MOUSEMOVE: {
            const POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            const bool over = PtInRect(&g_copyRect, p) != FALSE;
            if (over != g_copyHover) { g_copyHover = over; InvalidateRect(hwnd, nullptr, FALSE); }
            if (g_selecting) {
                std::lock_guard lock(g_resultMutex);
                const Caret c = HitTest(p);
                if (c.para >= 0 && (c.para != g_caret.para || c.pos != g_caret.pos)) { g_caret = c; g_copied = false; InvalidateRect(hwnd, nullptr, FALSE); }
            }
            return 0;
        }
        case WM_LBUTTONDOWN: { // по кнопке — скопировать; по тексту — начать выделение; щелчок внутри области окно не закрывает
            const POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (PtInRect(&g_copyRect, p)) {
                std::wstring text;
                { std::lock_guard lock(g_resultMutex); text = SelectedText(false); }
                CopyText(hwnd, text);
                g_copied = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            {
                std::lock_guard lock(g_resultMutex);
                bool inside = false;
                const Caret c = HitTest(p, &inside);
                g_anchor = g_caret = inside ? c : Caret{};
                g_selecting = inside;
            }
            if (g_selecting) SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP:
            if (g_selecting) { g_selecting = false; ReleaseCapture(); }
            return 0;
        case WM_LBUTTONDBLCLK: { // двойной щелчок — слово
            const POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            std::lock_guard lock(g_resultMutex);
            bool inside = false;
            const Caret c = HitTest(p, &inside);
            if (!inside || c.para < 0) return 0;
            const auto& t = g_paras[c.para].text;
            auto word = [&](int k) { return k >= 0 && k < static_cast<int>(t.size()) && (IsCharAlphaNumericW(t[k]) || t[k] == L'-' || t[k] == L'\''); };
            int from = c.pos, to = c.pos;
            if (!word(from) && word(from - 1)) from = to = c.pos - 1;
            while (word(from - 1)) --from;
            while (word(to)) ++to;
            g_anchor = { c.para, from };
            g_caret = { c.para, std::max(to, from) };
            g_copied = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { CloseResult(hwnd); return 0; }
            if (GetKeyState(VK_CONTROL) & 0x8000) {
                if (wp == 'A') { // Ctrl+A — выделить всё
                    std::lock_guard lock(g_resultMutex);
                    if (!g_paras.empty()) { g_anchor = { 0, 0 }; g_caret = { static_cast<int>(g_paras.size()) - 1, static_cast<int>(g_paras.back().text.size()) }; }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                if (wp == 'C' || wp == VK_INSERT) { // Ctrl+C — выделенное (или всё), окно остаётся
                    std::wstring text;
                    { std::lock_guard lock(g_resultMutex); text = SelectedText(false); }
                    CopyText(hwnd, text);
                    g_copied = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) CloseResult(hwnd); // щёлкнули мимо переведённой области — закрыть
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void UpdateResult() {
        RECT r = g_resultNear; // окно — на выделении, с рамкой вокруг
        InflateRect(&r, kFrame, kFrame);
        { std::lock_guard lock(g_resultMutex); g_paras.clear(); g_anchor = g_caret = Caret{}; g_selecting = false; }
        if (!g_resultWnd) {
            g_resultWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"ZaviriaTranslateResult", L"ZAVIRIA", WS_POPUP, r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            ShowWindow(g_resultWnd, SW_SHOW);
            SetForegroundWindow(g_resultWnd);
        } else SetWindowPos(g_resultWnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
        InvalidateRect(g_resultWnd, nullptr, FALSE);
    }

    LRESULT CALLBACK MsgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_HOTKEY: if (wp == kHotkeyId) BeginSelect(0); else if (wp == kSearchHotkeyId) BeginSelect(1); return 0;
        case kRunMsg: BeginSelect(0); return 0;
        case kRunSearchMsg: BeginSelect(1); return 0;
        case kShotMsg: if (wp == 1 || Config::Value("screenshot", "chord", "1") == "1") BeginSelect(2); return 0; // 1 — из меню, без оглядки на сочетание
        case kReloadMsg: Register(); return 0;
        case kResultMsg: UpdateResult(); return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void Loop() {
        const HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.hInstance = inst;
        wc.lpfnWndProc = MsgProc;
        wc.lpszClassName = L"ZaviriaTranslate";
        RegisterClassW(&wc);
        wc.lpfnWndProc = SelectProc;
        wc.lpszClassName = L"ZaviriaTranslateSelect";
        RegisterClassW(&wc);
        wc.lpfnWndProc = ResultProc;
        wc.lpszClassName = L"ZaviriaTranslateResult";
        wc.style = CS_DBLCLKS;
        RegisterClassW(&wc);
        ScreenSearch::RegisterClasses(inst);
        g_msgWnd = CreateWindowExW(0, L"ZaviriaTranslate", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
        Register();
        std::thread([inst] { // свой поток: долгий OCR/перевод в этом не должен задерживать клавиатуру
            g_chordHook = SetWindowsHookExW(WH_KEYBOARD_LL, ChordHook, inst, 0);
            MSG m{};
            while (GetMessageW(&m, nullptr, 0, 0) > 0) {}
        }).detach();
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

void ScreenTranslate::Start() { std::thread(Loop).detach(); }
void ScreenTranslate::Reload() { if (g_msgWnd) PostMessageW(g_msgWnd, kReloadMsg, 0, 0); }
void ScreenTranslate::Run() { if (g_msgWnd) PostMessageW(g_msgWnd, kRunMsg, 0, 0); }
void ScreenTranslate::RunShot() { if (g_msgWnd) PostMessageW(g_msgWnd, kShotMsg, 1, 0); }
void ScreenTranslate::RunSearch() { if (g_msgWnd) PostMessageW(g_msgWnd, kRunSearchMsg, 0, 0); }
std::string ScreenTranslate::Recognize(const std::vector<uint32_t>& px, int w, int h) { return Ocr(px, w, h); }
const ScreenTranslate::Language* ScreenTranslate::Languages(int& count) {
    count = static_cast<int>(std::size(kLanguages));
    return kLanguages;
}
