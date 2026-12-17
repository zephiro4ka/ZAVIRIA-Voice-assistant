#include "../Os.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdlib>

std::wstring Os::FromCp1251(const std::string& text) {
    if (text.empty()) return {};
    std::wstring wide(text.size(), L'\0');
    wide.resize(MultiByteToWideChar(1251, 0, text.data(), static_cast<int>(text.size()), wide.data(), static_cast<int>(wide.size())));
    return wide;
}

std::wstring Os::FromUtf8(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring wide(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), size);
    return wide;
}

std::string Os::ToUtf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), size, nullptr, nullptr);
    return utf8;
}

std::wstring Os::ExecutablePath() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) return {};
        if (length < path.size()) { path.resize(length); return path; }
        if (path.size() >= 32768) return {};
        path.resize(path.size() * 2);
    }
}

uint64_t Os::TickMs() { return GetTickCount64(); }
void Os::SleepMs(unsigned ms) { Sleep(ms); }

std::filesystem::path Os::FsPath(const std::wstring& path) { return std::filesystem::path(path); }
std::wstring Os::FromFsPath(const std::filesystem::path& path) { return path.wstring(); }

namespace {
    std::wstring MapCase(std::wstring text, DWORD flag) {
        if (text.empty()) return text;
        const int size = LCMapStringEx(L"ru-RU", flag, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr, 0);
        if (size <= 0) return text;
        std::wstring out(size, L'\0');
        if (LCMapStringEx(L"ru-RU", flag, text.c_str(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr, 0) <= 0) return text;
        return out;
    }
}

std::wstring Os::Lower(std::wstring text) { return MapCase(std::move(text), LCMAP_LOWERCASE); }
std::wstring Os::Upper(std::wstring text) { return MapCase(std::move(text), LCMAP_UPPERCASE); }
bool Os::IsLetter(wchar_t ch) { return IsCharAlphaW(ch) != FALSE; }
bool Os::IsLetterOrDigit(wchar_t ch) { return IsCharAlphaNumericW(ch) != FALSE; }
std::wstring Os::DecomposeKD(const std::wstring& text) {
    if (text.empty()) return text;
    const int n = NormalizeString(NormalizationKD, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (n <= 0) return text;
    std::wstring d(static_cast<size_t>(n), L'\0');
    const int m = NormalizeString(NormalizationKD, text.c_str(), static_cast<int>(text.size()), d.data(), n);
    if (m <= 0) return text;
    d.resize(static_cast<size_t>(m));
    return d;
}

std::wstring Os::IniGet(const std::wstring& file, const std::wstring& section, const std::wstring& key, const std::wstring& fallback) {
    std::wstring buffer(4096, L'\0'); // свой промт бывает длинным
    for (;;) {
        const DWORD n = GetPrivateProfileStringW(section.c_str(), key.c_str(), fallback.c_str(), buffer.data(), static_cast<DWORD>(buffer.size()), file.c_str());
        if (n + 1 < buffer.size() || buffer.size() >= 1u << 20) { buffer.resize(n); return buffer; }
        buffer.resize(buffer.size() * 2);
    }
}

int Os::IniGetInt(const std::wstring& file, const std::wstring& section, const std::wstring& key, int fallback) {
    return static_cast<int>(GetPrivateProfileIntW(section.c_str(), key.c_str(), fallback, file.c_str()));
}

bool Os::IniSet(const std::wstring& file, const std::wstring& section, const std::wstring& key, const std::wstring& value) {
    return WritePrivateProfileStringW(section.c_str(), key.c_str(), value.c_str(), file.c_str()) != FALSE;
}

std::vector<std::pair<std::wstring, std::wstring>> Os::IniSection(const std::wstring& file, const std::wstring& section) {
    std::wstring buffer(8192, L'\0');
    for (;;) {
        const DWORD n = GetPrivateProfileSectionW(section.c_str(), buffer.data(), static_cast<DWORD>(buffer.size()), file.c_str());
        if (n + 2 < buffer.size() || buffer.size() >= 1u << 20) break;
        buffer.resize(buffer.size() * 2);
    }
    std::vector<std::pair<std::wstring, std::wstring>> out;
    for (const wchar_t* entry = buffer.c_str(); *entry; entry += wcslen(entry) + 1) { // «ключ=значение\0ключ=значение\0\0»
        const std::wstring line = entry;
        const size_t eq = line.find(L'=');
        if (eq != std::wstring::npos) out.emplace_back(line.substr(0, eq), line.substr(eq + 1));
    }
    return out;
}

bool Os::UiIsRussian() { return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN; }

std::wstring Os::Env(const wchar_t* name) {
    const wchar_t* v = _wgetenv(name);
    return v ? std::wstring(v) : std::wstring();
}

std::wstring Os::ConfigBackupDirectory() {
    const std::wstring roaming = Env(L"APPDATA");
    return roaming.empty() ? std::wstring() : roaming + L"\\ZAVIRIA\\backup";
}
