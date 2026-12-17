#include "WebSearch.h"

#include "Http.h"
#include "Lang.h"
#include "TextUtils.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cwctype>

namespace {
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
}

std::vector<WebSearch::Result> WebSearch::Find(const std::string& query, size_t limit) {
    std::vector<WebSearch::Result> out;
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
        if (std::any_of(out.begin(), out.end(), [&](const WebSearch::Result& r) { return r.url == link; })) continue;
        out.push_back({ title, link, SiteOf(link), snippet });
    }
    return out;
}

// запрос из распознанного текста: первые слова, без лишних знаков
std::string WebSearch::QueryFromText(const std::string& text, size_t maxWords) {
    std::wstring w = Text::ToWide(text), out;
    size_t words = 0;
    bool space = true;
    for (wchar_t c : w) {
        const bool letter = std::iswalnum(static_cast<wint_t>(c)) || c == L'-' || c == L'\'' || c == L'.';
        if (letter) {
            if (space && !out.empty()) { if (++words >= maxWords) break; out.push_back(L' '); }
            out.push_back(c);
            space = false;
        } else space = true;
    }
    return Text::Trim(Text::ToUtf8(out));
}

