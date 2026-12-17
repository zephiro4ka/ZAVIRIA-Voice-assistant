#include "../Desktop.h"
#include "../Os.h"

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <fstream>
#include <thread>
#include <vector>

extern char** environ;

namespace {
    // запустить программу из PATH и не ждать; зомби собирает отдельный поток
    bool SpawnDetached(std::vector<std::string> args) {
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        argv.push_back(nullptr);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
        pid_t pid = 0;
        const int error = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&actions);
        if (error != 0) return false;
        std::thread([pid] { waitpid(pid, nullptr, 0); }).detach();
        return true;
    }

    // ~/.config/user-dirs.dirs: XDG_PICTURES_DIR="$HOME/Изображения"
    std::wstring UserDir(const char* key) {
        const std::wstring home = Os::Env(L"HOME");
        std::wstring config = Os::Env(L"XDG_CONFIG_HOME");
        if (config.empty()) config = home + L"/.config";
        std::ifstream in(Os::FsPath(config + L"/user-dirs.dirs"));
        std::string line;
        const std::string prefix = std::string(key) + "=";
        while (std::getline(in, line)) {
            if (line.rfind(prefix, 0) != 0) continue;
            std::string value = line.substr(prefix.size());
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
            if (value.rfind("$HOME", 0) == 0) return home + Os::FromUtf8(value.substr(5));
            if (!value.empty() && value[0] == '/') return Os::FromUtf8(value);
        }
        return {};
    }
}

bool Desktop::Run(const std::vector<std::string>& args) {
    if (args.empty() || args[0].empty()) return false;
    return SpawnDetached(args);
}

bool Desktop::Open(const std::wstring& target) {
    if (target.empty()) return false;
    return SpawnDetached({ "xdg-open", Os::ToUtf8(target) });
}

void Desktop::Notify(const std::string& title, const std::string& text) {
    SpawnDetached({ "notify-send", "--app-name=ZAVIRIA", "--icon=zaviria", title, text.empty() ? std::string(" ") : text });
}

bool Desktop::NudgeCursor() {
    // Wayland не даёт двигать курсор программам; работает через ydotool (нужен запущенный ydotoold)
    if (!SpawnDetached({ "ydotool", "mousemove", "-x", "40", "-y", "0" })) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(180));
    return SpawnDetached({ "ydotool", "mousemove", "-x", "-40", "-y", "0" });
}

bool Desktop::GracefulShutdown() {
    // Plasma сама закрывает сеанс: программы с несохранёнными данными покажут вопрос и остановят выключение
    return SpawnDetached({ "qdbus6", "org.kde.Shutdown", "/Shutdown", "logoutAndShutdown" }) ||
           SpawnDetached({ "qdbus", "org.kde.Shutdown", "/Shutdown", "logoutAndShutdown" });
}

std::wstring Desktop::KnownFolder(Folder folder) {
    const std::wstring home = Os::Env(L"HOME");
    std::wstring dir;
    switch (folder) {
    case Folder::Home: return home;
    case Folder::Desktop: dir = UserDir("XDG_DESKTOP_DIR"); if (dir.empty()) dir = home + L"/Desktop"; break;
    case Folder::Documents: dir = UserDir("XDG_DOCUMENTS_DIR"); if (dir.empty()) dir = home + L"/Documents"; break;
    case Folder::Downloads: dir = UserDir("XDG_DOWNLOAD_DIR"); if (dir.empty()) dir = home + L"/Downloads"; break;
    case Folder::Music: dir = UserDir("XDG_MUSIC_DIR"); if (dir.empty()) dir = home + L"/Music"; break;
    case Folder::Pictures: dir = UserDir("XDG_PICTURES_DIR"); if (dir.empty()) dir = home + L"/Pictures"; break;
    case Folder::Videos: dir = UserDir("XDG_VIDEOS_DIR"); if (dir.empty()) dir = home + L"/Videos"; break;
    }
    return dir;
}
