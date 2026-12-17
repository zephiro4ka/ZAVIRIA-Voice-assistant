#include "Downloads.h"

#include "Platform.h"
#include "../platform/Os.h"

#ifdef _WIN32
#include <shlobj.h>
#else
#include "../platform/Desktop.h"
#include <dirent.h>
#include <poll.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <mutex>
#include <thread>

#ifdef _WIN32
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace {
    struct Track {
        uint64_t id = 0;
        std::wstring path, final; // текущий файл; во что превратится временный (пусто — пока неизвестно)
        bool temp = false, shown = false, done = false;
        uint64_t bytes = 0;
        int grows = 0;
        double speed = 0;
        ULONGLONG seen = 0, lastGrow = 0, lastPoll = 0, gone = 0, doneAt = 0;
    };

    std::mutex g_mutex;
    std::vector<Track> g_tracks;
    std::vector<Downloads::Recent> g_latest;
    std::wstring g_folder;
    std::atomic<bool> g_run{ false };
    std::thread g_thread;
    uint64_t g_nextId = 1;

    std::wstring Lower(std::wstring s) { for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c)); return s; }
    bool EndsWith(const std::wstring& s, const wchar_t* tail) { const size_t n = wcslen(tail); return s.size() >= n && s.compare(s.size() - n, n, tail) == 0; }

    // Временное расширение браузера → длина хвоста (0 — не временный)
    size_t TempTail(const std::wstring& name) {
        const std::wstring l = Lower(name);
        for (const wchar_t* t : { L".crdownload", L".partial", L".part", L".opdownload", L".download", L".tmp" })
            if (EndsWith(l, t)) return wcslen(t);
        return 0;
    }
    bool Ignored(const std::wstring& name) {
        const std::wstring l = Lower(name);
        return l.empty() || l == L"desktop.ini" || l == L"thumbs.db" || l[0] == L'~' || l[0] == L'.';
    }
    std::wstring NameOf(const std::wstring& path) { const size_t s = path.find_last_of(L"\\/"); return s == std::wstring::npos ? path : path.substr(s + 1); }

    // «Unconfirmed 12345.crdownload» и «xxx.tmp» — настоящее имя ещё неизвестно
    std::wstring FinalFor(const std::wstring& path) {
        const std::wstring name = NameOf(path);
        const size_t tail = TempTail(name);
        if (!tail || EndsWith(Lower(name), L".tmp") || Lower(name).rfind(L"unconfirmed ", 0) == 0) return L"";
        return path.substr(0, path.size() - tail);
    }

#ifdef _WIN32
    bool Stat(const std::wstring& path, uint64_t& size, bool& dir, DWORD& attr) {
        WIN32_FILE_ATTRIBUTE_DATA d{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return false;
        size = (static_cast<uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
        dir = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        attr = d.dwFileAttributes;
        return true;
    }
    bool Exists(const std::wstring& path, uint64_t* size = nullptr) {
        uint64_t s = 0; bool dir = false; DWORD a = 0;
        if (!Stat(path, s, dir, a) || dir) return false;
        if (size) *size = s;
        return true;
    }
    bool Writing(const std::wstring& path) { // файл ещё держит тот, кто пишет
        const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
        CloseHandle(h);
        return false;
    }

    void RefreshLatest() {
        std::vector<Downloads::Recent> all;
        WIN32_FIND_DATAW f{};
        const HANDLE h = FindFirstFileExW((g_folder + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, 0);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (f.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
                const std::wstring name = f.cFileName;
                if (Ignored(name) || TempTail(name)) continue;
                const uint64_t created = (static_cast<uint64_t>(f.ftCreationTime.dwHighDateTime) << 32) | f.ftCreationTime.dwLowDateTime;
                const uint64_t written = (static_cast<uint64_t>(f.ftLastWriteTime.dwHighDateTime) << 32) | f.ftLastWriteTime.dwLowDateTime;
                const uint64_t size = (static_cast<uint64_t>(f.nFileSizeHigh) << 32) | f.nFileSizeLow;
                if (!size) continue; // пустые заглушки Firefox
                all.push_back({ name, g_folder + Os::kSepStr + name, size, (std::max)(created, written) });
            } while (FindNextFileW(h, &f));
            FindClose(h);
        }
        const size_t n = std::min<size_t>(5, all.size());
        std::partial_sort(all.begin(), all.begin() + n, all.end(), [](const auto& a, const auto& b) { return a.time > b.time; });
        all.resize(n);
        std::lock_guard lock(g_mutex);
        g_latest = std::move(all);
    }

#else
    constexpr DWORD FILE_ATTRIBUTE_HIDDEN = 0x2, FILE_ATTRIBUTE_SYSTEM = 0x4;
    bool Stat(const std::wstring& path, uint64_t& size, bool& dir, DWORD& attr) {
        struct stat st{};
        if (::stat(Os::ToUtf8(path).c_str(), &st) != 0) return false;
        size = static_cast<uint64_t>(st.st_size);
        dir = S_ISDIR(st.st_mode);
        attr = 0;
        return true;
    }
    bool Exists(const std::wstring& path, uint64_t* size = nullptr) {
        uint64_t s = 0; bool dir = false; DWORD a = 0;
        if (!Stat(path, s, dir, a) || dir) return false;
        if (size) *size = s;
        return true;
    }
    bool Writing(const std::wstring&) { return false; } // в Linux чужую запись не видно — готово, когда файл 3 с не растёт

    template <class F> void ForEachFile(F&& f) {
        DIR* d = ::opendir(Os::ToUtf8(g_folder).c_str());
        if (!d) return;
        while (dirent* e = ::readdir(d)) f(Os::FromUtf8(e->d_name));
        ::closedir(d);
    }

    void RefreshLatest() {
        std::vector<Downloads::Recent> all;
        ForEachFile([&](const std::wstring& name) {
            if (Ignored(name) || TempTail(name)) return;
            struct stat st{};
            if (::stat(Os::ToUtf8(g_folder + Os::kSepStr + name).c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size == 0) return;
            // время как FILETIME (сотни нс с 1601): так его ждёт островок
            const int64_t t = std::max(st.st_mtim.tv_sec, st.st_ctim.tv_sec);
            all.push_back({ name, g_folder + Os::kSepStr + name, static_cast<uint64_t>(st.st_size), static_cast<unsigned long long>(116444736000000000LL + t * 10000000LL) });
        });
        const size_t n = std::min<size_t>(5, all.size());
        std::partial_sort(all.begin(), all.begin() + n, all.end(), [](const auto& a, const auto& b) { return a.time > b.time; });
        all.resize(n);
        std::lock_guard lock(g_mutex);
        g_latest = std::move(all);
    }
#endif

    Track* Find(const std::wstring& path) {
        const std::wstring l = Lower(path);
        for (auto& t : g_tracks) if (!t.done && Lower(t.path) == l) return &t;
        return nullptr;
    }

    void Finish(Track& t, const std::wstring& path, ULONGLONG now) {
        t.path = path;
        t.final = path;
        Exists(path, &t.bytes);
        t.done = true;
        t.doneAt = now;
        t.speed = 0;
        if (t.temp) t.shown = true; // была браузерная загрузка — даже очень быструю показываем «Готово»
    }

    // Событие о файле (под замком)
    void Notice(const std::wstring& name, bool created, ULONGLONG now) {
        if (Ignored(name)) return;
        const std::wstring path = g_folder + Os::kSepStr + name;
        if (Find(path)) return;
        const bool temp = TempTail(name) != 0;
        if (!temp && !created) return; // старые файлы, которые просто сохранили ещё раз, — не загрузки
        uint64_t size = 0; bool dir = false; DWORD attr = 0;
        if (!Stat(path, size, dir, attr) || dir || (attr & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) return;
        if (!temp) // заглушка Firefox «файл.zip» рядом с «файл.zip.part» — не отдельная загрузка
            for (const auto& t : g_tracks) if (!t.done && t.temp && Lower(t.final) == Lower(path)) return;
        Track t;
        t.id = g_nextId++;
        t.path = path;
        t.final = temp ? FinalFor(path) : path;
        t.temp = temp;
        t.bytes = size;
        t.seen = t.lastGrow = t.lastPoll = now;
        t.shown = temp && !EndsWith(Lower(name), L".tmp");
        g_tracks.push_back(std::move(t));
    }

    void Renamed(const std::wstring& from, const std::wstring& to, ULONGLONG now) {
        const std::wstring oldPath = g_folder + Os::kSepStr + from, newPath = g_folder + Os::kSepStr + to;
        Track* t = Find(oldPath);
        if (!t) { Notice(to, true, now); return; }
        if (TempTail(to)) { t->path = newPath; if (const std::wstring f = FinalFor(newPath); !f.empty()) t->final = f; return; }
        if (Ignored(to)) return;
        if (t->temp) Finish(*t, newPath, now);
        else t->path = t->final = newPath;
    }

    void Poll(ULONGLONG now) {
        for (auto& t : g_tracks) {
            if (t.done) continue;
            uint64_t size = 0;
            if (Exists(t.path, &size)) {
                t.gone = 0;
                const double dt = (now - t.lastPoll) / 1000.0;
                if (size > t.bytes) {
                    if (dt > 0.05) t.speed = t.speed > 0 ? t.speed * 0.6 + 0.4 * (size - t.bytes) / dt : (size - t.bytes) / dt;
                    ++t.grows;
                    t.lastGrow = now;
                } else if (now - t.lastGrow > 2500) t.speed = 0;
                t.bytes = size;
                t.lastPoll = now;
                if (!t.temp || EndsWith(Lower(t.path), L".tmp")) {
                    if (!t.shown && t.grows >= 2) t.shown = true;                  // растёт — значит, качается
                    if (!t.temp && t.shown && now - t.lastGrow > 3000 && !Writing(t.path)) Finish(t, t.path, now);
                }
                continue;
            }
            if (!t.gone) t.gone = now;
            uint64_t fsize = 0;
            if (!t.final.empty() && Lower(t.final) != Lower(t.path) && Exists(t.final, &fsize) && fsize > 0) { Finish(t, t.final, now); continue; }
            if (now - t.gone > 2000) t.doneAt = 1; // отменили — убираем молча
        }
        std::erase_if(g_tracks, [&](const Track& t) {
            if (!t.done && t.doneAt == 1) return true;
            if (!t.done && !t.shown && now - t.seen > 6000 && !t.temp) return true; // не рос — просто новый файл
            return t.done && now - t.doneAt > 10000;
        });
    }

#ifdef _WIN32
    void Loop() {
        const HANDLE dir = CreateFileW(g_folder.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (dir == INVALID_HANDLE_VALUE) { g_run = false; return; }
        RefreshLatest();
        { // уже идущие загрузки (программа запустилась посреди скачивания)
            std::lock_guard lock(g_mutex);
            WIN32_FIND_DATAW f{};
            const HANDLE h = FindFirstFileExW((g_folder + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, 0);
            if (h != INVALID_HANDLE_VALUE) {
                do if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && TempTail(f.cFileName)) Notice(f.cFileName, false, GetTickCount64());
                while (FindNextFileW(h, &f));
                FindClose(h);
            }
        }
        alignas(DWORD) static BYTE buffer[64 * 1024];
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE;
        bool pending = false;
        std::wstring renameFrom;
        while (g_run) {
            if (!pending) {
                ResetEvent(ov.hEvent);
                if (!ReadDirectoryChangesW(dir, buffer, sizeof(buffer), FALSE, filter, nullptr, &ov, nullptr)) break;
                pending = true;
            }
            bool busy;
            { std::lock_guard lock(g_mutex); busy = !g_tracks.empty(); }
            const DWORD wait = WaitForSingleObject(ov.hEvent, busy ? 250 : 1000);
            const ULONGLONG now = GetTickCount64();
            bool changed = false;
            if (wait == WAIT_OBJECT_0) {
                DWORD got = 0;
                pending = false;
                if (GetOverlappedResult(dir, &ov, &got, FALSE)) {
                    std::lock_guard lock(g_mutex);
                    if (!got) { // событий так много, что буфер переполнился, — просто осмотримся заново
                        WIN32_FIND_DATAW f{};
                        const HANDLE h = FindFirstFileExW((g_folder + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, 0);
                        if (h != INVALID_HANDLE_VALUE) {
                            do if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && TempTail(f.cFileName)) Notice(f.cFileName, false, now);
                            while (FindNextFileW(h, &f));
                            FindClose(h);
                        }
                    }
                    for (DWORD off = 0; got;) {
                        const auto* n = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(buffer + off);
                        const std::wstring name(n->FileName, n->FileNameLength / sizeof(wchar_t));
                        switch (n->Action) {
                        case FILE_ACTION_ADDED: Notice(name, true, now); changed = true; break;
                        case FILE_ACTION_MODIFIED: Notice(name, false, now); break;
                        case FILE_ACTION_REMOVED: changed = true; break;
                        case FILE_ACTION_RENAMED_OLD_NAME: renameFrom = name; break;
                        case FILE_ACTION_RENAMED_NEW_NAME: Renamed(renameFrom, name, now); renameFrom.clear(); changed = true; break;
                        default: break;
                        }
                        if (!n->NextEntryOffset) break;
                        off += n->NextEntryOffset;
                    }
                }
            }
            {
                std::lock_guard lock(g_mutex);
                const size_t doneBefore = std::count_if(g_tracks.begin(), g_tracks.end(), [](const Track& t) { return t.done; });
                Poll(now);
                if (std::count_if(g_tracks.begin(), g_tracks.end(), [](const Track& t) { return t.done; }) != doneBefore) changed = true;
            }
            if (changed) RefreshLatest();
        }
        if (pending) { CancelIoEx(dir, &ov); DWORD got = 0; GetOverlappedResult(dir, &ov, &got, TRUE); }
        CloseHandle(ov.hEvent);
        CloseHandle(dir);
    }
#else
    void Rescan(ULONGLONG now) { ForEachFile([&](const std::wstring& name) { if (TempTail(name)) Notice(name, false, now); }); }

    void Loop() {
        const int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        if (fd < 0) { g_run = false; return; }
        if (inotify_add_watch(fd, Os::ToUtf8(g_folder).c_str(), IN_CREATE | IN_MODIFY | IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE) < 0) {
            ::close(fd);
            g_run = false;
            return;
        }
        RefreshLatest();
        { std::lock_guard lock(g_mutex); Rescan(GetTickCount64()); } // уже идущие загрузки
        alignas(inotify_event) static char buffer[64 * 1024];
        std::wstring renameFrom;
        uint32_t renameCookie = 0;
        while (g_run) {
            bool busy;
            { std::lock_guard lock(g_mutex); busy = !g_tracks.empty(); }
            pollfd p{ fd, POLLIN, 0 };
            const int ready = ::poll(&p, 1, busy ? 250 : 1000);
            const ULONGLONG now = GetTickCount64();
            bool changed = false;
            if (ready > 0) {
                const ssize_t got = ::read(fd, buffer, sizeof(buffer));
                std::lock_guard lock(g_mutex);
                for (ssize_t off = 0; got > 0 && off < got;) {
                    const auto* e = reinterpret_cast<const inotify_event*>(buffer + off);
                    off += static_cast<ssize_t>(sizeof(inotify_event) + e->len);
                    if (e->mask & IN_Q_OVERFLOW) { Rescan(now); changed = true; continue; }
                    if (!e->len || (e->mask & IN_ISDIR)) continue;
                    const std::wstring name = Os::FromUtf8(e->name);
                    if (e->mask & IN_CREATE) { Notice(name, true, now); changed = true; }
                    else if (e->mask & (IN_MODIFY | IN_CLOSE_WRITE)) Notice(name, false, now);
                    else if (e->mask & IN_DELETE) changed = true;
                    else if (e->mask & IN_MOVED_FROM) { renameFrom = name; renameCookie = e->cookie; }
                    else if (e->mask & IN_MOVED_TO) {
                        if (!renameFrom.empty() && e->cookie == renameCookie) Renamed(renameFrom, name, now);
                        else Notice(name, true, now); // перенесли откуда-то ещё
                        renameFrom.clear();
                        changed = true;
                    }
                }
            }
            {
                std::lock_guard lock(g_mutex);
                const size_t doneBefore = std::count_if(g_tracks.begin(), g_tracks.end(), [](const Track& t) { return t.done; });
                Poll(now);
                if (std::count_if(g_tracks.begin(), g_tracks.end(), [](const Track& t) { return t.done; }) != doneBefore) changed = true;
            }
            if (changed) RefreshLatest();
        }
        ::close(fd);
    }
#endif
}

void Downloads::Start(const std::wstring& folder) {
    if (g_run.exchange(true)) return;
    g_folder = folder;
    if (g_folder.empty()) {
#ifdef _WIN32
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p))) g_folder = p;
        CoTaskMemFree(p);
#else
        g_folder = Desktop::KnownFolder(Desktop::Folder::Downloads);
#endif
    }
    while (!g_folder.empty() && (g_folder.back() == L'\\' || g_folder.back() == L'/')) g_folder.pop_back();
    if (g_folder.empty()) { g_run = false; return; }
    g_thread = std::thread(Loop);
}

void Downloads::Stop() {
    if (!g_run.exchange(false)) return;
    if (g_thread.joinable()) g_thread.join();
}

std::vector<Downloads::Item> Downloads::Active() {
    std::vector<Item> out;
    std::lock_guard lock(g_mutex);
    for (const auto& t : g_tracks) {
        if (!t.shown) continue;
        Item i;
        i.id = t.id;
        i.path = t.done ? t.path : (t.final.empty() ? t.path : t.final);
        i.name = t.final.empty() ? L"" : NameOf(t.final); // пусто — имя ещё не известно («Unconfirmed…», «.tmp»)
        i.bytes = t.bytes;
        i.speed = t.speed;
        i.done = t.done;
        i.doneAt = t.doneAt;
        out.push_back(std::move(i));
    }
    return out;
}

std::vector<Downloads::Recent> Downloads::Latest() { std::lock_guard lock(g_mutex); return g_latest; }
std::wstring Downloads::Folder() { return g_folder; }
