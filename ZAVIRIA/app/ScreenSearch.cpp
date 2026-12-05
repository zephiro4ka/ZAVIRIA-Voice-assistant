#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ScreenSearch.h"

#include "Json.h"
#include "Lang.h"
#include "LocalAi.h"
#include "Log.h"
#include "Screen.h"
#include "ScreenTranslate.h"
#include "Settings.h"
#include "State.h"
#include "TextUtils.h"
#include "ThemeCore.h"

#include "Http.h"

#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#pragma comment(lib, "msimg32.lib") // GradientFill
#pragma comment(lib, "dwmapi")

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace {
    constexpr UINT kUpdateMsg = WM_APP + 40;
    constexpr int kEditId = 501;

    struct Result { std::string title, url, site, snippet; };

    // ---------------------------------------------------------------- состояние окошка (один экземпляр)
    std::mutex g_mutex;
    HWND g_wnd = nullptr, g_edit = nullptr;
    HFONT g_fTitle = nullptr, g_fBody = nullptr, g_fSmall = nullptr, g_fLabel = nullptr, g_fEdit = nullptr;
    HBRUSH g_editBrush = nullptr;
    std::atomic<int> g_gen{ 0 };          // номер выделения: ответы старых потоков отбрасываются
    std::vector<uint32_t> g_px;
    int g_w = 0, g_h = 0;
    std::string g_ocr, g_query, g_answer, g_status, g_asked;
    std::vector<Result> g_exact, g_similar;
    bool g_busy = false, g_copiedImage = false;
    DWORD g_keepUntil = 0;                // открыли ссылку — окно не закрывается, пока браузер забирает фокус

    // ---------------------------------------------------------------- цвета и размеры из темы приложения
    struct Palette { COLORREF bg, bgTop, field, line, hover, ink, soft, muted, accent, ava, onAccent; } g_c{};
    COLORREF Ref(const Theme::Color& c) { // Theme::Color хранит каналы 0…255 (не 0…1 — иначе любой фон становился белым)
        return RGB(static_cast<int>(std::clamp(c.r, 0.0f, 255.0f)), static_cast<int>(std::clamp(c.g, 0.0f, 255.0f)),
                   static_cast<int>(std::clamp(c.b, 0.0f, 255.0f)));
    }
    COLORREF Mix(COLORREF a, COLORREF b, float t) {
        auto ch = [&](int s) { return static_cast<int>(((a >> s) & 255) * (1 - t) + ((b >> s) & 255) * t); };
        return RGB(ch(0), ch(8), ch(16));
    }
    void TakePalette() { // токены нового оформления (как в настройках): графит / молочный, линия Ави сверху
        const bool light = Theme::Light() || Theme::Paper();
        g_c.bg = light ? RGB(243, 241, 237) : RGB(19, 19, 23);
        g_c.ava = light ? RGB(110, 70, 224) : RGB(165, 139, 255);
        g_c.accent = light ? RGB(91, 43, 201) : RGB(140, 108, 255);
        g_c.bgTop = Mix(g_c.bg, g_c.accent, light ? 0.07f : 0.13f); // мягкий ореол у верхнего края
        g_c.ink = light ? RGB(28, 28, 33) : RGB(242, 242, 244);
        g_c.soft = Mix(g_c.bg, g_c.ink, 0.80f);
        g_c.muted = Mix(g_c.bg, g_c.ink, 0.56f);
        g_c.field = Mix(g_c.bg, light ? RGB(255, 255, 255) : RGB(255, 255, 255), light ? 0.70f : 0.06f);
        g_c.hover = Mix(g_c.bg, light ? RGB(0, 0, 0) : RGB(255, 255, 255), light ? 0.06f : 0.10f);
        g_c.line = Mix(g_c.bg, light ? RGB(20, 22, 30) : RGB(255, 255, 255), light ? 0.10f : 0.09f);
        g_c.onAccent = RGB(250, 250, 252);
    }
    int Px(float v) { return static_cast<int>(v * std::max(1.0f, Theme::dpi) + 0.5f); }

    void MakeFonts() {
        for (HFONT* f : { &g_fTitle, &g_fBody, &g_fSmall, &g_fLabel, &g_fEdit }) if (*f) { DeleteObject(*f); *f = nullptr; }
        auto font = [](int size, int weight) {
            return CreateFontW(-Px(static_cast<float>(size)), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI Variable Text");
        };
        g_fTitle = font(15, FW_SEMIBOLD);
        g_fBody = font(14, FW_NORMAL);
        g_fSmall = font(13, FW_NORMAL);
        g_fLabel = font(11, FW_SEMIBOLD);
        g_fEdit = font(14, FW_NORMAL);
    }

    // ---------------------------------------------------------------- поиск в интернете (DuckDuckGo, страница без скриптов)
    std::string Unescape(std::string s) {
        static const std::pair<const char*, const char*> kEnt[] = { { "&amp;", "&" }, { "&quot;", "\"" }, { "&#x27;", "'" }, { "&#39;", "'" },
                                                                    { "&lt;", "<" }, { "&gt;", ">" }, { "&nbsp;", " " } };
        for (const auto& [from, to] : kEnt)
            for (size_t at; (at = s.find(from)) != std::string::npos;) s.replace(at, std::strlen(from), to);
        return s;
    }
    std::string StripTags(const std::string& html) {
        std::string out;
        bool tag = false;
        for (char c : html) {
            if (c == '<') tag = true;
            else if (c == '>') tag = false;
            else if (!tag) out.push_back(c);
        }
        return Text::Trim(Unescape(out));
    }
    std::string UrlDecode(const std::string& s) {
        std::string out;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size() && isxdigit(static_cast<unsigned char>(s[i + 1])) && isxdigit(static_cast<unsigned char>(s[i + 2]))) {
                out.push_back(static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16)));
                i += 2;
            } else out.push_back(s[i] == '+' ? ' ' : s[i]);
        }
        return out;
    }
    std::string SiteOf(const std::string& url) {
        size_t from = url.find("://");
        from = from == std::string::npos ? 0 : from + 3;
        std::string host = url.substr(from, url.find('/', from) - from);
        if (host.rfind("www.", 0) == 0) host = host.substr(4);
        return host;
    }
    std::vector<Result> WebSearch(const std::string& query, size_t limit) {
        std::vector<Result> out;
        if (Text::Trim(query).empty()) return out;
        const std::string html = Http::Get("https://html.duckduckgo.com/html/?q=" + Text::UrlEncode(query) + "&kl=" + (Lang::IsEnglish() ? "us-en" : "ru-ru"), 8000);
        for (size_t at = html.find("class=\"result__a\""); at != std::string::npos && out.size() < limit; at = html.find("class=\"result__a\"", at + 10)) {
            const size_t href = html.find("href=\"", at);
            if (href == std::string::npos) break;
            const size_t hrefEnd = html.find('"', href + 6);
            std::string link = Unescape(html.substr(href + 6, hrefEnd - href - 6));
            if (const size_t u = link.find("uddg="); u != std::string::npos) link = UrlDecode(link.substr(u + 5, link.find('&', u) - u - 5));
            if (link.rfind("//", 0) == 0) link = "https:" + link;
            if (link.rfind("http://", 0) != 0 && link.rfind("https://", 0) != 0) continue;
            if (link.find("duckduckgo.com/y.js") != std::string::npos) continue; // реклама
            const size_t titleEnd = html.find("</a>", hrefEnd);
            const std::string title = StripTags(html.substr(html.find('>', hrefEnd) + 1, titleEnd - html.find('>', hrefEnd) - 1));
            std::string snippet;
            const size_t next = html.find("class=\"result__a\"", at + 10);
            if (const size_t sn = html.find("class=\"result__snippet\"", titleEnd); sn != std::string::npos && sn < next) {
                const size_t open = html.find('>', sn), close = html.find("</a>", open);
                if (open != std::string::npos && close != std::string::npos) snippet = StripTags(html.substr(open + 1, close - open - 1));
            }
            if (title.empty()) continue;
            if (std::any_of(out.begin(), out.end(), [&](const Result& r) { return r.url == link; })) continue;
            out.push_back({ title, link, SiteOf(link), snippet });
        }
        return out;
    }

    // запрос из распознанного текста: первые слова, без лишних знаков
    std::string QueryFromText(const std::string& text, size_t maxWords) {
        std::wstring w = Text::ToWide(text), out;
        size_t words = 0;
        bool space = true;
        for (wchar_t c : w) {
            const bool letter = IsCharAlphaNumericW(c) || c == L'-' || c == L'\'' || c == L'.';
            if (letter) {
                if (space && !out.empty()) { if (++words >= maxWords) break; out.push_back(L' '); }
                out.push_back(c);
                space = false;
            } else space = true;
        }
        return Text::Trim(Text::ToUtf8(out));
    }

    bool AiReady() { return Ai::Enabled() && (g_app.aiReady || Ai::CloudOn()); }

    void Post() { if (g_wnd) PostMessageW(g_wnd, kUpdateMsg, 0, 0); }

    // ---------------------------------------------------------------- работа в фоне
    void Analyze(int gen, std::vector<uint32_t> px, int w, int h) {
        std::thread([gen, px = std::move(px), w, h] {
            const std::string ocr = ScreenTranslate::Recognize(px, w, h);
            { std::lock_guard lock(g_mutex); if (gen != g_gen) return; g_ocr = ocr; g_status = Lang::Tr("ищу похожее…"); }
            Post();
            std::string query = QueryFromText(ocr, 10), what;
            if (AiReady() && Ai::CanSee()) { // «глаза» модели: что на картинке и как это искать
                std::vector<uint8_t> bgr(static_cast<size_t>(w) * h * 4);
                std::memcpy(bgr.data(), px.data(), bgr.size());
                const auto jpeg = Screen::EncodeJpeg(bgr.data(), w, h, 88);
                const std::string lang = Lang::IsEnglish() ? "in English" : "по-русски";
                const std::string json = Ai::Quiet("Look at this fragment of the screen. Reply ONLY with JSON: {\"what\": \"what it is, 1-2 short sentences " + lang +
                                                   "\", \"query\": \"the best web search query to find exactly this, 2-7 words\"}" +
                                                   (ocr.empty() ? std::string() : "\nText on it (OCR): " + ocr.substr(0, 600)), Screen::Base64(jpeg), false);
                const auto whats = Json::FindStrings(json, "what", 1), queries = Json::FindStrings(json, "query", 1);
                if (!whats.empty()) what = Text::Trim(whats[0]);
                if (!queries.empty() && !Text::Trim(queries[0]).empty()) query = Text::Trim(queries[0]);
                else if (what.empty() && !Text::Trim(json).empty() && json.find('{') == std::string::npos) what = Text::Trim(json);
            }
            { std::lock_guard lock(g_mutex); if (gen != g_gen) return; g_answer = what; g_query = query; }
            Post();
            std::vector<Result> exact, similar;
            const std::string phrase = QueryFromText(ocr, 8);
            if (!phrase.empty() && phrase.find(' ') != std::string::npos) exact = WebSearch("\"" + phrase + "\"", 3);
            if (!query.empty()) similar = WebSearch(query, 8);
            similar.erase(std::remove_if(similar.begin(), similar.end(), [&](const Result& r) {
                return std::any_of(exact.begin(), exact.end(), [&](const Result& e) { return e.url == r.url; });
            }), similar.end());
            if (similar.size() > 5) similar.resize(5);
            std::lock_guard lock(g_mutex);
            if (gen != g_gen) return;
            g_exact = exact;
            g_similar = similar;
            g_busy = false;
            if (query.empty()) g_status = Lang::Tr("Текста здесь нет, а нейросеть с «глазами» не подключена — поищи картинкой.");
            else if (exact.empty() && similar.empty()) g_status = Lang::Tr("Интернет ничего не нашёл — попробуй картинкой или задай вопрос.");
            else g_status.clear();
            Log::Write("поиск по выделению: текст " + std::to_string(ocr.size()) + " байт, найдено " + std::to_string(exact.size() + similar.size()));
            Post();
        }).detach();
    }

    void AskQuestion(int gen, std::string question) {
        std::string ocr, query;
        std::vector<uint32_t> px;
        int w, h;
        {
            std::lock_guard lock(g_mutex);
            ocr = g_ocr; query = g_query; px = g_px; w = g_w; h = g_h;
            g_asked = question; g_busy = true; g_answer.clear();
            g_status = Lang::Tr(AiReady() ? "думаю…" : "ищу ответ в интернете…");
        }
        Post();
        std::thread([gen, question, ocr, query, px = std::move(px), w, h] {
            std::string answer;
            std::vector<Result> found;
            if (AiReady()) {
                std::string image;
                if (Ai::CanSee()) {
                    std::vector<uint8_t> bgr(static_cast<size_t>(w) * h * 4);
                    std::memcpy(bgr.data(), px.data(), bgr.size());
                    image = Screen::Base64(Screen::EncodeJpeg(bgr.data(), w, h, 88));
                }
                const std::string lang = Lang::IsEnglish() ? "in English" : "по-русски";
                answer = Text::Trim(Ai::Quiet("The user selected a fragment of the screen and asks about it: " + question +
                                              (ocr.empty() ? std::string() : "\nText on the fragment (OCR): " + ocr.substr(0, 1500)) +
                                              "\nAnswer " + lang + ", briefly (1-4 sentences), no markdown.", image, false));
            }
            if (answer.empty()) { // без нейросети (или она не ответила) — отвечает поиск: вопрос + о чём картинка
                found = WebSearch(Text::Trim(question + " " + query), 6);
                if (!found.empty() && !found[0].snippet.empty()) answer = found[0].snippet + " — " + found[0].site;
            }
            std::lock_guard lock(g_mutex);
            if (gen != g_gen) return;
            g_busy = false;
            g_answer = answer;
            if (!found.empty()) { g_similar = found; g_exact.clear(); }
            g_status = answer.empty() && found.empty() ? Lang::Tr("Ответа не нашлось.") : "";
            Post();
        }).detach();
    }

    // ---------------------------------------------------------------- раскладка окна
    struct Hit { RECT r; int kind; int index; }; // kind: 0 закрыть, 1 ссылка, 2 «Яндекс», 3 «Google», 4 копировать ответ
    std::vector<Hit> g_hits;
    int g_hover = -1;
    RECT g_fieldRect{};

    int TextHeight(HDC dc, HFONT f, const std::wstring& s, int width) {
        HGDIOBJ old = SelectObject(dc, f);
        RECT r{ 0, 0, width, 0 };
        DrawTextW(dc, s.c_str(), -1, &r, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
        SelectObject(dc, old);
        return r.bottom;
    }
    void Text1(HDC dc, HFONT f, COLORREF c, const std::wstring& s, RECT r, UINT flags = DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX) {
        HGDIOBJ old = SelectObject(dc, f);
        SetTextColor(dc, c);
        DrawTextW(dc, s.c_str(), -1, &r, flags);
        SelectObject(dc, old);
    }
    void Round(HDC dc, RECT r, int radius, COLORREF fill, COLORREF edge) {
        HBRUSH b = CreateSolidBrush(fill);
        HPEN p = CreatePen(PS_SOLID, 1, edge);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
        SelectObject(dc, ob); SelectObject(dc, op);
        DeleteObject(b); DeleteObject(p);
    }

    // рисует всё окно; при measure=true только считает высоту
    int Layout(HDC dc, int width, bool measure) {
        std::lock_guard lock(g_mutex);
        const int pad = Px(16), inner = width - pad * 2;
        if (!measure) g_hits.clear();
        int y = pad;
        // шапка: миниатюра, название, что распознано, крестик
        const int thumb = Px(44);
        if (!measure && !g_px.empty()) {
            const float k = std::min(static_cast<float>(thumb) / g_w, static_cast<float>(thumb) / g_h);
            const int tw = std::max(1, static_cast<int>(g_w * k)), th = std::max(1, static_cast<int>(g_h * k));
            Round(dc, RECT{ pad, y, pad + thumb, y + thumb }, Px(10), g_c.field, g_c.line);
            BITMAPINFO bi{};
            bi.bmiHeader = { sizeof(BITMAPINFOHEADER), g_w, -g_h, 1, 32, BI_RGB };
            SetStretchBltMode(dc, HALFTONE);
            StretchDIBits(dc, pad + (thumb - tw) / 2, y + (thumb - th) / 2, tw, th, 0, 0, g_w, g_h, g_px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        }
        const int tx = pad + thumb + Px(12), closeW = Px(28);
        if (!measure) {
            Text1(dc, g_fTitle, g_c.ink, Text::ToWide(Lang::Tr("Поиск по выделению")), RECT{ tx, y + Px(2), width - pad - closeW, y + Px(22) });
            std::string sub = g_ocr.empty() ? Lang::Tr(g_busy && g_status.empty() ? "читаю…" : "картинка без текста") : g_ocr;
            std::replace(sub.begin(), sub.end(), '\n', ' ');
            Text1(dc, g_fSmall, g_c.muted, Text::ToWide(sub), RECT{ tx, y + Px(24), width - pad - closeW, y + Px(42) });
            const RECT close{ width - pad - closeW + Px(4), y - Px(4), width - pad + Px(4), y + closeW - Px(4) };
            g_hits.push_back({ close, 0, 0 });
            if (g_hover == static_cast<int>(g_hits.size()) - 1) Round(dc, close, Px(8), g_c.hover, g_c.hover);
            Text1(dc, g_fBody, g_c.soft, L"✕", close, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        }
        y += thumb + Px(14);
        // строка вопроса (сам EDIT — дочернее окно поверх)
        const int fieldH = Px(42);
        g_fieldRect = RECT{ pad, y, width - pad, y + fieldH };
        if (!measure) {
            Round(dc, g_fieldRect, fieldH, g_c.field, GetFocus() == g_edit ? g_c.ava : g_c.line);
            Text1(dc, g_fSmall, g_c.muted, L"↵", RECT{ width - pad - Px(30), y, width - pad - Px(8), y + fieldH }, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        }
        y += fieldH + Px(14);
        // ответ (нейросети или из поиска)
        auto label = [&](const char* text) {
            if (!measure) {
                std::wstring up = Text::ToWide(Lang::Tr(text));
                if (!up.empty()) CharUpperBuffW(up.data(), static_cast<DWORD>(up.size()));
                Text1(dc, g_fLabel, g_c.muted, up, RECT{ pad, y, width - pad, y + Px(16) });
            }
            y += Px(20);
        };
        if (!g_answer.empty()) {
            label(g_asked.empty() ? "что это" : "ответ");
            const std::wstring a = Text::ToWide(g_answer);
            const int cp = Px(12);
            const int h = std::min(TextHeight(dc, g_fBody, a, inner - cp * 2), Px(170));
            if (!measure) {
                Round(dc, RECT{ pad, y, width - pad, y + h + cp * 2 }, Px(16), g_c.field, g_c.line);
                Text1(dc, g_fBody, g_c.ink, a, RECT{ pad + cp, y + cp, width - pad - cp, y + cp + h }, DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS | DT_EDITCONTROL);
            }
            y += h + cp * 2 + Px(14);
        }
        if (!g_status.empty()) {
            const std::wstring s = Text::ToWide(g_status);
            const int h = TextHeight(dc, g_fSmall, s, inner);
            if (!measure) Text1(dc, g_fSmall, g_busy ? g_c.ava : g_c.muted, s, RECT{ pad, y, width - pad, y + h }, DT_WORDBREAK | DT_NOPREFIX);
            y += h + Px(12);
        }
        // результаты
        auto list = [&](const char* title, const std::vector<Result>& items) {
            if (items.empty()) return;
            label(title);
            for (size_t i = 0; i < items.size(); ++i) {
                const RECT row{ pad - Px(8), y - Px(4), width - pad + Px(8), y + Px(40) };
                if (!measure) {
                    g_hits.push_back({ row, 1, static_cast<int>(&items == &g_exact ? i : 100 + i) });
                    if (g_hover == static_cast<int>(g_hits.size()) - 1) Round(dc, row, Px(10), g_c.hover, g_c.hover);
                    Text1(dc, g_fTitle, g_c.ink, Text::ToWide(items[i].title), RECT{ pad, y, width - pad, y + Px(20) });
                    Text1(dc, g_fSmall, g_c.muted, Text::ToWide(items[i].site + (items[i].snippet.empty() ? "" : " · " + items[i].snippet)),
                          RECT{ pad, y + Px(20), width - pad, y + Px(38) });
                }
                y += Px(46);
            }
            y += Px(6);
        };
        list("точные совпадения", g_exact);
        list(g_asked.empty() || !g_exact.empty() ? "похожее" : "что нашлось", g_similar);
        // поиск картинкой — всегда внизу
        if (!measure) {
            Text1(dc, g_fSmall, g_c.muted, Text::ToWide(Lang::Tr(g_copiedImage ? "картинка в буфере — вставь Ctrl+V" : "искать картинкой:")),
                  RECT{ pad, y, width - pad, y + Px(30) }, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
            int x = width - pad;
            for (int kind : { 3, 2 }) {
                const std::wstring name = Text::ToWide(Lang::Tr(kind == 2 ? "Яндекс" : "Google"));
                HGDIOBJ old = SelectObject(dc, g_fSmall);
                SIZE sz{};
                GetTextExtentPoint32W(dc, name.c_str(), static_cast<int>(name.size()), &sz);
                SelectObject(dc, old);
                const RECT chip{ x - sz.cx - Px(24), y, x, y + Px(30) };
                g_hits.push_back({ chip, kind, 0 });
                const bool hot = g_hover == static_cast<int>(g_hits.size()) - 1;
                Round(dc, chip, Px(30), hot ? g_c.hover : g_c.field, hot ? g_c.ava : g_c.line);
                Text1(dc, g_fSmall, g_c.ink, name, chip, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
                x = chip.left - Px(8);
            }
        }
        y += Px(30) + pad;
        return y;
    }

    void Paint(HWND hwnd) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ old = SelectObject(mem, bmp);
        HBRUSH bg = CreateSolidBrush(g_c.bg);
        FillRect(mem, &rc, bg);
        DeleteObject(bg);
        { // ореол Ави сверху тает к середине окна
            const auto v = [](COLORREF c, int s) { return static_cast<COLOR16>(((c >> s) & 255) << 8); };
            TRIVERTEX tv[2] = { { 0, 0, v(g_c.bgTop, 0), v(g_c.bgTop, 8), v(g_c.bgTop, 16), 0 },
                                { rc.right, std::min<LONG>(rc.bottom, Px(150)), v(g_c.bg, 0), v(g_c.bg, 8), v(g_c.bg, 16), 0 } };
            GRADIENT_RECT gr{ 0, 1 };
            GradientFill(mem, tv, 2, &gr, 1, GRADIENT_FILL_RECT_V);
            // тонкая светящаяся линия по верхней кромке — «линия Ави»
            HPEN line = CreatePen(PS_SOLID, 1, Mix(g_c.bg, g_c.ava, 0.55f));
            HGDIOBJ op = SelectObject(mem, line);
            MoveToEx(mem, Px(40), 0, nullptr); LineTo(mem, rc.right - Px(40), 0);
            SelectObject(mem, op); DeleteObject(line);
        }
        SetBkMode(mem, TRANSPARENT);
        Layout(mem, rc.right, false);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
        EndPaint(hwnd, &ps);
    }

    // окно — рядом с выделением (справа, иначе слева, иначе под ним), высота — по содержимому, в пределах экрана
    RECT g_near{};
    void Place(bool first) {
        if (!g_wnd) return;
        const int width = Px(440);
        HDC dc = GetDC(g_wnd);
        int height = Layout(dc, width, true);
        ReleaseDC(g_wnd, dc);
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(MonitorFromRect(&g_near, MONITOR_DEFAULTTONEAREST), &mi);
        const RECT work = mi.rcWork;
        height = std::min<int>(height, work.bottom - work.top - Px(24));
        RECT now{};
        GetWindowRect(g_wnd, &now);
        int x = now.left, y = now.top;
        if (first) {
            const int gap = Px(12);
            if (g_near.right + gap + width <= work.right) x = g_near.right + gap;
            else if (g_near.left - gap - width >= work.left) x = g_near.left - gap - width;
            else x = std::clamp<int>(g_near.left, work.left + gap, work.right - width - gap);
            y = g_near.top;
            if (x > g_near.left - width && x < g_near.right && g_near.bottom + gap + height <= work.bottom) y = g_near.bottom + gap; // поверх выделения — лучше под ним
        }
        y = std::clamp<int>(y, work.top + Px(8), std::max<int>(work.top + Px(8), work.bottom - height - Px(8)));
        SetWindowPos(g_wnd, HWND_TOPMOST, x, y, width, height, first ? SWP_SHOWWINDOW : SWP_NOACTIVATE);
        const int pad = Px(10);
        MoveWindow(g_edit, g_fieldRect.left + Px(12), g_fieldRect.top + pad, g_fieldRect.right - g_fieldRect.left - Px(48),
                   g_fieldRect.bottom - g_fieldRect.top - pad * 2, TRUE);
        InvalidateRect(g_wnd, nullptr, FALSE);
    }

    void Open(const std::string& url) {
        if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) return; // только веб-адреса
        g_keepUntil = GetTickCount() + 2500;
        ShellExecuteW(nullptr, L"open", Text::ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    void CopyImage() { // выделение — в буфер обмена картинкой: на странице поиска картинкой хватит Ctrl+V
        std::lock_guard lock(g_mutex);
        if (g_px.empty() || !OpenClipboard(g_wnd)) return;
        EmptyClipboard();
        const size_t bytes = static_cast<size_t>(g_w) * g_h * 4;
        if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + bytes)) {
            auto* p = static_cast<uint8_t*>(GlobalLock(mem));
            BITMAPINFOHEADER bh{ sizeof(BITMAPINFOHEADER), g_w, g_h, 1, 32, BI_RGB };
            std::memcpy(p, &bh, sizeof(bh));
            for (int y = 0; y < g_h; ++y) // DIB снизу вверх
                std::memcpy(p + sizeof(bh) + static_cast<size_t>(g_h - 1 - y) * g_w * 4, &g_px[static_cast<size_t>(y) * g_w], static_cast<size_t>(g_w) * 4);
            GlobalUnlock(mem);
            SetClipboardData(CF_DIB, mem);
        }
        CloseClipboard();
        g_copiedImage = true;
    }

    WNDPROC g_editProc = nullptr;
    LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_KEYDOWN && wp == VK_ESCAPE) { ScreenSearch::Close(); return 0; }
        if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) {
            if (wp == VK_RETURN) {
                wchar_t buf[1024] = {};
                GetWindowTextW(hwnd, buf, 1024);
                const std::string q = Text::Trim(Text::ToUtf8(buf));
                if (!q.empty()) AskQuestion(g_gen, q);
            }
            return 0;
        }
        if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) InvalidateRect(GetParent(hwnd), nullptr, FALSE);
        return CallWindowProcW(g_editProc, hwnd, msg, wp, lp);
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_PAINT: Paint(hwnd); return 0;
        case WM_ERASEBKGND: return 1;
        case kUpdateMsg: Place(false); return 0;
        case WM_CTLCOLOREDIT: {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, g_c.ink);
            SetBkColor(dc, g_c.field);
            if (!g_editBrush) g_editBrush = CreateSolidBrush(g_c.field);
            return reinterpret_cast<LRESULT>(g_editBrush);
        }
        case WM_NCHITTEST: { // тянуть окно — за шапку
            POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd, &p);
            if (p.y < Px(16) + Px(44)) {
                for (const auto& h : g_hits) if (h.kind == 0 && PtInRect(&h.r, p)) return HTCLIENT;
                return HTCAPTION;
            }
            return HTCLIENT;
        }
        case WM_MOUSEMOVE: {
            const POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            int hover = -1;
            for (size_t i = 0; i < g_hits.size(); ++i) if (PtInRect(&g_hits[i].r, p)) hover = static_cast<int>(i);
            if (hover != g_hover) { g_hover = hover; InvalidateRect(hwnd, nullptr, FALSE); }
            SetCursor(LoadCursorW(nullptr, hover >= 0 ? IDC_HAND : IDC_ARROW));
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE: if (g_hover >= 0) { g_hover = -1; InvalidateRect(hwnd, nullptr, FALSE); } return 0;
        case WM_LBUTTONDOWN: {
            const POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (PtInRect(&g_fieldRect, p)) { SetFocus(g_edit); return 0; }
            for (const auto& h : g_hits) {
                if (!PtInRect(&h.r, p)) continue;
                if (h.kind == 0) { ScreenSearch::Close(); return 0; }
                if (h.kind == 1) {
                    std::string url;
                    {
                        std::lock_guard lock(g_mutex);
                        const auto& list = h.index >= 100 ? g_similar : g_exact;
                        const size_t i = static_cast<size_t>(h.index % 100);
                        if (i < list.size()) url = list[i].url;
                    }
                    Open(url);
                }
                if (h.kind == 2 || h.kind == 3) {
                    CopyImage();
                    Open(h.kind == 2 ? "https://yandex.ru/images/" : "https://images.google.com/");
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            return 0;
        }
        case WM_KEYDOWN: if (wp == VK_ESCAPE) ScreenSearch::Close(); return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && GetTickCount() > g_keepUntil) { // щёлкнули мимо — закрыть (кроме перехода по ссылке)
                HWND to = reinterpret_cast<HWND>(lp);
                if (to != g_edit) PostMessageW(hwnd, WM_CLOSE, 0, 0);
            } else if (LOWORD(wp) != WA_INACTIVE) SetFocus(g_edit);
            return 0;
        case WM_CLOSE: ScreenSearch::Close(); return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

void ScreenSearch::RegisterClasses(HINSTANCE instance) {
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = WndProc;
    wc.lpszClassName = L"ZaviriaScreenSearch";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.style = CS_DROPSHADOW;
    RegisterClassW(&wc);
}

void ScreenSearch::Close() {
    ++g_gen;
    if (g_wnd) { HWND w = g_wnd; g_wnd = nullptr; g_edit = nullptr; DestroyWindow(w); }
    if (g_editBrush) { DeleteObject(g_editBrush); g_editBrush = nullptr; }
}

void ScreenSearch::Show(std::vector<uint32_t> px, int w, int h, RECT screen) {
    Close();
    const int gen = ++g_gen;
    TakePalette();
    MakeFonts();
    {
        std::lock_guard lock(g_mutex);
        g_px = px; g_w = w; g_h = h;
        g_ocr.clear(); g_query.clear(); g_answer.clear(); g_asked.clear(); g_exact.clear(); g_similar.clear();
        g_busy = true; g_copiedImage = false;
        g_status = Lang::Tr(AiReady() && Ai::CanSee() ? "смотрю, что это…" : "читаю текст…");
    }
    g_near = screen;
    g_hover = -1;
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    g_wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"ZaviriaScreenSearch", L"ZAVIRIA", WS_POPUP | WS_CLIPCHILDREN,
                            screen.right, screen.top, Px(440), Px(200), nullptr, nullptr, inst, nullptr);
    if (!g_wnd) return;
    const DWM_WINDOW_CORNER_PREFERENCE round = DWMWCP_ROUND; // скругление и тень Windows 11
    DwmSetWindowAttribute(g_wnd, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof(round));
    const COLORREF border = g_c.line; // кромка окна — в тон, а не системная
    DwmSetWindowAttribute(g_wnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
    g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, g_wnd,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditId)), inst, nullptr);
    SendMessageW(g_edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_fEdit), TRUE);
    const std::wstring cue = Text::ToWide(Lang::Tr("Спроси про это… например, «где это находится?»"));
    SendMessageW(g_edit, 0x1501 /*EM_SETCUEBANNER*/, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
    g_editProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g_edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(EditProc)));
    Place(true);
    SetForegroundWindow(g_wnd);
    SetFocus(g_edit);
    Analyze(gen, std::move(px), w, h);
}
