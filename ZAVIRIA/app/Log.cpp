#include "Log.h"

#include "Platform.h"
#include "TextUtils.h"

#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <mutex>

namespace {
    std::mutex g_mutex;
    constexpr std::uintmax_t kMaxSize = 1024 * 1024; // больше мегабайта — начинаем заново
}

void Log::Write(const std::string& line) {
    std::lock_guard lock(g_mutex);
    const std::filesystem::path path = Os::FsPath(Text::LogFile(L"zaviria.log"));
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    if (!ec && size > kMaxSize) std::filesystem::remove(path, ec);

    const std::time_t now = std::time(nullptr);
    std::tm t{};
    localtime_s(&t, &now);
    char stamp[32];
    std::snprintf(stamp, sizeof(stamp), "[%02d.%02d %02d:%02d:%02d] ", t.tm_mday, t.tm_mon + 1, t.tm_hour, t.tm_min, t.tm_sec);
#ifdef _WIN32
    const char* eol = "\r\n";
#else
    const char* eol = "\n";
#endif
    const std::string text = stamp + line + eol;
    std::ofstream file(path, std::ios::binary | std::ios::app);
    if (file) file.write(text.data(), static_cast<std::streamsize>(text.size()));
}
