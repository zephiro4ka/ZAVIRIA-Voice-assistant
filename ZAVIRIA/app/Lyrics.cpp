#include "Lyrics.h"

#include "Http.h"
#include "Log.h"
#include "TextUtils.h"

#include "../third_party/nlohmann/json.hpp"

#include "Platform.h"
#include "../platform/Crypto.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <future>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
    // ------------------------------------------------------------------ сравнение названий
    // «Ёлка», «Yolka», «Mariè» и «Marie» должны совпадать: всё в нижний регистр, без ударений, кириллица — латиницей
    std::wstring TranslitChar(wchar_t c) {
        static const wchar_t* const kRu[] = { L"a", L"b", L"v", L"g", L"d", L"e", L"zh", L"z", L"i", L"y", L"k", L"l", L"m", L"n", L"o", L"p",
                                              L"r", L"s", L"t", L"u", L"f", L"kh", L"ts", L"ch", L"sh", L"sch", L"", L"y", L"", L"e", L"yu", L"ya" };
        if (c >= 0x430 && c <= 0x44F) return kRu[c - 0x430];
        switch (c) {
        case 0x451: return L"e";  // ё
        case 0x456: return L"i";  // і
        case 0x457: return L"yi"; // ї
        case 0x454: return L"ye"; // є
        case 0x491: return L"g";  // ґ
        case 0x45E: return L"u";  // ў
        default: return std::wstring(1, c);
        }
    }

    std::wstring Lower(std::wstring s) {
        if (!s.empty()) CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
        return s;
    }

    // Слова названия: только буквы и цифры, ударения сняты, кириллица латиницей
    std::vector<std::wstring> Words(const std::string& utf8) {
        std::wstring w = Lower(Text::ToWide(utf8));
        w = Os::DecomposeKD(w); // é → e + ́ → e
        std::vector<std::wstring> out;
        std::wstring cur;
        for (wchar_t c : w) {
            if ((c >= 0x300 && c <= 0x36F) || c == 0x3099 || c == 0x309A) continue; // знак ударения, дакутэн каны
            if (c == L'\'' || c == 0x2019) continue; // don't = dont
            // Windows не всегда считает кану и иероглифы буквами — берём их сами (кроме знаков препинания CJK)
            const bool cjk = c >= 0x2E80 && !(c >= 0x3000 && c <= 0x303F) && !(c >= 0xFE30 && c <= 0xFE4F) && !(c >= 0xFF00 && c <= 0xFF0F) &&
                             !(c >= 0xFF1A && c <= 0xFF20) && !(c >= 0xFF3B && c <= 0xFF40) && !(c >= 0xFF5B && c <= 0xFF65) && c != 0x30FB;
            if (IsCharAlphaNumericW(c) || cjk) cur += TranslitChar(c);
            else if (!cur.empty()) { out.push_back(std::move(cur)); cur.clear(); }
        }
        if (!cur.empty()) out.push_back(std::move(cur));
        return out;
    }

    std::wstring Squash(const std::string& utf8) {
        std::wstring out;
        for (const auto& w : Words(utf8)) out += w;
        return out;
    }

    size_t Levenshtein(const std::wstring& a, const std::wstring& b) {
        std::vector<size_t> row(b.size() + 1);
        for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
        for (size_t i = 1; i <= a.size(); ++i) {
            size_t diag = row[0];
            row[0] = i;
            for (size_t j = 1; j <= b.size(); ++j) {
                const size_t up = row[j];
                row[j] = std::min({ row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] == b[j - 1] ? 0 : 1) });
                diag = up;
            }
        }
        return row[b.size()];
    }

    // 1 — то же самое; ~0.9 — одно начинается с другого («Numb» и «Numb Encore»); дальше — по числу правок
    double Similar(const std::wstring& a, const std::wstring& b) {
        if (a.empty() || b.empty()) return 0;
        if (a == b) return 1;
        const std::wstring& shortS = a.size() < b.size() ? a : b;
        const std::wstring& longS = a.size() < b.size() ? b : a;
        if (shortS.size() >= 4 && longS.rfind(shortS, 0) == 0 && shortS.size() * 2 >= longS.size()) return 0.9;
        if (a.size() > 80 || b.size() > 80) return 0;
        return 1.0 - static_cast<double>(Levenshtein(a, b)) / std::max(a.size(), b.size());
    }

    bool StartsWithI(const std::wstring& s, const wchar_t* prefix) {
        const size_t n = wcslen(prefix);
        return s.size() >= n && Lower(s.substr(0, n)) == prefix;
    }

    // ------------------------------------------------------------------ чистка названий
    // Хвосты, которые к песне не относятся: «(Official Video)», «[4K]», «- Remastered 2011», «feat. …»
    const wchar_t* const kNoise[] = { L"official", L"video", L"audio", L"lyric", L"lyrics", L"mv", L"m/v", L"hd", L"4k", L"hq", L"remaster",
                                      L"visualizer", L"visualiser", L"clip", L"клип", L"текст", L"премьера", L"premiere", L"караоке", L"karaoke",
                                      L"explicit", L"clean", L"radio edit", L"single version", L"album version", L"mono", L"stereo", L"bonus",
                                      L"feat", L"ft.", L"prod", L"with ", L"live", L"color coded", L"sub", L"перевод", L"на русском" };

    bool IsNoise(const std::wstring& inside) {
        const std::wstring low = Lower(inside);
        for (const wchar_t* n : kNoise) if (low.find(n) != std::wstring::npos) return true;
        return false;
    }

    std::wstring TrimW(const std::wstring& s) {
        const wchar_t* ws = L" \t\r\n-–—|:·•_\"'«»“”";
        const size_t a = s.find_first_not_of(ws);
        if (a == std::wstring::npos) return {};
        return s.substr(a, s.find_last_not_of(ws) - a + 1);
    }

    // all = true: убрать все скобки (и «<LV2>»), иначе только с мусором внутри
    std::string CleanTitle(const std::string& utf8, bool all) {
        std::wstring s = Text::ToWide(utf8);
        for (const wchar_t* cut : { L" | ", L" // ", L" ｜ " })
            if (const size_t at = s.find(cut); at != std::wstring::npos && at > 0) s.resize(at);
        static const std::pair<wchar_t, wchar_t> kPairs[] = { { L'(', L')' }, { L'[', L']' }, { L'【', L'】' }, { L'「', L'」' }, { L'<', L'>' }, { L'〈', L'〉' } };
        for (bool again = true; again;) {
            again = false;
            for (const auto& [open, close] : kPairs) {
                const size_t a = s.find(open);
                if (a == std::wstring::npos) continue;
                const size_t b = s.find(close, a + 1);
                if (b == std::wstring::npos) continue;
                const std::wstring inside = s.substr(a + 1, b - a - 1);
                if (!all && !IsNoise(inside)) continue;
                const std::wstring before = TrimW(s.substr(0, a)), after = s.substr(b + 1);
                if (before.empty() && TrimW(after).empty()) continue; // название целиком в скобках — оставляем
                s = before + (after.empty() ? L"" : L" " + after);
                again = true;
            }
        }
        // «Song - Remastered 2011», «Song - From "Film"», «Song - Live at …»
        for (const wchar_t* dash : { L" - ", L" – ", L" — " }) {
            const size_t at = s.rfind(dash);
            if (at == std::wstring::npos || at == 0) continue;
            const std::wstring tail = TrimW(s.substr(at + 3));
            if (IsNoise(tail) || StartsWithI(tail, L"from ") || StartsWithI(tail, L"version") || StartsWithI(tail, L"edit") || StartsWithI(tail, L"из ")) s.resize(at);
        }
        for (const wchar_t* feat : { L" feat. ", L" feat ", L" ft. ", L" ft ", L" Feat. ", L" Ft. ", L" FEAT. ", L" featuring " })
            if (const size_t at = s.find(feat); at != std::wstring::npos && at > 0) s.resize(at);
        for (const wchar_t* lead : { L"EP ", L"OST ", L"MV ", L"[MV] " })
            if (s.rfind(lead, 0) == 0 && s.size() > wcslen(lead) + 2) s = s.substr(wcslen(lead));
        return Text::ToUtf8(TrimW(s));
    }

    std::string CleanArtist(const std::string& utf8) {
        std::wstring s = Text::ToWide(utf8);
        for (const wchar_t* tail : { L" - Topic", L" – Topic", L"VEVO", L"Vevo", L" Official", L" official", L" (Official)", L" Music Official" })
            if (const size_t n = wcslen(tail); s.size() > n + 1 && s.compare(s.size() - n, n, tail) == 0) s.resize(s.size() - n);
        return Text::ToUtf8(TrimW(s));
    }

    // Отдельные исполнители: «A, B & C feat. D» → A, B, C, D
    std::vector<std::string> SplitArtists(const std::string& utf8) {
        std::wstring s = Text::ToWide(utf8);
        std::vector<std::string> out;
        size_t from = 0;
        auto push = [&](size_t to) {
            const std::wstring part = TrimW(s.substr(from, to - from));
            if (!part.empty()) out.push_back(Text::ToUtf8(part));
        };
        static const wchar_t* const kSep[] = { L", ", L" & ", L" feat. ", L" feat ", L" ft. ", L" x ", L" X ", L" и ", L"; ", L" / ", L" and ", L" vs. ", L" with " };
        for (size_t i = 0; i < s.size();) {
            size_t hit = 0;
            for (const wchar_t* sep : kSep) if (s.compare(i, wcslen(sep), sep) == 0) { hit = wcslen(sep); break; }
            if (hit) { push(i); i += hit; from = i; }
            else ++i;
        }
        push(s.size());
        return out;
    }

    std::string FirstArtist(const std::string& utf8) {
        const auto all = SplitArtists(utf8);
        return all.empty() ? std::string() : all.front();
    }

    double ArtistSimilar(const std::string& want, const std::string& got) {
        if (want.empty() || got.empty()) return 0;
        double best = Similar(Squash(want), Squash(got));
        const std::wstring whole = Squash(got);
        for (const auto& a : SplitArtists(want)) {
            const std::wstring sa = Squash(a);
            if (sa.size() >= 3 && whole.find(sa) != std::wstring::npos) best = std::max(best, 0.95);
            for (const auto& b : SplitArtists(got)) best = std::max(best, Similar(sa, Squash(b)));
        }
        return best;
    }

    bool HasCyrillic(const std::string& utf8) {
        for (wchar_t c : Text::ToWide(utf8)) if (c >= 0x400 && c <= 0x4FF) return true;
        return false;
    }

    std::wstring Enc(const std::string& s) {
        std::string e = Text::UrlEncode(s);
        return Text::ToWide(e);
    }

    // ------------------------------------------------------------------ что ищем и что нашли
    struct Want {
        std::string song, artist; // уже чистые
        double length = 0;
        bool artistUnsure = false; // исполнитель угадан из названия или его нет
    };

    // Песня по данным каталога (Deezer, iTunes, MusicBrainz) или источника текста
    struct Meta { std::string song, artist, album; double length = 0; };

    struct Match { double title = 0, artist = 0, diff = 0; bool known = false, ok = false; };

    // Та ли это песня: название, исполнитель, длина. strict — песню не подтвердил ни один каталог
    Match Compare(const Meta& got, const Want& want, bool strict) {
        Match m;
        m.title = std::max(Similar(Squash(CleanTitle(got.song, true)), Squash(CleanTitle(want.song, true))),
                           Similar(Squash(CleanTitle(got.song, false)), Squash(CleanTitle(want.song, false))));
        m.artist = ArtistSimilar(want.artist, got.artist);
        m.known = want.length > 1 && got.length > 1;
        m.diff = m.known ? std::fabs(got.length - want.length) : 0;
        const double needTitle = strict ? 0.9 : 0.85, needArtist = strict ? 0.8 : 0.75;
        if (m.title < needTitle) return m;
        if (m.known && m.diff > (strict ? 15 : 25)) return m; // другая версия песни
        m.ok = m.artist >= needArtist || (want.artist.empty() && (!m.known || m.diff <= 3)) ||
               (want.artistUnsure && m.title >= 0.99 && m.known && m.diff <= 1.5);
        return m;
    }

    struct Candidate { Meta meta; std::string synced, plain, source; bool instrumental = false; }; // instrumental — LRCLIB знает, что слов нет

    struct Best {
        double score = 1e18;
        Candidate c;
        bool strong() const { return score < 12 && !c.synced.empty(); } // синхронный и точное совпадение — дальше не ищем
    };

    // Доля иероглифов и каны (китайский, японский, корейский) среди букв
    double CjkShare(const std::string& utf8) {
        size_t letters = 0, cjk = 0;
        for (wchar_t c : Text::ToWide(utf8)) {
            if (!IsCharAlphaW(c)) continue;
            ++letters;
            if ((c >= 0x3040 && c <= 0x30FF) || (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF)) ++cjk;
        }
        return letters ? static_cast<double>(cjk) / letters : 0;
    }

    // Доля кириллицы среди букв
    double CyrShare(const std::string& utf8) {
        size_t letters = 0, cyr = 0;
        for (wchar_t c : Text::ToWide(utf8)) {
            if (!IsCharAlphaW(c)) continue;
            ++letters;
            if (c >= 0x0400 && c <= 0x04FF) ++cyr;
        }
        return letters ? static_cast<double>(cyr) / letters : 0;
    }

    void Consider(const Candidate& c, const Want& ref, bool strict, Best& best) {
        if (c.synced.empty() && c.plain.empty()) return;
        // «BITE! 咬合力» вместо «BITE!»: у трека иероглифов нет, а у кандидата есть — это другая (переводная) версия
        if (CjkShare(ref.song + " " + ref.artist) < 0.05 && (CjkShare(c.meta.song) > 0.05 || CjkShare(c.synced.empty() ? c.plain : c.synced) > 0.3)) return;
        // название и исполнитель по-русски, а в тексте почти нет кириллицы — это перевод или другая песня
        if (CyrShare(ref.song + " " + ref.artist) >= 0.5 && CyrShare(c.synced.empty() ? c.plain : c.synced) < 0.2) return;
        const Match m = Compare(c.meta, ref, strict);
        if (!m.ok) return; // чужая песня с тем же названием — лучше без слов, чем чужие слова
        const bool syncedOk = !c.synced.empty() && (!m.known || m.diff <= 8); // длина сильно другая — время строк поедет
        const double score = (syncedOk ? 0 : 100) + (1 - m.title) * 40 + (1 - std::min(1.0, m.artist)) * 20 + (m.known ? std::min(m.diff, 30.0) : 6);
        if (score >= best.score) return;
        best.score = score;
        best.c = c;
        if (!syncedOk) best.c.synced.clear();
    }

    std::string Str(const json& j, const char* key) { return j.is_object() && j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : ""; }
    double Num(const json& j, const char* key) { return j.is_object() && j.contains(key) && j[key].is_number() ? j[key].get<double>() : 0; }

    // ------------------------------------------------------------------ сеть
    struct Net {
        std::atomic<int> requests{ 0 }, failed{ 0 };
        std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        bool outOfTime() const { return std::chrono::steady_clock::now() - started > std::chrono::seconds(25); }
        std::string Get(const wchar_t* host, const std::wstring& path) {
            if (outOfTime()) return {};
            ++requests;
            std::string body = Http::HttpsGet(host, path, 7000);
            if (body.empty()) ++failed;
            return body;
        }
        std::string GetUrl(const std::string& url) { // свой User-Agent (MusicBrainz просит)
            if (outOfTime()) return {};
            ++requests;
            std::string body = Http::Get(url, 7000);
            if (body.empty()) ++failed;
            return body;
        }
    };

    // ---- каталоги: подтверждают, что песня с таким названием, исполнителем и длиной существует
    std::vector<Meta> Deezer(Net& n, const Want& w) {
        std::vector<Meta> out;
        const std::string q = w.artist.empty() ? w.song : "artist:\"" + FirstArtist(w.artist) + "\" track:\"" + CleanTitle(w.song, true) + "\"";
        auto read = [&](const std::string& body) {
            const json j = json::parse(body, nullptr, false);
            if (!j.is_object() || !j.contains("data") || !j["data"].is_array()) return;
            for (const auto& r : j["data"]) {
                Meta m{ Str(r, "title"), r.contains("artist") ? Str(r["artist"], "name") : "", r.contains("album") ? Str(r["album"], "title") : "", Num(r, "duration") };
                if (!m.song.empty()) out.push_back(m);
            }
        };
        read(n.Get(L"api.deezer.com", L"/search?limit=10&q=" + Enc(q)));
        if (out.empty() && !w.artist.empty()) read(n.Get(L"api.deezer.com", L"/search?limit=10&q=" + Enc(w.song + " " + FirstArtist(w.artist))));
        return out;
    }

    std::vector<Meta> Itunes(Net& n, const Want& w) {
        std::vector<Meta> out;
        const std::string term = Text::Trim(CleanTitle(w.song, true) + " " + FirstArtist(w.artist));
        std::wstring path = L"/search?media=music&entity=song&limit=10&term=" + Enc(term);
        if (HasCyrillic(term)) path += L"&country=RU";
        const json j = json::parse(n.Get(L"itunes.apple.com", path), nullptr, false);
        if (!j.is_object() || !j.contains("results") || !j["results"].is_array()) return out;
        for (const auto& r : j["results"]) {
            Meta m{ Str(r, "trackName"), Str(r, "artistName"), Str(r, "collectionName"), Num(r, "trackTimeMillis") / 1000.0 };
            if (!m.song.empty()) out.push_back(m);
        }
        return out;
    }

    std::vector<Meta> MusicBrainz(Net& n, const Want& w) {
        std::vector<Meta> out;
        auto quote = [](std::string s) { // в запросе Lucene кавычки и обратную косую черту экранируем
            std::string r;
            for (char c : s) { if (c == '"' || c == '\\') r += '\\'; r += c; }
            return r;
        };
        std::string q = "recording:\"" + quote(CleanTitle(w.song, true)) + "\"";
        if (!w.artist.empty()) q += " AND artist:\"" + quote(FirstArtist(w.artist)) + "\"";
        const json j = json::parse(n.GetUrl("https://musicbrainz.org/ws/2/recording?fmt=json&limit=10&query=" + Text::UrlEncode(q)), nullptr, false);
        if (!j.is_object() || !j.contains("recordings") || !j["recordings"].is_array()) return out;
        for (const auto& r : j["recordings"]) {
            std::string artist;
            if (r.contains("artist-credit") && r["artist-credit"].is_array())
                for (const auto& a : r["artist-credit"]) artist += Str(a, "name") + (a.contains("joinphrase") && a["joinphrase"].is_string() ? a["joinphrase"].get<std::string>() : "");
            Meta m{ Str(r, "title"), artist, "", Num(r, "length") / 1000.0 };
            if (!m.song.empty()) out.push_back(m);
        }
        return out;
    }

    // ---- источники текста
    std::vector<Candidate> LrclibItems(const std::string& body) {
        std::vector<Candidate> out;
        if (body.empty()) return out;
        const json j = json::parse(body, nullptr, false);
        auto one = [&](const json& item) {
            if (!item.is_object()) return;
            if (item.value("instrumental", false)) {
                Candidate c{ { Str(item, "trackName"), Str(item, "artistName"), Str(item, "albumName"), Num(item, "duration") }, "", "", "lrclib", true };
                out.push_back(std::move(c));
                return;
            }
            Candidate c{ { Str(item, "trackName"), Str(item, "artistName"), Str(item, "albumName"), Num(item, "duration") }, Str(item, "syncedLyrics"), Str(item, "plainLyrics"), "lrclib" };
            if (!c.synced.empty() || !c.plain.empty()) out.push_back(std::move(c));
        };
        if (j.is_array()) for (const auto& item : j) one(item);
        else one(j);
        return out;
    }

    std::vector<Candidate> LrclibGet(Net& n, const Want& w, const std::string& artist, const std::string& album) {
        if (w.song.empty() || artist.empty()) return {};
        std::wstring path = L"/api/get?track_name=" + Enc(w.song) + L"&artist_name=" + Enc(artist);
        if (!album.empty()) path += L"&album_name=" + Enc(album);
        if (w.length > 1) path += L"&duration=" + std::to_wstring(static_cast<int>(std::lround(w.length)));
        return LrclibItems(n.Get(L"lrclib.net", path));
    }

    std::vector<Candidate> LrclibSearch(Net& n, const std::wstring& query) { return LrclibItems(n.Get(L"lrclib.net", L"/api/search?" + query)); }

    // NetEase Cloud Music (неофициальный открытый API, без ключа): своя большая база текстов со временем.
    // Поиск отдаёт только название/исполнителя/длину — текст качаем лишь у тех, кто прошёл сверку
    std::vector<std::pair<long long, Meta>> NeteaseSearch(Net& n, const std::string& query) {
        std::vector<std::pair<long long, Meta>> out;
        const json j = json::parse(n.Get(L"music.163.com", L"/api/search/get?type=1&limit=10&s=" + Enc(query)), nullptr, false);
        if (!j.is_object() || !j.contains("result") || !j["result"].is_object() || !j["result"].contains("songs") || !j["result"]["songs"].is_array()) return out;
        for (const auto& s : j["result"]["songs"]) {
            if (!s.is_object() || !s.contains("id") || !s["id"].is_number_integer()) continue;
            std::string artist;
            if (s.contains("artists") && s["artists"].is_array())
                for (const auto& a : s["artists"]) artist += (artist.empty() ? "" : ", ") + Str(a, "name");
            out.push_back({ s["id"].get<long long>(), Meta{ Str(s, "name"), artist, s.contains("album") ? Str(s["album"], "name") : "", Num(s, "duration") / 1000.0 } });
        }
        return out;
    }

    // Строки-титры NetEase («作词 : …», «作曲 : …», «Lyrics by …») — не текст песни
    std::string NeteaseClean(const std::string& lrc) {
        static const char* const kCredits[] = { "作词", "作曲", "歌手", "演唱", "原唱", "翻唱", "编曲", "制作人", "混音", "母带", "和声", "吉他", "贝斯", "鼓", "录音", "监制", "出品", "发行",
                                                "Lyrics by", "Composed by", "Arranged by", "Producer", "Written by" };
        std::string out;
        size_t p = 0;
        while (p < lrc.size()) {
            size_t e = lrc.find('\n', p);
            if (e == std::string::npos) e = lrc.size();
            const std::string line = lrc.substr(p, e - p);
            p = e + 1;
            const size_t close = line.find(']');
            const std::string text = close == std::string::npos ? line : line.substr(close + 1);
            bool credit = false;
            for (const char* c : kCredits) if (text.find(c) != std::string::npos && (text.find(':') != std::string::npos || text.find("\xEF\xBC\x9A") != std::string::npos)) credit = true;
            if (!credit) out += line + "\n";
        }
        return out;
    }

    Candidate NeteaseLyric(Net& n, long long id, const Meta& meta) {
        Candidate c{ meta, "", "", "netease" };
        const json j = json::parse(n.Get(L"music.163.com", L"/api/song/lyric?lv=1&tv=-1&id=" + std::to_wstring(id)), nullptr, false);
        if (!j.is_object() || !j.contains("lrc") || !j["lrc"].is_object()) return c;
        if (j.value("nolyric", false) || j.value("uncollected", false)) return c;
        const std::string lrc = Str(j["lrc"], "lyric");
        if (lrc.find("\xE7\xBA\xAF\xE9\x9F\xB3\xE4\xB9\x90") != std::string::npos) return c; // «纯音乐» — инструментал
        const std::string cleaned = NeteaseClean(lrc);
        if (lrc.find("[0") != std::string::npos || lrc.find("[1") != std::string::npos) c.synced = cleaned;
        else c.plain = cleaned;
        return c;
    }

    // ---- Kugou: большой каталог текстов со временем строк, быстро получает свежие релизы. Поиск по «исполнитель - название» и длине,
    // текст (LRC в base64) качаем только у записей, прошедших сверку
    struct KugouHit { std::string id, key; Meta meta; };
    std::vector<KugouHit> KugouSearch(Net& n, const std::string& keyword, double length) {
        std::vector<KugouHit> out;
        if (keyword.empty()) return out;
        std::wstring path = L"/search?ver=1&man=yes&client=pc&keyword=" + Enc(keyword) + L"&hash=";
        if (length > 1) path += L"&duration=" + std::to_wstring(static_cast<long long>(length * 1000));
        const json j = json::parse(n.Get(L"lyrics.kugou.com", path), nullptr, false);
        if (!j.is_object() || !j.contains("candidates") || !j["candidates"].is_array()) return out;
        for (const auto& c : j["candidates"]) {
            KugouHit h{ Str(c, "id"), Str(c, "accesskey"), Meta{ Str(c, "song"), Str(c, "singer"), "", Num(c, "duration") / 1000.0 } };
            if (!h.id.empty() && !h.key.empty() && !h.meta.song.empty()) out.push_back(std::move(h));
            if (out.size() >= 8) break;
        }
        return out;
    }
    Candidate KugouLyric(Net& n, const KugouHit& h) {
        Candidate c{ h.meta, "", "", "kugou" };
        const json j = json::parse(n.Get(L"lyrics.kugou.com", L"/download?ver=1&client=pc&fmt=lrc&charset=utf8&id=" + Enc(h.id) + L"&accesskey=" + Enc(h.key)), nullptr, false);
        const std::string b64 = Str(j, "content");
        if (b64.empty() || b64.size() > 512 * 1024) return c;
        std::vector<unsigned char> bytes;
        if (!Crypto::FromBase64(b64, bytes) || bytes.empty()) return c;
        std::string lrc(bytes.begin(), bytes.end());
        if (lrc.size() >= 3 && static_cast<unsigned char>(lrc[0]) == 0xEF && static_cast<unsigned char>(lrc[1]) == 0xBB && static_cast<unsigned char>(lrc[2]) == 0xBF) lrc.erase(0, 3);
        if (lrc.find("çº¯é³ä¹") != std::string::npos) return c; // «纯音乐» — инструментал
        const std::string cleaned = NeteaseClean(lrc); // те же титры «作词 : …»
        if (Lyrics::ParseLrc(cleaned).size() >= 3) c.synced = cleaned;
        return c;
    }

    // ---- Слова со временем (KRC у Kugou): у каждого слова своё начало и длина — подсветка по буквам идёт точно за голосом.
    // KRC: base64 → «krc1» → XOR ключом → zlib. Свой маленький inflate (по мотивам puff.c), чтобы не тянуть zlib в ядро
    class Inflate {
    public:
        Inflate(const uint8_t* data, size_t size) : src_(data), n_(size) {}
        bool Run(std::string& out, size_t limit) {
            if (n_ < 2 || (src_[0] & 0x0F) != 8 || ((src_[0] << 8) | src_[1]) % 31 != 0) return false; // заголовок zlib
            pos_ = 2;
            for (int last = 0; !last;) {
                last = Bits(1);
                const int type = Bits(2);
                if (err_) return false;
                if (type == 0) { if (!Stored(out, limit)) return false; }
                else if (type == 1) { Huff lit, dist; Fixed(lit, dist); if (!Codes(out, limit, lit, dist)) return false; }
                else if (type == 2) { Huff lit, dist; if (!Dynamic(lit, dist) || !Codes(out, limit, lit, dist)) return false; }
                else return false;
            }
            return !err_;
        }
    private:
        struct Huff { uint16_t count[16]{}; uint16_t symbol[320]{}; };
        const uint8_t* src_;
        size_t n_, pos_ = 0;
        uint32_t buf_ = 0;
        int cnt_ = 0;
        bool err_ = false;

        int Bits(int need) {
            uint32_t v = buf_;
            while (cnt_ < need) {
                if (pos_ >= n_) { err_ = true; return 0; }
                v |= static_cast<uint32_t>(src_[pos_++]) << cnt_;
                cnt_ += 8;
            }
            buf_ = v >> need;
            cnt_ -= need;
            return static_cast<int>(v & ((1u << need) - 1));
        }
        static bool Build(Huff& h, const uint8_t* len, int num) {
            for (int i = 0; i < num; ++i) ++h.count[len[i]];
            if (h.count[0] == num) return true;
            int left = 1;
            for (int i = 1; i < 16; ++i) { left <<= 1; left -= h.count[i]; if (left < 0) return false; }
            uint16_t offs[16]{};
            for (int i = 1; i < 15; ++i) offs[i + 1] = static_cast<uint16_t>(offs[i] + h.count[i]);
            for (int i = 0; i < num; ++i) if (len[i]) h.symbol[offs[len[i]]++] = static_cast<uint16_t>(i);
            return true;
        }
        int Decode(const Huff& h) {
            int code = 0, first = 0, index = 0;
            for (int len = 1; len < 16; ++len) {
                code |= Bits(1);
                if (err_) return -1;
                const int count = h.count[len];
                if (code - count < first) return h.symbol[index + (code - first)];
                index += count;
                first = (first + count) << 1;
                code <<= 1;
            }
            err_ = true;
            return -1;
        }
        bool Stored(std::string& out, size_t limit) {
            buf_ = 0; cnt_ = 0;
            if (pos_ + 4 > n_) return false;
            const unsigned len = src_[pos_] | (src_[pos_ + 1] << 8), nlen = src_[pos_ + 2] | (src_[pos_ + 3] << 8);
            pos_ += 4;
            if (len != (~nlen & 0xFFFF) || pos_ + len > n_ || out.size() + len > limit) return false;
            out.append(reinterpret_cast<const char*>(src_ + pos_), len);
            pos_ += len;
            return true;
        }
        static void Fixed(Huff& lit, Huff& dist) {
            uint8_t len[288];
            int i = 0;
            for (; i < 144; ++i) len[i] = 8;
            for (; i < 256; ++i) len[i] = 9;
            for (; i < 280; ++i) len[i] = 7;
            for (; i < 288; ++i) len[i] = 8;
            Build(lit, len, 288);
            for (i = 0; i < 30; ++i) len[i] = 5;
            Build(dist, len, 30);
        }
        bool Dynamic(Huff& lit, Huff& dist) {
            static const uint8_t kOrder[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
            const int nlen = Bits(5) + 257, ndist = Bits(5) + 1, ncode = Bits(4) + 4;
            if (err_ || nlen > 286 || ndist > 30) return false;
            uint8_t len[320]{};
            for (int i = 0; i < ncode; ++i) len[kOrder[i]] = static_cast<uint8_t>(Bits(3));
            Huff lens;
            if (err_ || !Build(lens, len, 19)) return false;
            std::fill(std::begin(len), std::end(len), uint8_t(0));
            for (int i = 0; i < nlen + ndist;) {
                const int sym = Decode(lens);
                if (sym < 0) return false;
                if (sym < 16) { len[i++] = static_cast<uint8_t>(sym); continue; }
                uint8_t value = 0;
                int rep;
                if (sym == 16) { if (i == 0) return false; value = len[i - 1]; rep = 3 + Bits(2); }
                else if (sym == 17) rep = 3 + Bits(3);
                else rep = 11 + Bits(7);
                if (err_ || i + rep > nlen + ndist) return false;
                while (rep--) len[i++] = value;
            }
            if (len[256] == 0) return false;
            return Build(lit, len, nlen) && Build(dist, len + nlen, ndist);
        }
        bool Codes(std::string& out, size_t limit, const Huff& lit, const Huff& dist) {
            static const uint16_t kLBase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
            static const uint8_t kLExt[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
            static const uint16_t kDBase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
            static const uint8_t kDExt[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
            for (;;) {
                int sym = Decode(lit);
                if (sym < 0) return false;
                if (sym < 256) { if (out.size() >= limit) return false; out += static_cast<char>(sym); continue; }
                if (sym == 256) return true;
                sym -= 257;
                if (sym >= 29) return false;
                const size_t len = kLBase[sym] + Bits(kLExt[sym]);
                const int ds = Decode(dist);
                if (ds < 0 || ds >= 30) return false;
                const size_t d = kDBase[ds] + Bits(kDExt[ds]);
                if (err_ || d > out.size() || out.size() + len > limit) return false;
                for (size_t k = 0; k < len; ++k) out += out[out.size() - d];
            }
        }
    };

    std::string Stamp(long long ms) {
        char t[24];
        std::snprintf(t, sizeof(t), "%02lld:%02lld.%03lld", ms / 60000, ms / 1000 % 60, ms % 1000);
        return t;
    }

    // KRC → расширенный LRC: «[00:11.996]<00:11.996>So <00:12.217>the …<конец>» — последняя метка без слова = конец последнего слова
    std::string KrcToLrc(const std::string& krc) {
        std::string out;
        std::istringstream in(krc);
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            long long start = 0, dur = 0;
            int used = 0;
            if (line.size() < 4 || line[0] != '[' || !std::isdigit(static_cast<unsigned char>(line[1])) ||
                std::sscanf(line.c_str(), "[%lld,%lld]%n", &start, &dur, &used) != 2 || used <= 0) continue;
            std::string row = "[" + Stamp(start) + "]";
            long long end = start;
            size_t i = static_cast<size_t>(used);
            while (i < line.size()) {
                long long off = 0, wd = 0, z = 0;
                int n = 0;
                if (line[i] != '<' || std::sscanf(line.c_str() + i, "<%lld,%lld,%lld>%n", &off, &wd, &z, &n) != 3 || n <= 0) { row += line[i++]; continue; }
                i += static_cast<size_t>(n);
                row += "<" + Stamp(start + off) + ">";
                end = std::max(end, start + off + wd);
            }
            out += row + "<" + Stamp(end) + ">\n";
        }
        return out;
    }

    std::string KugouKrc(Net& n, const KugouHit& h) {
        const json j = json::parse(n.Get(L"lyrics.kugou.com", L"/download?ver=1&client=pc&fmt=krc&charset=utf8&id=" + Enc(h.id) + L"&accesskey=" + Enc(h.key)), nullptr, false);
        const std::string b64 = Str(j, "content");
        if (b64.empty() || b64.size() > 512 * 1024) return {};
        std::vector<uint8_t> raw;
        if (!Crypto::FromBase64(b64, raw) || raw.size() <= 4) return {};
        const size_t size = raw.size();
        if (std::memcmp(raw.data(), "krc1", 4) != 0) return {};
        static const uint8_t kKey[16] = { 64, 71, 97, 119, 94, 50, 116, 71, 81, 54, 49, 45, 206, 210, 110, 105 };
        for (size_t i = 4; i < size; ++i) raw[i] ^= kKey[(i - 4) % 16];
        std::string text;
        if (!Inflate(raw.data() + 4, size - 4).Run(text, 2 * 1024 * 1024)) return {};
        if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB) text.erase(0, 3);
        return KrcToLrc(text);
    }

    bool HasWords(const std::vector<Lyrics::Line>& lines) {
        for (const auto& l : lines) if (l.words.size() > 1) return true;
        return false;
    }

    // Текст со словами годится, только если это те же строки в то же время (иначе — другая версия или транслит)
    bool SameLines(const std::vector<Lyrics::Line>& mine, const std::vector<Lyrics::Line>& krc) {
        int total = 0, same = 0;
        for (const auto& a : mine) {
            if (a.text.empty()) continue;
            ++total;
            const std::wstring sa = Squash(Text::ToUtf8(a.text));
            for (const auto& b : krc)
                if (std::fabs(b.at - a.at) <= 4.0 && Squash(Text::ToUtf8(b.text)) == sa) { ++same; break; } // у разных баз время строк расходится на 1–3 с
        }
        return total >= 3 && same * 10 >= total * 7;
    }

    // Добавить к синхронному тексту время слов из KRC подходящей записи Kugou. Не вышло — вернуть пустую строку
    std::string WordTimed(Net& n, const std::string& synced, const std::vector<KugouHit>& hits, const Want& ref, bool strict) {
        const auto mine = Lyrics::ParseLrc(synced);
        if (mine.empty() || HasWords(mine)) return {};
        int tried = 0;
        for (const auto& h : hits) {
            if (tried >= 2 || n.outOfTime()) break;
            if (!Compare(h.meta, ref, strict).ok) continue;
            ++tried;
            const std::string lrc = KugouKrc(n, h);
            if (lrc.empty()) continue;
            const auto krc = Lyrics::ParseLrc(lrc);
            if (HasWords(krc) && SameLines(mine, krc)) return lrc;
        }
        return {};
    }

    // Простой текст с lyrics.ovh (без времени строк, без названия в ответе) — только для песни, подтверждённой каталогом
    Candidate LyricsOvh(Net& n, const Meta& meta) {
        Candidate c{ meta, "", "", "lyrics.ovh" };
        const std::string artist = FirstArtist(meta.artist), song = CleanTitle(meta.song, true);
        if (artist.empty() || song.empty()) return c;
        auto path = [](const std::string& v) {
            std::string e = Text::UrlEncode(v);
            for (size_t p = e.find('+'); p != std::string::npos; p = e.find('+', p)) e.replace(p, 1, "%20");
            return e;
        };
        const json j = json::parse(n.Get(L"api.lyrics.ovh", Text::ToWide("/v1/" + path(artist) + "/" + path(song))), nullptr, false);
        std::string text = Str(j, "lyrics");
        if (Text::Trim(text).size() < 40) return c;
        if (text.rfind("Paroles de la chanson", 0) == 0) if (const size_t nl = text.find('\n'); nl != std::string::npos) text = text.substr(nl + 1);
        c.plain = text;
        return c;
    }

    // ------------------------------------------------------------------ Genius: большая база (русский рэп, каверы), только простой текст.
    // Поиск — открытый поиск сайта, текст — со страницы песни (блоки data-lyrics-container). Берётся, только если сошлись название и исполнитель.
    size_t ElementEnd(const std::string& s, size_t open, const std::string& name) { // конец элемента с вложенными такими же: позиция «>» закрывающего тега
        int depth = 0;
        for (size_t p = open; p < s.size();) {
            const size_t o = s.find("<" + name, p), c = s.find("</" + name, p);
            if (c == std::string::npos) return std::string::npos;
            if (o != std::string::npos && o < c) { ++depth; p = o + 1; continue; }
            --depth;
            p = c + 1;
            if (depth <= 0) return s.find('>', c);
        }
        return std::string::npos;
    }

    std::string TagName(const std::string& s, size_t open) {
        size_t e = open + 1;
        while (e < s.size() && std::isalnum(static_cast<unsigned char>(s[e]))) ++e;
        return s.substr(open + 1, e - open - 1);
    }

    std::string HtmlText(const std::string& s) { // <br> — перенос строки, теги прочь, сущности — в буквы
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size();) {
            if (s[i] == '<') {
                const size_t e = s.find('>', i);
                if (e == std::string::npos) break;
                if ((s[i + 1] == 'b' || s[i + 1] == 'B') && i + 2 < s.size() && (s[i + 2] == 'r' || s[i + 2] == 'R')) out += '\n';
                i = e + 1;
                continue;
            }
            if (s[i] == '&') {
                const size_t e = s.find(';', i);
                if (e != std::string::npos && e - i <= 9) {
                    const std::string ent = s.substr(i + 1, e - i - 1);
                    std::string rep;
                    bool known = true;
                    if (ent == "amp") rep = "&";
                    else if (ent == "quot") rep = "\"";
                    else if (ent == "apos") rep = "'";
                    else if (ent == "lt") rep = "<";
                    else if (ent == "gt") rep = ">";
                    else if (ent == "nbsp") rep = " ";
                    else if (ent.size() > 1 && ent[0] == '#') {
                        const bool hex = ent[1] == 'x' || ent[1] == 'X';
                        const unsigned long cp = std::strtoul(ent.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10);
                        if (cp > 0 && cp < 0xD800) rep = Text::ToUtf8(std::wstring(1, static_cast<wchar_t>(cp)));
                    } else known = false;
                    if (known) { out += rep; i = e + 1; continue; }
                }
            }
            out += s[i++];
        }
        return out;
    }

    std::vector<std::pair<std::string, Meta>> GeniusSearch(Net& n, const std::string& query) {
        std::vector<std::pair<std::string, Meta>> out;
        const json j = json::parse(n.Get(L"genius.com", L"/api/search/multi?q=" + Enc(query)), nullptr, false);
        if (!j.is_object() || !j.contains("response") || !j["response"].is_object()) return out;
        const json& resp = j["response"];
        if (!resp.contains("sections") || !resp["sections"].is_array()) return out;
        for (const auto& sec : resp["sections"]) {
            if (Str(sec, "type") != "song" || !sec.contains("hits") || !sec["hits"].is_array()) continue;
            for (const auto& h : sec["hits"]) {
                if (!h.is_object() || !h.contains("result") || !h["result"].is_object()) continue;
                const json& r = h["result"];
                const std::string artist = Str(r, "artist_names"), path = Str(r, "path");
                if (path.empty() || path[0] != '/' || artist.find("Genius") != std::string::npos) continue; // переводы и транслит — не сам текст
                out.push_back({ path, Meta{ Str(r, "title"), artist, "", 0 } });
            }
        }
        return out;
    }

    Candidate GeniusLyric(Net& n, const std::string& path, const Meta& meta) {
        Candidate c{ meta, "", "", "genius" };
        const std::string html = n.Get(L"genius.com", Text::ToWide(path));
        std::string raw;
        for (size_t at = html.find("data-lyrics-container=\"true\""); at != std::string::npos; at = html.find("data-lyrics-container=\"true\"", at + 1)) {
            const size_t open = html.rfind('<', at);
            if (open == std::string::npos) break;
            const std::string name = TagName(html, open);
            const size_t start = html.find('>', at), end = name.empty() ? std::string::npos : ElementEnd(html, open, name);
            if (start == std::string::npos || end == std::string::npos || end <= start) break;
            std::string inner = html.substr(start + 1, html.rfind('<', end) - start - 1);
            // служебные вставки внутри блока («N Contributors», «Read More») помечены data-exclude-from-selection
            for (size_t ex; (ex = inner.find("data-exclude-from-selection=\"true\"")) != std::string::npos;) {
                const size_t eo = inner.rfind('<', ex);
                const std::string en = eo == std::string::npos ? "" : TagName(inner, eo);
                const size_t ee = en.empty() ? std::string::npos : ElementEnd(inner, eo, en);
                if (ee == std::string::npos) { inner.erase(eo == std::string::npos ? ex : eo); break; }
                inner.erase(eo, ee + 1 - eo);
            }
            raw += inner + "<br>";
            at = end;
        }
        std::string text, line;
        bool blank = false;
        const std::string all = HtmlText(raw);
        for (size_t p = 0; p <= all.size(); ++p) {
            if (p < all.size() && all[p] != '\n') { line += all[p]; continue; }
            const std::string t = Text::Trim(line);
            line.clear();
            if (t.size() > 1 && t.front() == '[' && t.back() == ']') continue; // [Куплет 1], [Припев] — не слова
            if (t.empty()) { if (!text.empty()) blank = true; continue; }
            if (text.empty() && t.back() == ':' && t.size() < 40) continue; // «Текст:», «Lyrics:» в начале — подпись, не слова
            if (blank) text += "\n";
            blank = false;
            text += t + "\n";
        }
        if (Text::Trim(text).size() >= 40) c.plain = text;
        return c;
    }

    // ------------------------------------------------------------------ строки
    std::vector<Lyrics::Line> PlainLines(const std::string& s) {
        std::vector<Lyrics::Line> lines;
        size_t p = 0;
        while (p < s.size()) {
            size_t e = s.find('\n', p);
            if (e == std::string::npos) e = s.size();
            std::string line = s.substr(p, e - p);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back({ 0, Text::ToWide(Text::Trim(line)), {} });
            p = e + 1;
        }
        while (!lines.empty() && lines.back().text.empty()) lines.pop_back();
        while (!lines.empty() && lines.front().text.empty()) lines.erase(lines.begin());
        return lines;
    }

    // ------------------------------------------------------------------ кэш на диске (рядом с exe, папка lyrics)
    std::mutex g_cacheMutex;

    fs::path CacheFile(const std::string& key) {
        unsigned long long h = 1469598103934665603ull;
        for (unsigned char c : key) { h ^= c; h *= 1099511628211ull; }
        char name[32];
        std::snprintf(name, sizeof name, "%016llx.lrc", h);
        return Os::FsPath(Text::DataDirectory()) / "lyrics" / name;
    }

    struct Cached { bool ok = false; std::string state, source, body; long long time = 0; };

    Cached ReadCache(const std::string& key) {
        std::lock_guard lock(g_cacheMutex);
        Cached c;
        std::ifstream in(CacheFile(key), std::ios::binary);
        if (!in) return c;
        std::string line, savedKey;
        if (!std::getline(in, line) || line.rfind("#zaviria-lyrics", 0) != 0) return c;
        while (in.peek() == '#' && std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("#key: ", 0) == 0) savedKey = line.substr(6);
            else if (line.rfind("#state: ", 0) == 0) c.state = line.substr(8);
            else if (line.rfind("#source: ", 0) == 0) c.source = line.substr(9);
            else if (line.rfind("#time: ", 0) == 0) c.time = std::atoll(line.c_str() + 7);
        }
        if (savedKey != key) return c; // совпал хэш у другой песни
        std::stringstream rest;
        rest << in.rdbuf();
        c.body = rest.str();
        c.ok = !c.state.empty();
        return c;
    }

    void WriteCache(const std::string& key, const std::string& state, const std::string& source, const std::string& body) {
        std::lock_guard lock(g_cacheMutex);
        const fs::path file = CacheFile(key);
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        const fs::path tmp = file.wstring() + L".tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out) return;
            out << "#zaviria-lyrics 2\n#key: " << key << "\n#state: " << state << "\n#source: " << source << "\n#time: "
                << static_cast<long long>(std::time(nullptr)) << "\n" << body;
            if (!out) return;
        }
        fs::rename(tmp, file, ec); // целиком или никак: не оставляем полфайла при выходе
        if (ec) fs::remove(tmp, ec);
    }

    // ------------------------------------------------------------------ поиск
    struct Found {
        Lyrics::Result result;
        Best best;
        std::string verified; // какие каталоги подтвердили песню: «deezer,itunes»
        Meta identity;        // какая это песня по каталогам
        int requests = 0;
        bool instrumental = false; // песня без слов
    };

    std::vector<Want> Wants(const std::string& title, const std::string& artistRaw, double length) {
        const std::string artist = CleanArtist(artistRaw);
        std::vector<Want> wants;
        auto add = [&](std::string song, std::string by, bool unsure) {
            song = Text::Trim(song);
            if (song.empty()) return;
            for (const auto& w : wants) if (Squash(w.song) == Squash(song) && Squash(w.artist) == Squash(by)) return;
            wants.push_back({ song, Text::Trim(by), length, unsure || by.empty() });
        };
        const std::string light = CleanTitle(title, false), bare = CleanTitle(title, true);
        // «Исполнитель - Песня» прямо в названии (YouTube, браузер): исполнитель плеера тогда — часто канал
        std::string left, right;
        for (const char* dash : { " — ", " – ", " - ", " ~ " }) {
            if (const size_t at = light.find(dash); at != std::string::npos) {
                left = Text::Trim(light.substr(0, at));
                right = CleanTitle(light.substr(at + strlen(dash)), false);
                break;
            }
        }
        const bool leftIsArtist = !left.empty() && !artist.empty() && ArtistSimilar(artist, left) >= 0.75;
        if (!left.empty() && leftIsArtist) add(right, left, false);
        add(light, artist, false);
        if (bare != light) add(bare, artist, false);
        if (!left.empty() && !leftIsArtist) { add(right, left, true); add(left, right, true); add(right, artist, true); } // порядок бывает и «Песня - Исполнитель»; «Персонаж — Песня | Канал» — песня канала
        return wants;
    }

    Found Lookup(const std::string& title, const std::string& artistRaw, const std::string& album, double length) {
        Found f;
        Net net;
        const std::vector<Want> wants = Wants(title, artistRaw, length);
        if (wants.empty()) return f;
        const Want& w0 = wants.front();

        // 1) параллельно: три каталога (какая это песня) и первые запросы текста
        auto deezer = std::async(std::launch::async, [&] { return Deezer(net, w0); });
        auto itunes = std::async(std::launch::async, [&] { return Itunes(net, w0); });
        auto brainz = std::async(std::launch::async, [&] { return MusicBrainz(net, w0); });
        auto netease = std::async(std::launch::async, [&] { return NeteaseSearch(net, Text::Trim(CleanTitle(w0.song, true) + " " + FirstArtist(w0.artist))); });
        auto kugou = std::async(std::launch::async, [&] {
            return KugouSearch(net, w0.artist.empty() ? CleanTitle(w0.song, true) : FirstArtist(w0.artist) + " - " + CleanTitle(w0.song, true), length);
        });
        auto lrcGet = std::async(std::launch::async, [&] {
            std::vector<Candidate> all;
            for (size_t i = 0; i < wants.size() && i < 2; ++i) {
                auto got = LrclibGet(net, wants[i], wants[i].artist, i == 0 ? album : "");
                if (got.empty() && i == 0 && !album.empty()) got = LrclibGet(net, wants[i], wants[i].artist, "");
                all.insert(all.end(), got.begin(), got.end());
            }
            return all;
        });
        auto lrcSearch = std::async(std::launch::async, [&] {
            return w0.artist.empty() ? LrclibSearch(net, L"track_name=" + Enc(w0.song))
                                     : LrclibSearch(net, L"track_name=" + Enc(w0.song) + L"&artist_name=" + Enc(FirstArtist(w0.artist)));
        });

        // какая это песня: запись каталога, совпавшая с одним из вариантов; чем больше каталогов согласны — тем увереннее
        struct Hit { Meta meta; double score = 1e18; size_t want = 0; };
        Hit identity;
        std::vector<std::string> agree;
        auto vote = [&](const std::vector<Meta>& list, const char* name) {
            bool any = false;
            for (const auto& m : list)
                for (size_t i = 0; i < wants.size(); ++i) {
                    const Match mt = Compare(m, wants[i], false);
                    if (!mt.ok) continue;
                    any = true;
                    const double score = (1 - mt.title) * 40 + (1 - std::min(1.0, mt.artist)) * 20 + (mt.known ? std::min(mt.diff, 30.0) : 6) + i * 3;
                    if (score < identity.score) identity = { m, score, i };
                }
            if (any) agree.push_back(name);
        };
        vote(deezer.get(), "deezer");
        vote(itunes.get(), "itunes");
        vote(brainz.get(), "musicbrainz");
        const bool confirmed = !agree.empty();
        // с чем сверять текст: песня из каталога (у YouTube исполнитель — часто канал), длина — как у плеера
        Want ref = confirmed ? Want{ identity.meta.song, identity.meta.artist, length > 1 ? length : identity.meta.length, false } : w0;
        const bool strict = !confirmed; // песню не знает ни один каталог — текст берём только при точном совпадении
        for (size_t i = 0; i < agree.size(); ++i) f.verified += (i ? "," : "") + agree[i];
        f.identity = identity.meta;

        Best& best = f.best;
        std::vector<Candidate> seen; // всё, что пришло из LRCLIB: если своего текста нет — вдруг это кавер
        auto take = [&](const std::vector<Candidate>& list) { for (const auto& c : list) { Consider(c, ref, strict, best); seen.push_back(c); } };
        take(lrcGet.get());
        take(lrcSearch.get());
        // LRCLIB знает эту песню как инструментал — слов нет; иначе NetEase и другие подсунут текст чужой песни с тем же названием
        for (const auto& c : seen)
            if (c.instrumental && Compare(c.meta, ref, false).ok) { f.instrumental = true; return f; }

        // NetEase: текст качаем у двух лучших по сверке
        auto neteaseFrom = [&](const std::vector<std::pair<long long, Meta>>& songs) {
            std::vector<std::pair<double, std::pair<long long, Meta>>> ok;
            for (const auto& s : songs) {
                const Match mt = Compare(s.second, ref, strict);
                if (mt.ok) ok.push_back({ (1 - mt.title) * 40 + (1 - std::min(1.0, mt.artist)) * 20 + (mt.known ? mt.diff : 6), s });
            }
            std::sort(ok.begin(), ok.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (size_t i = 0; i < ok.size() && i < 2 && !best.strong(); ++i) Consider(NeteaseLyric(net, ok[i].second.first, ok[i].second.second), ref, strict, best);
        };
        if (!best.strong()) neteaseFrom(netease.get());
        auto kugouFrom = [&](const std::vector<KugouHit>& hits) {
            std::vector<std::pair<double, const KugouHit*>> ok;
            for (const auto& h : hits) {
                const Match mt = Compare(h.meta, ref, strict);
                if (mt.ok) ok.push_back({ (1 - mt.title) * 40 + (1 - std::min(1.0, mt.artist)) * 20 + (mt.known ? mt.diff : 6), &h });
            }
            std::sort(ok.begin(), ok.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (size_t i = 0; i < ok.size() && i < 2 && !best.strong(); ++i) Consider(KugouLyric(net, *ok[i].second), ref, strict, best);
        };
        const std::vector<KugouHit> kugouHits = kugou.get();
        if (!best.strong()) kugouFrom(kugouHits);

        // 2) по настоящему названию из каталога
        if (confirmed && !best.strong()) {
            const Meta& m = identity.meta;
            take(LrclibGet(net, ref, m.artist, m.album));
            if (!best.strong()) take(LrclibGet(net, ref, FirstArtist(m.artist), ""));
            if (!best.strong()) take(LrclibSearch(net, L"track_name=" + Enc(CleanTitle(m.song, true)) + L"&artist_name=" + Enc(FirstArtist(m.artist))));
            if (!best.strong() && (Squash(m.song) != Squash(w0.song) || Squash(m.artist) != Squash(w0.artist)))
                neteaseFrom(NeteaseSearch(net, CleanTitle(m.song, true) + " " + FirstArtist(m.artist)));
            if (!best.strong() && (Squash(m.song) != Squash(w0.song) || Squash(m.artist) != Squash(w0.artist)))
                kugouFrom(KugouSearch(net, FirstArtist(m.artist) + " - " + CleanTitle(m.song, true), ref.length));
        }
        // 3) остальные варианты названия и поиск без исполнителя (исполнитель записан иначе: «Мари» / «Marie»)
        for (size_t i = 0; i < wants.size() && i < 3 && !best.strong(); ++i) {
            if (i > 0 && !wants[i].artist.empty()) take(LrclibSearch(net, L"track_name=" + Enc(wants[i].song) + L"&artist_name=" + Enc(FirstArtist(wants[i].artist))));
            if (!best.strong()) take(LrclibSearch(net, L"q=" + Enc(wants[i].song + " " + FirstArtist(wants[i].artist))));
        }
        if (best.c.synced.empty()) take(LrclibSearch(net, L"track_name=" + Enc(CleanTitle(ref.song, true))));
        // 4) простой текст с lyrics.ovh — только для песни, которую подтвердил каталог
        if (best.c.synced.empty() && best.c.plain.empty() && confirmed) Consider(LyricsOvh(net, identity.meta), ref, false, best);
        // 4б) Genius — там много того, чего нет в LRCLIB и NetEase (русский рэп, каверы); только простой текст
        if (best.c.synced.empty() && best.c.plain.empty()) {
            std::vector<std::string> queries;
            const auto addQuery = [&](const std::string& artist, const std::string& song) {
                const std::string q = Text::Trim(FirstArtist(artist) + " " + CleanTitle(song, true));
                if (!CleanTitle(song, true).empty() && std::find(queries.begin(), queries.end(), q) == queries.end()) queries.push_back(q);
            };
            addQuery(ref.artist, ref.song);
            addQuery(w0.artist, w0.song);
            for (size_t qi = 0; qi < queries.size() && best.c.plain.empty(); ++qi) {
                std::vector<std::pair<double, std::pair<std::string, Meta>>> ok;
                for (const auto& h : GeniusSearch(net, queries[qi])) {
                    const Match mt = Compare(h.second, ref, strict);
                    if (mt.ok) ok.push_back({ (1 - mt.title) * 40 + (1 - std::min(1.0, mt.artist)) * 20, h });
                }
                std::stable_sort(ok.begin(), ok.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                for (size_t i = 0; i < ok.size() && i < 2 && best.c.plain.empty(); ++i) Consider(GeniusLyric(net, ok[i].second.first, ok[i].second.second), ref, strict, best);
            }
        }

        // 5) (убрано) текст оригинала для кавера: каверы часто переведены — у русского кавера получались японские
        // и английские слова. Своего текста нет — честно «не нашёлся», а не чужие слова.
        const std::string original;

        // 6) время каждого слова: тот же текст из KRC (Kugou) — для подсветки по буквам
        if (!best.c.synced.empty() && original.empty())
            if (std::string words = WordTimed(net, best.c.synced, kugouHits, ref, strict); !words.empty()) { best.c.synced = std::move(words); best.c.source += " + krc"; }

        Lyrics::Result& r = f.result;
        if (!best.c.synced.empty()) {
            r.lines = Lyrics::ParseLrc(best.c.synced);
            if (!r.lines.empty()) r.state = Lyrics::State::Synced;
        }
        if (r.state != Lyrics::State::Synced && !best.c.plain.empty()) {
            r.lines = PlainLines(best.c.plain);
            if (!r.lines.empty()) r.state = Lyrics::State::Plain;
        }
        if (r.state == Lyrics::State::Synced || r.state == Lyrics::State::Plain) {
            r.source = best.c.source;
            r.original = original;
        }
        else { r.state = Lyrics::State::NotFound; r.lines.clear(); }
        f.requests = net.requests.load();
        r.offline = r.state == Lyrics::State::NotFound && f.requests > 0 && net.failed.load() == f.requests; // ни один запрос не прошёл — сети нет
        return f;
    }

    std::string OriginalOf(const std::string& source) {
        static const std::string kMark = "оригинал: ";
        const size_t at = source.find(kMark);
        return at == std::string::npos ? std::string() : source.substr(at + kMark.size());
    }
}

// ---------------------------------------------------------------------- снаружи
std::vector<Lyrics::Line> Lyrics::ParseLrc(const std::string& lrc) {
    std::vector<Line> out;
    double offset = 0; // [offset:+250] — тег LRC, миллисекунды: плюс — слова раньше
    size_t pos = 0;
    while (pos < lrc.size()) {
        size_t end = lrc.find('\n', pos);
        if (end == std::string::npos) end = lrc.size();
        std::string line = lrc.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        int ms = 0;
        if (std::sscanf(line.c_str(), "[offset:%d]", &ms) == 1) { offset = ms / 1000.0; continue; }
        std::vector<double> times; // у строки может быть несколько меток: [00:12.00][01:30.00]припев
        size_t at = 0;
        for (;;) {
            int mm = 0;
            double ss = 0;
            const size_t close = line.find(']', at);
            if (at >= line.size() || line[at] != '[' || close == std::string::npos || std::sscanf(line.c_str() + at + 1, "%d:%lf", &mm, &ss) != 2) break;
            times.push_back(mm * 60 + ss);
            at = close + 1;
        }
        if (times.empty()) continue;
        // слова с метками <мм:сс.сс> (расширенный LRC): метки убираем из текста, время слова запоминаем
        Line L;
        std::string text;
        std::vector<std::pair<double, size_t>> wordsUtf8;
        const std::string rest = line.substr(at);
        for (size_t i = 0; i < rest.size();) {
            int mm = 0;
            double ss = 0;
            const size_t close = rest.find('>', i);
            if (rest[i] == '<' && close != std::string::npos && std::sscanf(rest.c_str() + i + 1, "%d:%lf", &mm, &ss) == 2) {
                wordsUtf8.push_back({ mm * 60 + ss, text.size() });
                i = close + 1;
                continue;
            }
            text += rest[i++];
        }
        size_t lead = 0;
        while (lead < text.size() && (text[lead] == ' ' || text[lead] == '\t')) ++lead;
        const std::string trimmed = Text::Trim(text);
        L.text = Text::ToWide(trimmed);
        for (const auto& [t, byte] : wordsUtf8) { // байты UTF-8 → символы строки
            const size_t from = byte > lead ? byte - lead : 0;
            L.words.push_back({ t - offset, Text::ToWide(trimmed.substr(0, std::min(from, trimmed.size()))).size() });
        }
        for (double t : times) { // у повтора [00:12][01:30] время слов сдвигается вместе со строкой
            Line copy = L;
            copy.at = t - offset;
            for (auto& w : copy.words) w.first += t - times.front();
            out.push_back(std::move(copy));
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Line& a, const Line& b) { return a.at < b.at; });
    return out;
}

std::string Lyrics::Key(const std::string& title, const std::string& artist) {
    return Text::ToUtf8(Squash(CleanTitle(title, true))) + "|" + Text::ToUtf8(Squash(FirstArtist(CleanArtist(artist))));
}

Lyrics::Result Lyrics::Find(const std::string& title, const std::string& artist, const std::string& album, double duration) {
    const std::string key = Key(title, artist);
    const Cached c = ReadCache(key);
    const long long age = c.ok ? static_cast<long long>(std::time(nullptr)) - c.time : 0;
    const bool coverCache = c.ok && !OriginalOf(c.source).empty(); // старый кэш с текстом оригинала вместо кавера — ищем заново
    if (c.ok && c.state == "synced" && !coverCache) {
        Result r;
        r.lines = ParseLrc(c.body);
        r.state = r.lines.empty() ? State::NotFound : State::Synced;
        r.source = c.source;
        r.original = OriginalOf(c.source);
        // старый кэш без времени слов: один раз спросить KRC (пометка «krc» в источнике — больше не спрашиваем)
        if (!r.lines.empty() && !HasWords(r.lines) && c.source.find("krc") == std::string::npos && r.original.empty()) {
            Net net;
            const auto wants = Wants(title, artist, duration);
            if (!wants.empty()) {
                const Want& w0 = wants.front();
                const auto hits = KugouSearch(net, w0.artist.empty() ? CleanTitle(w0.song, true) : FirstArtist(w0.artist) + " - " + CleanTitle(w0.song, true), duration);
                std::string words = WordTimed(net, c.body, hits, w0, false);
                const bool ok = !words.empty();
                if (ok) { r.lines = ParseLrc(words); r.source = c.source + " + krc"; }
                if (net.failed.load() < net.requests.load() || ok) WriteCache(key, "synced", ok ? r.source : c.source + " · krc-", ok ? words : c.body); // без сети — спросим в другой раз
            }
        }
        if (!r.lines.empty()) return r;
    }
    Result cachedPlain;
    if (c.ok && c.state == "plain" && !coverCache) {
        cachedPlain.lines = PlainLines(c.body);
        cachedPlain.state = cachedPlain.lines.empty() ? State::NotFound : State::Plain;
        cachedPlain.source = c.source;
        cachedPlain.original = OriginalOf(c.source);
        if ((age < 86400 || c.source == "вручную") && !cachedPlain.lines.empty()) return cachedPlain; // вставленный руками — навсегда // через сутки — вдруг появился текст со временем (LRCLIB пополняется часто)
    }
    if (c.ok && c.state == "none3" && age < 86400) // none3: после Genius — старые «не нашлось» ищем заново
        { Result r; r.state = State::NotFound; r.source = "cache"; return r; } // не нашлось — сутки не дёргаем сеть (у свежих релизов текст появляется быстро)

    const Found f = Lookup(title, artist, album, duration);
    Result r = f.result;
    if (r.state == State::Synced) WriteCache(key, "synced", r.source, f.best.c.synced);
    else if (r.state == State::Plain) WriteCache(key, "plain", r.source, f.best.c.plain);
    else if (!cachedPlain.lines.empty()) { WriteCache(key, "plain", cachedPlain.source, c.body); r = cachedPlain; } // освежаем дату
    else if (!r.offline) WriteCache(key, "none3", "", "");
    Log::Write("текст песни: «" + title + "» — " + artist + ": " + (r.state == State::Synced ? "есть по времени" : r.state == State::Plain ? "есть без времени" : r.offline ? "нет сети" : f.instrumental ? "песня без слов" : "не нашёлся") +
               (r.source.empty() ? "" : " (" + r.source + ")") + (f.verified.empty() ? ", ни один каталог не знает песню" : ", песню подтвердили: " + f.verified) +
               ", запросов " + std::to_string(f.requests));
    return r;
}

int Lyrics::RunTest(const std::wstring& args) {
    // аргументы после флага: «in.txt» «out.txt» (в кавычках или без пробелов)
    std::vector<std::wstring> parts;
    size_t at = args.find(kTestFlag);
    std::wstring rest = at == std::wstring::npos ? L"" : args.substr(at + wcslen(kTestFlag));
    for (size_t i = 0; i < rest.size();) {
        while (i < rest.size() && rest[i] == L' ') ++i;
        if (i >= rest.size()) break;
        size_t end;
        if (rest[i] == L'"') { end = rest.find(L'"', i + 1); parts.push_back(rest.substr(i + 1, end == std::wstring::npos ? std::wstring::npos : end - i - 1)); i = end == std::wstring::npos ? rest.size() : end + 1; }
        else { end = rest.find(L' ', i); parts.push_back(rest.substr(i, end == std::wstring::npos ? std::wstring::npos : end - i)); i = end == std::wstring::npos ? rest.size() : end; }
    }
    if (parts.size() < 2) return 2;
    std::ifstream in{ fs::path(parts[0]) };
    std::ofstream out{ fs::path(parts[1]), std::ios::binary | std::ios::trunc };
    std::string line;
    int total = 0, synced = 0, plain = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> fl;
        size_t p = 0;
        for (;;) { const size_t t = line.find('\t', p); fl.push_back(line.substr(p, t == std::string::npos ? std::string::npos : t - p)); if (t == std::string::npos) break; p = t + 1; }
        while (fl.size() < 3) fl.push_back("");
        const auto t0 = std::chrono::steady_clock::now();
        const Found f = Lookup(fl[0], fl[1], "", std::atof(fl[2].c_str()));
        const Result& r = f.result;
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        ++total;
        if (r.state == State::Synced) ++synced;
        if (r.state == State::Plain) ++plain;
        std::string first;
        for (const auto& l : r.lines) if (!l.text.empty()) { first = Text::ToUtf8(l.text); break; }
        out << (r.state == State::Synced ? "SYNC " : r.state == State::Plain ? "PLAIN" : r.offline ? "OFFL " : "NONE ") << "\t" << fl[0] << "\t" << fl[1] << "\t"
            << r.source << "\t" << f.best.c.meta.song << " / " << f.best.c.meta.artist << "\tcatalogs=" << (f.verified.empty() ? "-" : f.verified)
            << " (" << f.identity.song << " / " << f.identity.artist << ")\t" << ms << "ms\t" << f.requests << "req\t" << first << "\n";
        out.flush();
    }
    out << "# total " << total << ", synced " << synced << ", plain " << plain << "\n";
    return 0;
}

bool Lyrics::HasCache(const std::string& title, const std::string& artist) {
    return ReadCache(Key(title, artist)).ok;
}

void Lyrics::Forget(const std::string& title, const std::string& artist) {
    const std::string key = Key(title, artist);
    if (const Cached c = ReadCache(key); !c.ok || c.source == "вручную") return; // вставленное руками не трогаем
    std::lock_guard lock(g_cacheMutex);
    std::error_code ec;
    fs::remove(CacheFile(key), ec);
}

Lyrics::Result Lyrics::SaveManual(const std::string& title, const std::string& artist, const std::string& text) {
    Result r;
    const std::string body = Text::Trim(text);
    if (body.size() < 10 || body.size() > 200000) return r;
    std::vector<Line> lines = ParseLrc(body); // скопировали LRC со временем строк — будет караоке
    if (lines.size() >= 3) {
        r.state = State::Synced;
        r.lines = std::move(lines);
        WriteCache(Key(title, artist), "synced", "вручную", body);
    } else {
        r.lines = PlainLines(body);
        if (r.lines.empty()) return r;
        r.state = State::Plain;
        WriteCache(Key(title, artist), "plain", "вручную", body);
    }
    r.source = "вручную";
    return r;
}
