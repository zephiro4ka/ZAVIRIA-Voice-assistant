#pragma once
// Linux: заменители функций MSVC, чтобы общий код собирался без #ifdef на каждом шаге.
#ifndef _WIN32

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <string>
#include <strings.h>

#include "Os.h"

template <size_t N, class... A> inline int sprintf_s(char (&buf)[N], const char* fmt, A... args) { return std::snprintf(buf, N, fmt, args...); }
// внимание: в glibc %s в широком формате — узкая строка; широкую писать %ls (так работает и в MSVC)
template <size_t N, class... A> inline int swprintf_s(wchar_t (&buf)[N], const wchar_t* fmt, A... args) { return std::swprintf(buf, N, fmt, args...); }
inline int _stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
inline int _wcsicmp(const wchar_t* a, const wchar_t* b) { return Os::Lower(a).compare(Os::Lower(b)); }
inline int localtime_s(std::tm* out, const std::time_t* t) { return localtime_r(t, out) ? 0 : 1; }
inline int gmtime_s(std::tm* out, const std::time_t* t) { return gmtime_r(t, out) ? 0 : 1; }
inline FILE* _wfopen(const wchar_t* path, const wchar_t* mode) { return std::fopen(Os::ToUtf8(path).c_str(), Os::ToUtf8(mode).c_str()); }

#endif
