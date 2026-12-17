// Linux: встроенного антивируса нет — проверять нечем (как в Windows с выключенным Защитником).
// Корзина — по спецификации freedesktop: файл в ~/.local/share/Trash/files, рядом .trashinfo (Dolphin видит и умеет вернуть).
#include "FileGuard.h"

#include "../Os.h"

#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {
    std::string Home() {
        const char* h = std::getenv("HOME");
        return h ? h : "";
    }
    std::string TrashDir() {
        if (const char* d = std::getenv("XDG_DATA_HOME"); d && *d) return std::string(d) + "/Trash";
        return Home() + "/.local/share/Trash";
    }
    // путь в .trashinfo — с %XX для всего, кроме безопасных символов
    std::string Escape(const std::string& path) {
        static const char* kHex = "0123456789ABCDEF";
        std::string out;
        for (unsigned char c : path) {
            if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~') out += static_cast<char>(c);
            else { out += '%'; out += kHex[c >> 4]; out += kHex[c & 15]; }
        }
        return out;
    }
}

void FileGuard::Check(const std::wstring&) {}
FileGuard::Verdict FileGuard::State(const std::wstring&) { return Verdict::None; }
void FileGuard::Stop() {}

bool FileGuard::Recycle(const std::wstring& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path from = fs::absolute(Os::FsPath(path), ec);
    if (ec || !fs::exists(fs::symlink_status(from, ec))) return false;
    const std::string trash = TrashDir();
    fs::create_directories(trash + "/files", ec);
    fs::create_directories(trash + "/info", ec);
    const std::string name = from.filename().string();
    if (name.empty()) return false;
    // свободное имя: «файл», «файл.2», «файл.3»…
    std::string base = name;
    for (int i = 2; fs::exists(trash + "/info/" + base + ".trashinfo", ec) || fs::exists(fs::symlink_status(trash + "/files/" + base, ec)); ++i)
        base = name + "." + std::to_string(i);
    const std::string info = trash + "/info/" + base + ".trashinfo";
    // info создаём первым и только если его ещё нет (O_EXCL), как велит спецификация
    FILE* f = std::fopen(info.c_str(), "wx");
    if (!f) return false;
    char when[32] = {};
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    std::strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%S", &tm);
    std::fprintf(f, "[Trash Info]\nPath=%s\nDeletionDate=%s\n", Escape(from.string()).c_str(), when);
    std::fclose(f);
    if (::rename(from.c_str(), (trash + "/files/" + base).c_str()) != 0) { // другой диск — в домашнюю корзину не перенести
        ::unlink(info.c_str());
        return false;
    }
    return true;
}
