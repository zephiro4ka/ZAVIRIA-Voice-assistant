#pragma once
// Linux: заменители функций MSVC, чтобы общий код собирался без #ifdef на каждом шаге.
#ifndef _WIN32

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <cwchar>
#include <string>
#include <strings.h>
#include <unistd.h>

#include "Os.h"

template <size_t N, class... A> inline int sprintf_s(char (&buf)[N], const char* fmt, A... args) { return std::snprintf(buf, N, fmt, args...); }
// внимание: в glibc %s в широком формате — узкая строка; широкую писать %ls (так работает и в MSVC)
template <size_t N, class... A> inline int swprintf_s(wchar_t (&buf)[N], const wchar_t* fmt, A... args) { return std::swprintf(buf, N, fmt, args...); }
inline int _stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
inline int _wcsicmp(const wchar_t* a, const wchar_t* b) { return Os::Lower(a).compare(Os::Lower(b)); }
inline int localtime_s(std::tm* out, const std::time_t* t) { return localtime_r(t, out) ? 0 : 1; }
inline int gmtime_s(std::tm* out, const std::time_t* t) { return gmtime_r(t, out) ? 0 : 1; }
inline FILE* _wfopen(const wchar_t* path, const wchar_t* mode) { return std::fopen(Os::ToUtf8(path).c_str(), Os::ToUtf8(mode).c_str()); }

// простые функции Win32, которые общий код зовёт десятки раз
#include <cstdint>
#include <cwctype>
#include <cstdlib>
#ifndef MAX_PATH
#define MAX_PATH 260
#endif
inline void Sleep(unsigned ms) { Os::SleepMs(ms); }
inline uint64_t GetTickCount64() { return Os::TickMs(); }
inline uint32_t GetTickCount() { return static_cast<uint32_t>(Os::TickMs()); }
inline uint32_t GetCurrentProcessId() { return static_cast<uint32_t>(getpid()); }
inline int _wtoi(const wchar_t* s) { return static_cast<int>(std::wcstol(s, nullptr, 10)); }
inline double _wtof(const wchar_t* s) { return std::wcstod(s, nullptr); }
inline bool IsCharAlphaW(wchar_t c) { return Os::IsLetter(c); }
inline bool IsCharAlphaNumericW(wchar_t c) { return Os::IsLetterOrDigit(c); }
inline bool IsCharUpperW(wchar_t c) { return Os::IsLetter(c) && Os::Lower(std::wstring(1, c))[0] != c; }
inline unsigned CharLowerBuffW(wchar_t* text, unsigned size) { const std::wstring low = Os::Lower(std::wstring(text, size)); std::wmemcpy(text, low.data(), size); return size; }
inline unsigned CharUpperBuffW(wchar_t* text, unsigned size) { const std::wstring up = Os::Upper(std::wstring(text, size)); std::wmemcpy(text, up.data(), size); return size; }
// типы Win32 в общих заголовках (Browser, Input, Sidecar…): в Linux — обычные числа и указатели
using BYTE = uint8_t;
using WORD = uint16_t;
using DWORD = uint32_t;
using UINT = unsigned int;
using BOOL = int;
using LONGLONG = int64_t;
using ULONGLONG = uint64_t;
using HWND = void*;
using HANDLE = void*;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

// коды клавиш Windows (VK_*): общий код описывает ими сочетания, Input в Linux переводит их в коды evdev
enum : WORD {
    VK_LBUTTON = 0x01, VK_RBUTTON = 0x02, VK_BACK = 0x08, VK_TAB = 0x09, VK_RETURN = 0x0D, VK_SHIFT = 0x10, VK_CONTROL = 0x11, VK_MENU = 0x12,
    VK_CAPITAL = 0x14, VK_ESCAPE = 0x1B, VK_SPACE = 0x20, VK_PRIOR = 0x21, VK_NEXT = 0x22, VK_END = 0x23, VK_HOME = 0x24,
    VK_LEFT = 0x25, VK_UP = 0x26, VK_RIGHT = 0x27, VK_DOWN = 0x28, VK_SNAPSHOT = 0x2C, VK_INSERT = 0x2D, VK_DELETE = 0x2E,
    VK_LWIN = 0x5B, VK_RWIN = 0x5C, VK_APPS = 0x5D, VK_F1 = 0x70, VK_F5 = 0x74, VK_F11 = 0x7A,
    VK_LSHIFT = 0xA0, VK_RSHIFT = 0xA1, VK_LCONTROL = 0xA2, VK_RCONTROL = 0xA3, VK_LMENU = 0xA4, VK_RMENU = 0xA5,
    VK_VOLUME_MUTE = 0xAD, VK_VOLUME_DOWN = 0xAE, VK_VOLUME_UP = 0xAF, VK_MEDIA_NEXT_TRACK = 0xB0, VK_MEDIA_PREV_TRACK = 0xB1, VK_MEDIA_PLAY_PAUSE = 0xB3,
    VK_OEM_1 = 0xBA, VK_OEM_PLUS = 0xBB, VK_OEM_COMMA = 0xBC, VK_OEM_MINUS = 0xBD, VK_OEM_PERIOD = 0xBE, VK_OEM_2 = 0xBF, VK_OEM_3 = 0xC0,
    VK_OEM_4 = 0xDB, VK_OEM_5 = 0xDC, VK_OEM_6 = 0xDD, VK_OEM_7 = 0xDE,
};

// атрибуты файла: есть ли и папка ли (так общий код проверяет файлы)
#include <sys/stat.h>
#define INVALID_FILE_ATTRIBUTES (static_cast<DWORD>(-1))
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define FILE_ATTRIBUTE_NORMAL 0x80u
inline DWORD GetFileAttributesW(const wchar_t* path) {
    struct stat st{};
    if (::stat(Os::ToUtf8(path).c_str(), &st) != 0) return INVALID_FILE_ATTRIBUTES;
    return S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
}

// время в виде Win32: SYSTEMTIME и FILETIME (сотни наносекунд с 1601 года, UTC)
struct SYSTEMTIME { uint16_t wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };
struct FILETIME { DWORD dwLowDateTime, dwHighDateTime; };
namespace CompatTime {
    constexpr int64_t kEpoch = 116444736000000000LL; // 1970 в единицах FILETIME
    inline int64_t Ticks(const FILETIME& f) { return static_cast<int64_t>((static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime); }
    inline FILETIME Make(int64_t t) { return { static_cast<DWORD>(static_cast<uint64_t>(t)), static_cast<DWORD>(static_cast<uint64_t>(t) >> 32) }; }
    inline SYSTEMTIME FromTm(const std::tm& tm, int ms) {
        return { static_cast<uint16_t>(tm.tm_year + 1900), static_cast<uint16_t>(tm.tm_mon + 1), static_cast<uint16_t>(tm.tm_wday), static_cast<uint16_t>(tm.tm_mday),
                 static_cast<uint16_t>(tm.tm_hour), static_cast<uint16_t>(tm.tm_min), static_cast<uint16_t>(tm.tm_sec), static_cast<uint16_t>(ms) };
    }
    inline timespec Now() { timespec ts{}; clock_gettime(CLOCK_REALTIME, &ts); return ts; }
}
inline void GetLocalTime(SYSTEMTIME* out) {
    const timespec ts = CompatTime::Now();
    std::tm tm{};
    localtime_r(&ts.tv_sec, &tm);
    *out = CompatTime::FromTm(tm, static_cast<int>(ts.tv_nsec / 1000000));
}
inline void GetSystemTime(SYSTEMTIME* out) {
    const timespec ts = CompatTime::Now();
    std::tm tm{};
    gmtime_r(&ts.tv_sec, &tm);
    *out = CompatTime::FromTm(tm, static_cast<int>(ts.tv_nsec / 1000000));
}
inline void GetSystemTimeAsFileTime(FILETIME* out) {
    const timespec ts = CompatTime::Now();
    *out = CompatTime::Make(CompatTime::kEpoch + static_cast<int64_t>(ts.tv_sec) * 10000000 + ts.tv_nsec / 100);
}
inline BOOL FileTimeToSystemTime(const FILETIME* in, SYSTEMTIME* out) { // без часового пояса, как в Windows
    const int64_t t = CompatTime::Ticks(*in) - CompatTime::kEpoch;
    const std::time_t sec = static_cast<std::time_t>(t / 10000000);
    std::tm tm{};
    if (!gmtime_r(&sec, &tm)) return FALSE;
    *out = CompatTime::FromTm(tm, static_cast<int>((t % 10000000) / 10000));
    return TRUE;
}
inline BOOL SystemTimeToFileTime(const SYSTEMTIME* in, FILETIME* out) {
    std::tm tm{};
    tm.tm_year = in->wYear - 1900; tm.tm_mon = in->wMonth - 1; tm.tm_mday = in->wDay;
    tm.tm_hour = in->wHour; tm.tm_min = in->wMinute; tm.tm_sec = in->wSecond;
    const std::time_t sec = timegm(&tm);
    *out = CompatTime::Make(CompatTime::kEpoch + static_cast<int64_t>(sec) * 10000000 + static_cast<int64_t>(in->wMilliseconds) * 10000);
    return TRUE;
}
inline BOOL FileTimeToLocalFileTime(const FILETIME* in, FILETIME* out) {
    const int64_t t = CompatTime::Ticks(*in);
    const std::time_t sec = static_cast<std::time_t>((t - CompatTime::kEpoch) / 10000000);
    std::tm tm{};
    localtime_r(&sec, &tm);
    *out = CompatTime::Make(t + static_cast<int64_t>(tm.tm_gmtoff) * 10000000);
    return TRUE;
}
// дата по шаблону Windows: d, dd, M, MM, MMM, MMMM, yy, yyyy; локаль — «ru-RU» или английская
inline int GetDateFormatEx(const wchar_t* locale, DWORD, const SYSTEMTIME* st, const wchar_t* format, wchar_t* out, int size, const wchar_t*) {
    static const wchar_t* const kRuShort[] = { L"янв.", L"февр.", L"мар.", L"апр.", L"мая", L"июн.", L"июл.", L"авг.", L"сент.", L"окт.", L"нояб.", L"дек." };
    static const wchar_t* const kRuLong[] = { L"января", L"февраля", L"марта", L"апреля", L"мая", L"июня", L"июля", L"августа", L"сентября", L"октября", L"ноября", L"декабря" };
    static const wchar_t* const kEnShort[] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };
    static const wchar_t* const kEnLong[] = { L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December" };
    const bool ru = locale && std::wcsncmp(locale, L"ru", 2) == 0;
    const int m = std::clamp<int>(st->wMonth, 1, 12) - 1;
    std::wstring r;
    for (const wchar_t* f = format ? format : L"dd.MM.yyyy"; *f;) {
        size_t n = 1;
        while (f[n] == f[0]) ++n;
        if (f[0] == L'd') r += n >= 2 && st->wDay < 10 ? L"0" + std::to_wstring(st->wDay) : std::to_wstring(st->wDay);
        else if (f[0] == L'M') r += n >= 4 ? (ru ? kRuLong : kEnLong)[m] : n == 3 ? (ru ? kRuShort : kEnShort)[m] : (n == 2 && m < 9 ? L"0" : L"") + std::to_wstring(m + 1);
        else if (f[0] == L'y') r += n >= 4 ? std::to_wstring(st->wYear) : std::to_wstring(st->wYear % 100);
        else r.append(n, f[0]);
        f += n;
    }
    if (!out || size <= 0) return static_cast<int>(r.size()) + 1;
    const size_t k = std::min(r.size(), static_cast<size_t>(size - 1));
    std::wmemcpy(out, r.data(), k);
    out[k] = 0;
    return static_cast<int>(k) + 1;
}

#ifndef _TRUNCATE
#define _TRUNCATE (static_cast<size_t>(-1))
#endif
// как MSVC: строка всегда с нулём на конце; _TRUNCATE — обрезать по размеру буфера
template <size_t N> inline int wcsncpy_s(wchar_t (&dst)[N], const wchar_t* src, size_t count) {
    const size_t n = std::min(count == _TRUNCATE ? N - 1 : count, N - 1);
    size_t i = 0;
    for (; i < n && src[i]; ++i) dst[i] = src[i];
    dst[i] = 0;
    return 0;
}
template <size_t N> inline int strncpy_s(char (&dst)[N], const char* src, size_t count) {
    const size_t n = std::min(count == _TRUNCATE ? N - 1 : count, N - 1);
    size_t i = 0;
    for (; i < n && src[i]; ++i) dst[i] = src[i];
    dst[i] = 0;
    return 0;
}

#endif
