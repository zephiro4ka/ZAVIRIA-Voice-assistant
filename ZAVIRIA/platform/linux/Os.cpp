#include "../Os.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <fstream>
#include <mutex>
#include <sstream>
#include <system_error>
#include <time.h>
#include <unistd.h>

#include <unicode/unorm2.h>

namespace {
    void PutUtf8(std::string& out, char32_t c) {
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18)); out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }

    // строгая проверка: true — весь текст корректный UTF-8
    bool DecodeUtf8(const std::string& s, std::wstring& out) {
        bool ok = true;
        out.clear();
        out.reserve(s.size());
        for (size_t i = 0; i < s.size();) {
            const unsigned char b = static_cast<unsigned char>(s[i]);
            int n = b < 0x80 ? 0 : (b >> 5) == 0x6 ? 1 : (b >> 4) == 0xE ? 2 : (b >> 3) == 0x1E ? 3 : -1;
            char32_t c = n == 0 ? b : n == 1 ? (b & 0x1F) : n == 2 ? (b & 0x0F) : (b & 0x07);
            bool good = n >= 0 && i + static_cast<size_t>(n) < s.size();
            for (int k = 1; good && k <= n; ++k) {
                const unsigned char cb = static_cast<unsigned char>(s[i + k]);
                if ((cb & 0xC0) != 0x80) good = false;
                else c = (c << 6) | (cb & 0x3F);
            }
            if (good) {
                static constexpr char32_t kMin[] = { 0, 0x80, 0x800, 0x10000 };
                if (c < kMin[n] || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) good = false;
            }
            if (!good) { ok = false; out += L'\xFFFD'; ++i; continue; }
            out += static_cast<wchar_t>(c);
            i += n + 1;
        }
        return ok;
    }

}

std::wstring Os::FromCp1251(const std::string& s) {
    static constexpr char16_t kHigh[64] = { // 0x80…0xBF; 0xC0…0xFF — А…я подряд
        0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
        0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0xFFFD, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
        0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
        0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457 };
    std::wstring out;
    out.reserve(s.size());
    for (const char ch : s) {
        const unsigned char b = static_cast<unsigned char>(ch);
        out += b < 0x80 ? static_cast<wchar_t>(b) : b < 0xC0 ? static_cast<wchar_t>(kHigh[b - 0x80]) : static_cast<wchar_t>(0x0410 + (b - 0xC0));
    }
    return out;
}

std::wstring Os::FromUtf8(const std::string& utf8) {
    std::wstring out;
    DecodeUtf8(utf8, out);
    return out;
}

std::string Os::ToUtf8(const std::wstring& wide) {
    std::string out;
    out.reserve(wide.size());
    for (const wchar_t ch : wide) {
        const char32_t c = static_cast<char32_t>(ch);
        PutUtf8(out, c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF) ? U'\xFFFD' : c);
    }
    return out;
}

std::wstring Os::ExecutablePath() {
    std::string buf(4096, '\0');
    for (;;) {
        const ssize_t n = readlink("/proc/self/exe", buf.data(), buf.size());
        if (n < 0) return {};
        if (static_cast<size_t>(n) < buf.size()) { buf.resize(static_cast<size_t>(n)); return FromUtf8(buf); }
        if (buf.size() >= 1u << 16) return {};
        buf.resize(buf.size() * 2);
    }
}

uint64_t Os::TickMs() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec) / 1000000u;
}

void Os::SleepMs(unsigned ms) {
    timespec ts{ static_cast<time_t>(ms / 1000), static_cast<long>(ms % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {}
}

std::filesystem::path Os::FsPath(const std::wstring& path) { return std::filesystem::path(ToUtf8(path)); }
std::wstring Os::FromFsPath(const std::filesystem::path& path) { return FromUtf8(path.string()); }

namespace {
    wchar_t LowerChar(wchar_t c) {
        if (c >= L'A' && c <= L'Z') return c + 32;
        if (c < 0x80) return c;
        if (c >= 0x410 && c <= 0x42F) return c + 0x20;              // А…Я
        if (c >= 0x400 && c <= 0x40F) return c + 0x50;              // Ё, Ђ…Џ
        if ((c >= 0xC0 && c <= 0xDE && c != 0xD7)) return c + 0x20; // латиница-1
        if (c >= 0x100 && c <= 0x17F && c != 0x130 && c != 0x138 && c != 0x149 && c != 0x178) {
            const bool evenUpper = (c < 0x138) || (c > 0x148 && c < 0x178);
            return evenUpper ? ((c & 1) == 0 ? c + 1 : c) : ((c & 1) == 1 ? c + 1 : c);
        }
        if (c >= 0x391 && c <= 0x3AB && c != 0x3A2) return c + 0x20; // греческий
        if (c >= 0x490 && c <= 0x4BF && (c & 1) == 0) return c + 1;  // Ґ и др.
        const wint_t r = std::towlower(static_cast<wint_t>(c));
        return static_cast<wchar_t>(r);
    }
    wchar_t UpperChar(wchar_t c) {
        if (c >= L'a' && c <= L'z') return c - 32;
        if (c < 0x80) return c;
        if (c >= 0x430 && c <= 0x44F) return c - 0x20;
        if (c >= 0x450 && c <= 0x45F) return c - 0x50;
        if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 0x20;
        if (c >= 0x100 && c <= 0x17F && c != 0x131 && c != 0x138 && c != 0x149 && c != 0x17F) {
            const bool evenUpper = (c < 0x138) || (c > 0x148 && c < 0x178);
            return evenUpper ? ((c & 1) == 1 ? c - 1 : c) : ((c & 1) == 0 ? c - 1 : c);
        }
        if (c >= 0x3B1 && c <= 0x3CB && c != 0x3C2) return c - 0x20;
        if (c >= 0x491 && c <= 0x4BF && (c & 1) == 1) return c - 1;
        return static_cast<wchar_t>(std::towupper(static_cast<wint_t>(c)));
    }
}

std::wstring Os::Lower(std::wstring text) { for (wchar_t& c : text) c = LowerChar(c); return text; }
std::wstring Os::Upper(std::wstring text) { for (wchar_t& c : text) c = UpperChar(c); return text; }

bool Os::IsLetter(wchar_t c) {
    if (c < 0x80) return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
    if (c >= 0xC0 && c <= 0x24F) return c != 0xD7 && c != 0xF7;
    if (c >= 0x370 && c <= 0x52F) return c != 0x37E && c != 0x387 && !(c >= 0x482 && c <= 0x489);
    if (c >= 0x3040 && c <= 0x9FFF) return true;    // кана и иероглифы
    if (c >= 0xAC00 && c <= 0xD7A3) return true;    // хангыль
    return std::iswalpha(static_cast<wint_t>(c)) != 0;
}

bool Os::IsLetterOrDigit(wchar_t c) { return (c >= L'0' && c <= L'9') || IsLetter(c); }

std::wstring Os::DecomposeKD(const std::wstring& text) {
    if (text.empty()) return text;
    UErrorCode status = U_ZERO_ERROR;
    const UNormalizer2* nfkd = unorm2_getNFKDInstance(&status);
    if (U_FAILURE(status)) return text;
    std::u16string in; // wchar_t в Linux — UTF-32, ICU работает в UTF-16
    for (wchar_t c : text) {
        const uint32_t u = static_cast<uint32_t>(c);
        if (u >= 0x10000 && u <= 0x10FFFF) { in += static_cast<char16_t>(0xD800 + ((u - 0x10000) >> 10)); in += static_cast<char16_t>(0xDC00 + ((u - 0x10000) & 0x3FF)); }
        else in += static_cast<char16_t>(u);
    }
    std::u16string out(in.size() * 4 + 16, u'\0');
    const int32_t n = unorm2_normalize(nfkd, reinterpret_cast<const UChar*>(in.data()), static_cast<int32_t>(in.size()),
                                       reinterpret_cast<UChar*>(out.data()), static_cast<int32_t>(out.size()), &status);
    if (U_FAILURE(status) || n < 0) return text;
    std::wstring result;
    for (int32_t i = 0; i < n; ++i) {
        const char16_t c = out[static_cast<size_t>(i)];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n) { result += static_cast<wchar_t>(0x10000 + ((c - 0xD800) << 10) + (out[static_cast<size_t>(++i)] - 0xDC00)); }
        else result += static_cast<wchar_t>(c);
    }
    return result;
}

// ---------------------------------------------------------------- ini
// Как у GetPrivateProfileString: разделы и ключи без учёта регистра, пробелы по краям срезаются,
// значение в одинаковых кавычках — без кавычек. Файл старый (cp1251 из Windows) читается, пишется уже UTF-8.
namespace {
    std::mutex g_iniMutex;

    struct IniLine { std::wstring text; };

    std::wstring TrimWs(const std::wstring& s) {
        const size_t a = s.find_first_not_of(L" \t\r");
        if (a == std::wstring::npos) return {};
        const size_t b = s.find_last_not_of(L" \t\r");
        return s.substr(a, b - a + 1);
    }

    bool SameKey(const std::wstring& a, const std::wstring& b) { return Os::Lower(a) == Os::Lower(b); }

    std::vector<std::wstring> ReadLines(const std::wstring& file) {
        std::ifstream in(Os::FsPath(file), std::ios::binary);
        std::vector<std::wstring> lines;
        if (!in) return lines;
        std::stringstream ss;
        ss << in.rdbuf();
        std::string raw = ss.str();
        if (raw.size() >= 3 && raw.compare(0, 3, "\xEF\xBB\xBF") == 0) raw.erase(0, 3);
        std::wstring text;
        if (!DecodeUtf8(raw, text)) text = Os::FromCp1251(raw);
        size_t start = 0;
        while (start <= text.size()) {
            const size_t nl = text.find(L'\n', start);
            std::wstring line = text.substr(start, nl == std::wstring::npos ? std::wstring::npos : nl - start);
            if (!line.empty() && line.back() == L'\r') line.pop_back();
            lines.push_back(std::move(line));
            if (nl == std::wstring::npos) break;
            start = nl + 1;
        }
        if (!lines.empty() && lines.back().empty()) lines.pop_back();
        return lines;
    }

    bool WriteLines(const std::wstring& file, const std::vector<std::wstring>& lines) {
        std::string out;
        for (const auto& l : lines) { out += Os::ToUtf8(l); out += '\n'; }
        const std::filesystem::path target = Os::FsPath(file);
        std::filesystem::path temp = target;
        temp += ".tmp";
        {
            std::ofstream f(temp, std::ios::binary | std::ios::trunc);
            if (!f) return false;
            f.write(out.data(), static_cast<std::streamsize>(out.size()));
            if (!f) return false;
        }
        std::error_code ec;
        std::filesystem::rename(temp, target, ec); // через временный файл: оборванная запись не портит настройки
        return !ec;
    }

    bool IsSection(const std::wstring& line, std::wstring& name) {
        const std::wstring t = TrimWs(line);
        if (t.size() < 2 || t.front() != L'[') return false;
        const size_t close = t.find(L']');
        if (close == std::wstring::npos) return false;
        name = TrimWs(t.substr(1, close - 1));
        return true;
    }

    bool SplitKey(const std::wstring& line, std::wstring& key, std::wstring& value) {
        const std::wstring t = TrimWs(line);
        if (t.empty() || t[0] == L';' || t[0] == L'#') return false;
        const size_t eq = t.find(L'=');
        if (eq == std::wstring::npos) return false;
        key = TrimWs(t.substr(0, eq));
        value = TrimWs(t.substr(eq + 1));
        if (value.size() >= 2 && (value.front() == L'"' || value.front() == L'\'') && value.back() == value.front()) value = value.substr(1, value.size() - 2);
        return !key.empty();
    }

    bool Find(const std::vector<std::wstring>& lines, const std::wstring& section, const std::wstring& key, std::wstring& value) {
        bool in = false;
        std::wstring name, k, v;
        for (const auto& line : lines) {
            if (IsSection(line, name)) { in = SameKey(name, section); continue; }
            if (in && SplitKey(line, k, v) && SameKey(k, key)) { value = v; return true; }
        }
        return false;
    }
}

std::wstring Os::IniGet(const std::wstring& file, const std::wstring& section, const std::wstring& key, const std::wstring& fallback) {
    std::lock_guard lock(g_iniMutex);
    std::wstring value;
    return Find(ReadLines(file), section, key, value) ? value : fallback;
}

int Os::IniGetInt(const std::wstring& file, const std::wstring& section, const std::wstring& key, int fallback) {
    std::lock_guard lock(g_iniMutex);
    std::wstring value;
    if (!Find(ReadLines(file), section, key, value)) return fallback;
    errno = 0;
    const long v = std::wcstol(value.c_str(), nullptr, 10);
    if (errno == ERANGE || v > INT32_MAX || v < INT32_MIN) return 0;
    return static_cast<int>(v);
}

bool Os::IniSet(const std::wstring& file, const std::wstring& section, const std::wstring& key, const std::wstring& value) {
    if (section.empty() || key.empty() || value.find_first_of(L"\r\n") != std::wstring::npos) return false;
    std::lock_guard lock(g_iniMutex);
    std::vector<std::wstring> lines = ReadLines(file);
    bool in = false, found = false;
    size_t insertAt = std::wstring::npos;
    std::wstring name, k, v;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (IsSection(lines[i], name)) {
            if (in) break;
            in = SameKey(name, section);
            if (in) insertAt = i + 1;
            continue;
        }
        if (!in) continue;
        if (SplitKey(lines[i], k, v) && SameKey(k, key)) { lines[i] = k + L"=" + value; found = true; break; }
        if (!TrimWs(lines[i]).empty()) insertAt = i + 1;
    }
    if (!found) {
        if (insertAt == std::wstring::npos) {
            lines.push_back(L"[" + section + L"]");
            lines.push_back(key + L"=" + value);
        } else {
            lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(insertAt), key + L"=" + value);
        }
    }
    return WriteLines(file, lines);
}

std::vector<std::pair<std::wstring, std::wstring>> Os::IniSection(const std::wstring& file, const std::wstring& section) {
    std::lock_guard lock(g_iniMutex);
    std::vector<std::pair<std::wstring, std::wstring>> out;
    bool in = false;
    std::wstring name, k, v;
    for (const auto& line : ReadLines(file)) {
        if (IsSection(line, name)) { in = SameKey(name, section); continue; }
        if (in && SplitKey(line, k, v)) out.emplace_back(k, v);
    }
    return out;
}

bool Os::UiIsRussian() {
    for (const wchar_t* var : { L"LC_ALL", L"LC_MESSAGES", L"LANG" }) { // порядок как у gettext
        const std::wstring v = Env(var);
        if (!v.empty()) return v.rfind(L"ru", 0) == 0;
    }
    return false;
}

std::wstring Os::Env(const wchar_t* name) {
    const char* v = std::getenv(ToUtf8(name).c_str());
    return v ? FromUtf8(v) : std::wstring();
}

std::wstring Os::ConfigBackupDirectory() {
    std::wstring base = Env(L"XDG_CONFIG_HOME");
    if (base.empty()) {
        const std::wstring home = Env(L"HOME");
        if (home.empty()) return {};
        base = home + L"/.config";
    }
    return base + L"/zaviria/backup";
}
