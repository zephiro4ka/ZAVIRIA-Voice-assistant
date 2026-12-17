// Linux: диспетчер процессов из /proc, очистка памяти — через cgroup v2 (memory.reclaim) своих программ, без root.
// Windows-версия — app/ProcessMonitor.cpp. Видеокарта по процессам и «Контроль памяти» в Linux пока не считаются.
#include "ProcessMonitor.h"

#include "Log.h"
#include "Settings.h"

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {
    std::mutex g_mutex;
    ProcessMonitor::Snapshot g_snapshot;
    std::atomic<bool> g_active{ false };
    std::unordered_map<uint32_t, uint64_t> g_lastCpu; // pid → тики ЦП прошлого замера
    std::unordered_map<uint32_t, uint64_t> g_lastIo;  // pid → байт чтения+записи прошлого замера
    std::chrono::steady_clock::time_point g_lastTime;
    bool g_hasLast = false;

    // файлы /proc и /sys показывают размер 0 — читаем до конца кусками
    bool ReadAll(const std::string& path, std::string& out, size_t limit = 1 << 20) {
        out.clear();
        const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return false;
        char buf[4096];
        for (;;) {
            const ssize_t n = read(fd, buf, sizeof(buf));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            out.append(buf, static_cast<size_t>(n));
            if (out.size() >= limit) break;
        }
        close(fd);
        return true;
    }

    // «Key:   123 kB» → байт; нет строки — 0. Текст должен начинаться с \n
    uint64_t KbField(const std::string& text, const char* key) {
        const std::string k = std::string("\n") + key + ":";
        const size_t at = text.find(k);
        return at == std::string::npos ? 0 : std::strtoull(text.c_str() + at + k.size(), nullptr, 10) * 1024;
    }

    // «key 123» (memory.stat) → число
    uint64_t StatField(const std::string& text, const char* key) {
        const std::string k = std::string(key) + " ";
        for (size_t at = 0; at < text.size();) {
            if (text.compare(at, k.size(), k) == 0) return std::strtoull(text.c_str() + at + k.size(), nullptr, 10);
            const size_t nl = text.find('\n', at);
            if (nl == std::string::npos) break;
            at = nl + 1;
        }
        return 0;
    }

    std::string Base(std::string path) {
        const size_t slash = path.find_last_of('/');
        return slash == std::string::npos ? path : path.substr(slash + 1);
    }

    std::string Lower(std::string s) {
        for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return s;
    }

    // понятное имя: comm ядро обрезает до 15 букв, поэтому берём имя файла программы, если оно с comm совпадает
    std::string ProcessName(const std::string& dir, const std::string& comm) {
        std::string candidate;
        char link[4096];
        const ssize_t n = readlink((dir + "/exe").c_str(), link, sizeof(link) - 1);
        if (n > 0) { // только свои процессы, у чужих — нет доступа
            candidate.assign(link, static_cast<size_t>(n));
            if (const size_t del = candidate.find(" (deleted)"); del != std::string::npos) candidate.erase(del);
            candidate = Base(candidate);
        } else {
            std::string cmd;
            if (ReadAll(dir + "/cmdline", cmd, 4096) && !cmd.empty()) {
                cmd = cmd.c_str(); // до первого \0 — argv[0]
                if (!cmd.empty() && cmd[0] == '/') if (const size_t sp = cmd.find(' '); sp != std::string::npos) cmd.erase(sp); // Chrome склеивает аргументы через пробел
                candidate = Base(cmd);
            }
        }
        if (!candidate.empty() && !comm.empty() && candidate.compare(0, comm.size(), comm) == 0) return candidate;
        return comm.empty() ? candidate : comm;
    }

    // где живёт процесс: программы, запущенные из меню/панели, — app-*.scope/service, фоновые службы — *.service
    ProcessMonitor::Kind KindByCgroup(const std::string& dir) {
        std::string text;
        if (!ReadAll(dir + "/cgroup", text, 4096)) return ProcessMonitor::Kind::App;
        const size_t at = text.find("0::");
        std::string path = at == std::string::npos ? text : text.substr(at + 3);
        if (const size_t nl = path.find('\n'); nl != std::string::npos) path.erase(nl);
        if (path.find("/user@") == std::string::npos) return ProcessMonitor::Kind::Service; // вход в систему (session-N.scope) и т.п.
        if (path.find("/session.slice") != std::string::npos || path.find("/background.slice") != std::string::npos ||
            path.find("/init.scope") != std::string::npos)
            return ProcessMonitor::Kind::Service;
        if (const size_t app = path.find("/app.slice/"); app != std::string::npos) {
            const std::string unit = path.substr(app + 11, path.find('/', app + 11) - (app + 11));
            if (unit.rfind("app-", 0) != 0) return ProcessMonitor::Kind::Service; // pipewire.service, порталы и т.п.
        }
        return ProcessMonitor::Kind::App;
    }

    struct MemInfo { uint64_t total = 0, available = 0, free = 0, cached = 0, buffers = 0, shmem = 0, swapTotal = 0, zswap = 0,
                     sReclaimable = 0, sUnreclaim = 0, kernelStack = 0, pageTables = 0, dirty = 0, writeback = 0; };
    MemInfo ReadMemInfo() {
        MemInfo m;
        std::string t;
        if (!ReadAll("/proc/meminfo", t)) return m;
        t.insert(t.begin(), '\n');
        m.total = KbField(t, "MemTotal");
        m.available = KbField(t, "MemAvailable");
        m.free = KbField(t, "MemFree");
        m.cached = KbField(t, "Cached");
        m.buffers = KbField(t, "Buffers");
        m.shmem = KbField(t, "Shmem");
        m.swapTotal = KbField(t, "SwapTotal");
        m.zswap = KbField(t, "Zswap");
        m.sReclaimable = KbField(t, "SReclaimable");
        m.sUnreclaim = KbField(t, "SUnreclaim");
        m.kernelStack = KbField(t, "KernelStack");
        m.pageTables = KbField(t, "PageTables");
        m.dirty = KbField(t, "Dirty");
        m.writeback = KbField(t, "Writeback");
        return m;
    }

    void Collect() {
        using namespace ProcessMonitor;
        static std::mutex s_collecting; // замер может прийти из фона, после очистки и при открытии вкладки — по очереди
        std::lock_guard collecting(s_collecting);

        const auto now = std::chrono::steady_clock::now();
        const double seconds = g_hasLast ? std::chrono::duration<double>(now - g_lastTime).count() : 0.0;
        static const long ticks = std::max(1L, sysconf(_SC_CLK_TCK));
        static const long cpus = std::max(1L, sysconf(_SC_NPROCESSORS_ONLN));
        const uint32_t self = static_cast<uint32_t>(getpid());
        const uid_t me = getuid();
        const std::string assistant = Config::Get().assistant;

        std::map<std::string, Group> groups; // ключ — имя программы в нижнем регистре
        std::unordered_map<uint32_t, uint64_t> cpuNow, ioNow;
        Breakdown mem;
        int count = 0;

        DIR* proc = opendir("/proc");
        if (!proc) return;
        std::string stat, status, io;
        while (const dirent* entry = readdir(proc)) {
            char* end = nullptr;
            const unsigned long pidLong = std::strtoul(entry->d_name, &end, 10);
            if (!end || *end || pidLong == 0) continue;
            const uint32_t pid = static_cast<uint32_t>(pidLong);
            const std::string dir = std::string("/proc/") + entry->d_name;
            if (!ReadAll(dir + "/stat", stat, 4096)) continue; // процесс уже завершился
            const size_t lp = stat.find('('), rp = stat.rfind(')');
            if (lp == std::string::npos || rp == std::string::npos || rp < lp || rp + 2 >= stat.size()) continue;
            const std::string comm = stat.substr(lp + 1, rp - lp - 1);
            // после «)»: 0 state, 1 ppid, … 6 flags, … 11 utime, 12 stime
            std::vector<unsigned long long> f;
            f.reserve(14);
            for (const char* p = stat.c_str() + rp + 2; *p && f.size() < 14;) {
                if (f.empty()) { ++p; f.push_back(0); continue; } // state — буква
                while (*p == ' ') ++p;
                char* next = nullptr;
                f.push_back(std::strtoull(p, &next, 10));
                if (next == p) break;
                p = next;
            }
            if (f.size() < 13) continue;
            const bool kernelThread = (f[6] & 0x00200000) != 0 || pid == 2 || f[1] == 2; // PF_KTHREAD
            ++count;

            const uint64_t cpuTime = f[11] + f[12];
            cpuNow[pid] = cpuTime;
            float cpu = 0;
            if (const auto it = g_lastCpu.find(pid); it != g_lastCpu.end() && seconds > 0 && cpuTime >= it->second)
                cpu = static_cast<float>((cpuTime - it->second) / double(ticks) / seconds / double(cpus) * 100.0);

            Process p;
            p.pid = pid;
            p.cpu = std::clamp(cpu, 0.0f, 100.0f);
            uid_t uid = 0;
            if (!kernelThread && ReadAll(dir + "/status", status, 16384)) {
                status.insert(status.begin(), '\n');
                p.memory = KbField(status, "RssAnon"); // как «частный рабочий набор» в Windows
                p.shared = KbField(status, "RssFile") + KbField(status, "RssShmem");
                mem.sharedTotal += p.shared;
                if (const size_t u = status.find("\nUid:"); u != std::string::npos) uid = static_cast<uid_t>(std::strtoul(status.c_str() + u + 5, nullptr, 10));
            }
            if (!kernelThread && uid == me && ReadAll(dir + "/io", io, 4096)) { // чужие /proc/pid/io без root не читаются
                io.insert(io.begin(), '\n');
                const auto field = [&](const char* key) {
                    const std::string k = std::string("\n") + key + ": ";
                    const size_t at = io.find(k);
                    return at == std::string::npos ? 0ULL : std::strtoull(io.c_str() + at + k.size(), nullptr, 10);
                };
                const uint64_t bytes = field("read_bytes") + field("write_bytes");
                ioNow[pid] = bytes;
                if (const auto it = g_lastIo.find(pid); it != g_lastIo.end() && seconds > 0 && bytes >= it->second)
                    p.disk = static_cast<float>((bytes - it->second) / seconds / (1024.0 * 1024.0));
            }

            Kind kind;
            std::string key, title;
            if (kernelThread) {
                kind = Kind::System;
                p.name = comm;
                key = "#kernel";
                title = "Потоки ядра Linux";
            } else {
                p.name = ProcessName(dir, comm);
                if (pid == 1) kind = Kind::System;
                else if (uid != me) kind = Kind::Service; // системные службы (root и служебные пользователи)
                else kind = KindByCgroup(dir);
                key = Lower(p.name);
                title = pid == self ? assistant : p.name;
                if (kind == Kind::System) title = p.name + " — запуск системы";
            }
            if (pid == self) key = "#self"; // себя — отдельной строкой, даже если имя совпадёт
            Group& g = groups[key];
            if (g.processes.empty()) { g.title = title; g.exe = kernelThread ? "kthreadd" : p.name; g.kind = kind; }
            else if (g.kind != kind && kind == Kind::App) g.kind = Kind::App; // одна программа и как служба, и как окно — считаем программой
            g.memory += p.memory;
            g.cpu += p.cpu;
            g.disk += p.disk;
            (kind == Kind::App ? mem.apps : kind == Kind::Service ? mem.services : mem.system) += p.memory;
            g.processes.push_back(std::move(p));
        }
        closedir(proc);
        g_lastCpu.swap(cpuNow);
        g_lastIo.swap(ioNow);
        g_lastTime = now;
        g_hasLast = true;

        // общая картина — /proc/meminfo
        const MemInfo m = ReadMemInfo();
        mem.total = m.total;
        mem.available = m.available;
        mem.free = std::min(m.free, m.available);
        const uint64_t cache = m.cached + m.buffers > m.shmem ? m.cached + m.buffers - m.shmem : 0; // Shmem (tmpfs, общая память) не выкинешь
        mem.cache = std::min(cache, mem.available > mem.free ? mem.available - mem.free : 0);
        mem.standbyNormal = mem.cache;
        mem.kernelPaged = m.sReclaimable;
        mem.kernelNonpaged = m.sUnreclaim + m.kernelStack + m.pageTables;
        mem.kernel = mem.kernelPaged + mem.kernelNonpaged;
        mem.compressed = m.zswap;
        mem.modified = m.dirty + m.writeback;
        const uint64_t used = mem.total > mem.available ? mem.total - mem.available : 0;
        const uint64_t counted = mem.apps + mem.services + mem.system + mem.kernel;
        mem.other = used > counted ? used - counted : 0;

        Snapshot s;
        s.ready = true;
        s.memory = mem;
        s.processCount = count;
        for (auto& [key, g] : groups) {
            std::sort(g.processes.begin(), g.processes.end(), [](const Process& a, const Process& b) { return a.memory > b.memory; });
            s.groups.push_back(std::move(g));
        }
        std::sort(s.groups.begin(), s.groups.end(), [](const Group& a, const Group& b) { return a.memory > b.memory; });
        std::lock_guard lock(g_mutex);
        g_snapshot = std::move(s);
    }

    void Loop() {
        for (;;) {
            if (g_active.load()) Collect();
            std::this_thread::sleep_for(std::chrono::milliseconds(g_active.load() ? 2000 : 500));
        }
    }

    // папка cgroup менеджера пользователя (user@1000.service): systemd отдаёт её пользователю, root не нужен
    std::string UserCgroup() {
        const std::string unit = "user@" + std::to_string(getuid()) + ".service";
        std::string text;
        if (ReadAll("/proc/self/cgroup", text, 4096)) {
            const size_t at = text.find("0::");
            if (at != std::string::npos) {
                const size_t u = text.find("/" + unit, at);
                if (u != std::string::npos) return "/sys/fs/cgroup" + text.substr(at + 3, u + 1 + unit.size() - (at + 3));
            }
        }
        const std::string guess = "/sys/fs/cgroup/user.slice/user-" + std::to_string(getuid()) + ".slice/" + unit;
        std::error_code ec;
        return std::filesystem::is_directory(guess, ec) ? guess : std::string();
    }

    int CountProcs(const std::filesystem::path& root) {
        int n = 0;
        std::error_code ec;
        std::string text;
        for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end; it != end;
             it.increment(ec)) {
            if (ec) break;
            if (it->path().filename() != "cgroup.procs" || !ReadAll(it->path().string(), text)) continue;
            n += static_cast<int>(std::count(text.begin(), text.end(), '\n'));
        }
        return n;
    }

    // просим ядро выгрузить столько-то байт из группы: файловый кэш выкидывается, редко нужное — в zswap/подкачку.
    // Кусками, чтобы не подвесить систему одним большим запросом; ядро само отвечает EAGAIN, когда больше брать нечего
    bool Reclaim(const std::string& file, uint64_t bytes, std::chrono::steady_clock::time_point deadline) {
        constexpr uint64_t kChunk = 256ull << 20;
        bool any = false;
        while (bytes > 0 && std::chrono::steady_clock::now() < deadline) {
            const uint64_t part = std::min(bytes, kChunk);
            const int fd = open(file.c_str(), O_WRONLY | O_CLOEXEC);
            if (fd < 0) break;
            const std::string value = std::to_string(part);
            const ssize_t n = write(fd, value.data(), value.size());
            const int err = errno;
            close(fd);
            if (n < 0) {
                if (err == EAGAIN) any = true; // что-то взяли, но не всё — дальше бесполезно
                break;
            }
            any = true;
            bytes -= part;
        }
        return any;
    }
}

void ProcessMonitor::SetActive(bool active) {
    static std::once_flag s_started;
    std::call_once(s_started, [] { std::thread(Loop).detach(); });
    if (active && !g_active.load()) std::thread(Collect).detach(); // сразу, не ждать 2 секунды
    g_active = active;
}

ProcessMonitor::Snapshot ProcessMonitor::Get() {
    std::lock_guard lock(g_mutex);
    return g_snapshot;
}

// Аналог Windows-«очистки рабочих наборов»: только программы этого пользователя (его cgroup), без root.
// Обычная — давно не тронутые страницы (inactive); сильная — ещё и активный файловый кэш программ.
// Системный кэш целиком (drop_caches) без root не сбросить — и не нужно: ядро само отдаёт его под нужды программ
ProcessMonitor::CleanResult ProcessMonitor::CleanMemory(bool deep) {
    static std::mutex s_cleaning;
    std::lock_guard cleaning(s_cleaning); // из меню и со вкладки одновременно — по очереди
    CleanResult r;
    const MemInfo before = ReadMemInfo();
    r.freeBefore = before.free;

    const std::string root = UserCgroup();
    if (root.empty()) {
        Log::Write("очистка памяти: не нашла cgroup пользователя (нужен cgroup v2 и systemd) — пропускаю");
    } else {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(deep ? 20 : 10);
        std::error_code ec;
        for (std::filesystem::directory_iterator it(root, ec), end; it != end && !ec; it.increment(ec)) {
            if (!it->is_directory(ec)) continue;
            const std::string dir = it->path().string();
            std::string stat;
            if (!ReadAll(dir + "/memory.stat", stat) || access((dir + "/memory.reclaim").c_str(), W_OK) != 0) continue;
            uint64_t want = StatField(stat, "inactive_file");
            if (before.swapTotal > 0) want += StatField(stat, "inactive_anon"); // без подкачки анонимную память девать некуда
            if (deep) want += StatField(stat, "active_file");
            if (want < (1ull << 20)) continue;
            if (Reclaim(dir + "/memory.reclaim", want, deadline)) r.trimmed += CountProcs(it->path());
        }
        if (r.trimmed == 0) Log::Write("очистка памяти: memory.reclaim недоступен в " + root);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const MemInfo after = ReadMemInfo();
    r.freeAfter = after.free;
    r.freed = r.freeAfter > r.freeBefore ? r.freeAfter - r.freeBefore : 0; // по-честному: сколько стало совсем пустой памяти
    if (g_active.load()) Collect();
    return r;
}

// в Linux не запускается: очистка не просит root
int ProcessMonitor::CleanAsAdmin() { return 2; }

void ProcessMonitor::StartMemoryGuard() {} // TODO: «Контроль памяти» — тоже через memory.reclaim

void ProcessMonitor::SetLimit(const std::string&, uint64_t) {} // TODO: memory.high у app-*.scope
uint64_t ProcessMonitor::Limit(const std::string&) { return 0; }

bool ProcessMonitor::EndProcess(uint32_t pid) {
    if (pid == 0 || pid == static_cast<uint32_t>(getpid())) return false;
    // только свои программы: чужие (root, службы) не трогаем
    std::string status;
    if (!ReadAll("/proc/" + std::to_string(pid) + "/status", status, 16384)) return false;
    const size_t u = status.find("\nUid:");
    if (u == std::string::npos || static_cast<uid_t>(std::strtoul(status.c_str() + u + 5, nullptr, 10)) != getuid()) return false;
    return kill(static_cast<pid_t>(pid), SIGTERM) == 0; // вежливо: программа может сохраниться и закрыться сама
}

uint32_t ProcessMonitor::SelfPid() { return static_cast<uint32_t>(getpid()); }
