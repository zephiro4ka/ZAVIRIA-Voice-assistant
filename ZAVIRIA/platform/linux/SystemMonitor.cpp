// Linux: нагрузка и температуры из /proc и /sys, видеокарта NVIDIA — libnvidia-ml (ставится с драйвером).
#include "SystemMonitor.h"

#include "Log.h"

#include <dlfcn.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

namespace {
    namespace fs = std::filesystem;
    std::mutex g_mutex;
    SystemMonitor::Stats g_stats;
    constexpr float kGb = 1073741824.0f;

    std::string ReadLine(const fs::path& p) {
        std::ifstream f(p);
        std::string v;
        std::getline(f, v);
        return v;
    }
    long long ReadNum(const fs::path& p, long long fallback = -1) {
        const std::string v = ReadLine(p);
        if (v.empty()) return fallback;
        try { return std::stoll(v); } catch (...) { return fallback; }
    }

    std::string CpuName() {
        std::ifstream f("/proc/cpuinfo");
        for (std::string line; std::getline(f, line);)
            if (line.rfind("model name", 0) == 0) {
                const auto colon = line.find(':');
                if (colon == std::string::npos) break;
                std::string name = line.substr(colon + 1);
                name.erase(0, name.find_first_not_of(' '));
                for (const char* junk : { "(R)", "(TM)", "(tm)" })
                    for (size_t at; (at = name.find(junk)) != std::string::npos;) name.erase(at, std::char_traits<char>::length(junk));
                return name;
            }
        return {};
    }

    // /proc/stat: всё время и простой процессора
    bool CpuTimes(unsigned long long& total, unsigned long long& idle) {
        std::ifstream f("/proc/stat");
        std::string cpu;
        unsigned long long v[10] = {};
        if (!(f >> cpu) || cpu != "cpu") return false;
        for (auto& x : v) f >> x;
        idle = v[3] + v[4]; // idle + iowait
        total = 0;
        for (int i = 0; i < 8; ++i) total += v[i]; // guest уже учтён в user
        return true;
    }

    float CpuFreqGhz() {
        double sum = 0;
        int n = 0;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator("/sys/devices/system/cpu", ec)) {
            const std::string name = e.path().filename().string();
            if (name.rfind("cpu", 0) != 0 || name.size() < 4 || !isdigit(static_cast<unsigned char>(name[3]))) continue;
            const long long khz = ReadNum(e.path() / "cpufreq" / "scaling_cur_freq");
            if (khz > 0) { sum += khz; ++n; }
        }
        return n ? static_cast<float>(sum / n / 1e6) : 0.0f;
    }

    // датчики hwmon: процессор (coretemp / k10temp / zenpower), диск (nvme / drivetemp)
    struct Sensors {
        fs::path cpu, disk;
        void Find() {
            std::error_code ec;
            for (const auto& e : fs::directory_iterator("/sys/class/hwmon", ec)) {
                const std::string name = ReadLine(e.path() / "name");
                if (cpu.empty() && (name == "coretemp" || name == "k10temp" || name == "zenpower")) {
                    cpu = e.path() / "temp1_input"; // Package id 0 / Tctl — первый у всех трёх
                    for (int i = 1; i < 16; ++i) {
                        const std::string label = ReadLine(e.path() / ("temp" + std::to_string(i) + "_label"));
                        if (label.rfind("Package", 0) == 0 || label == "Tctl" || label == "Tdie") { cpu = e.path() / ("temp" + std::to_string(i) + "_input"); break; }
                    }
                }
                if (disk.empty() && (name == "nvme" || name == "drivetemp")) disk = e.path() / "temp1_input";
            }
            if (cpu.empty()) // без драйвера датчиков — зона ACPI процессора
                for (const auto& e : fs::directory_iterator("/sys/class/thermal", ec))
                    if (ReadLine(e.path() / "type") == "x86_pkg_temp") { cpu = e.path() / "temp"; break; }
        }
        static float Read(const fs::path& p) {
            if (p.empty()) return -1;
            const long long milli = ReadNum(p);
            return milli > 0 && milli < 150000 ? milli / 1000.0f : -1.0f;
        }
    };

    // ------------------------------------------------------------ NVIDIA
    struct Nvml {
        using Init = int (*)();
        using GetHandle = int (*)(unsigned, void**);
        using GetName = int (*)(void*, char*, unsigned);
        using GetTemp = int (*)(void*, int, unsigned*);
        struct Utilization { unsigned gpu, memory; };
        using GetUtil = int (*)(void*, Utilization*);
        struct Memory { unsigned long long total, free, used; };
        using GetMemory = int (*)(void*, Memory*);
        using GetUint = int (*)(void*, unsigned*);
        using GetClock = int (*)(void*, int, unsigned*);

        void* lib = nullptr;
        void* device = nullptr;
        GetTemp temp = nullptr;
        GetUtil util = nullptr;
        GetMemory memory = nullptr;
        GetUint power = nullptr, fan = nullptr;
        GetClock clock = nullptr;
        std::string name;

        bool Load() {
            lib = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
            if (!lib) return false;
            auto sym = [&](const char* n) { return dlsym(lib, n); };
            auto init = reinterpret_cast<Init>(sym("nvmlInit_v2"));
            auto handle = reinterpret_cast<GetHandle>(sym("nvmlDeviceGetHandleByIndex_v2"));
            auto getName = reinterpret_cast<GetName>(sym("nvmlDeviceGetName"));
            temp = reinterpret_cast<GetTemp>(sym("nvmlDeviceGetTemperature"));
            util = reinterpret_cast<GetUtil>(sym("nvmlDeviceGetUtilizationRates"));
            memory = reinterpret_cast<GetMemory>(sym("nvmlDeviceGetMemoryInfo"));
            power = reinterpret_cast<GetUint>(sym("nvmlDeviceGetPowerUsage"));
            fan = reinterpret_cast<GetUint>(sym("nvmlDeviceGetFanSpeed"));
            clock = reinterpret_cast<GetClock>(sym("nvmlDeviceGetClockInfo"));
            if (!init || !handle || !temp || !util || !memory || init() != 0 || handle(0, &device) != 0) { dlclose(lib); lib = nullptr; return false; }
            char buffer[96] = {};
            if (getName && getName(device, buffer, sizeof(buffer)) == 0) name = buffer;
            return true;
        }
    };

    // видеокарты на PCI: NVIDIA — чтобы не будить её опросом, пока она спит (ноутбук), встроенная — для загрузки
    struct Gpus {
        fs::path nvidia;     // папка устройства NVIDIA
        fs::path igpuBusy;   // amdgpu: gpu_busy_percent
        fs::path igpuRc6;    // Intel: время простоя (мс) — загрузка = 100 % − доля простоя
        std::string igpuName;
        void Find() {
            std::error_code ec;
            for (const auto& e : fs::directory_iterator("/sys/class/drm", ec)) {
                const std::string card = e.path().filename().string();
                if (card.rfind("card", 0) != 0 || card.find('-') != std::string::npos) continue;
                const fs::path dev = e.path() / "device";
                const std::string vendor = ReadLine(dev / "vendor");
                if (vendor == "0x10de") { if (nvidia.empty()) nvidia = fs::canonical(dev, ec); continue; }
                const bool integrated = ReadLine(dev / "boot_vga") == "1" || vendor == "0x8086";
                if (!integrated || !igpuName.empty()) continue;
                if (vendor == "0x8086") {
                    for (const fs::path& p : { e.path() / "gt" / "gt0" / "rc6_residency_ms", e.path() / "power" / "rc6_residency_ms", dev / "tile0" / "gt0" / "gtidle" / "idle_residency_ms" })
                        if (fs::exists(p, ec)) { igpuRc6 = p; break; }
                    if (!igpuRc6.empty()) igpuName = "Intel Graphics";
                } else if (vendor == "0x1002" && fs::exists(dev / "gpu_busy_percent", ec)) {
                    igpuBusy = dev / "gpu_busy_percent";
                    igpuName = "AMD Radeon Graphics";
                }
            }
        }
        bool NvidiaAwake() const { return !nvidia.empty() && ReadLine(nvidia / "power" / "runtime_status") != "suspended"; }
    };

    // /proc/diskstats: только целые диски (sda, nvme0n1), без разделов, loop, zram и device-mapper
    struct Disks {
        unsigned long long ticks = 0, read = 0, written = 0; // мс занятости (максимум по дискам), секторы
        static Disks Now() {
            Disks d;
            std::ifstream f("/proc/diskstats");
            for (std::string line; std::getline(f, line);) {
                std::istringstream in(line);
                unsigned major, minor;
                std::string name;
                unsigned long long v[11] = {};
                if (!(in >> major >> minor >> name)) continue;
                for (auto& x : v) in >> x;
                if (name.rfind("loop", 0) == 0 || name.rfind("ram", 0) == 0 || name.rfind("zram", 0) == 0 || name.rfind("dm-", 0) == 0) continue;
                std::error_code ec;
                if (!fs::exists("/sys/block/" + name, ec)) continue; // раздел
                d.read += v[2];
                d.written += v[6];
                d.ticks = std::max(d.ticks, v[9]);
            }
            return d;
        }
    };

    void NetBytes(unsigned long long& in, unsigned long long& out) {
        in = out = 0;
        std::ifstream f("/proc/net/dev");
        std::string line;
        std::getline(f, line);
        std::getline(f, line);
        while (std::getline(f, line)) {
            const auto colon = line.find(':');
            if (colon == std::string::npos) continue;
            std::string name = line.substr(0, colon);
            name.erase(0, name.find_first_not_of(' '));
            if (name == "lo") continue;
            std::istringstream s(line.substr(colon + 1));
            unsigned long long v[9] = {};
            for (auto& x : v) s >> x;
            in += v[0];
            out += v[8];
        }
    }

    void Battery(SystemMonitor::Stats& s) {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator("/sys/class/power_supply", ec)) {
            if (ReadLine(e.path() / "type") != "Battery" || ReadLine(e.path() / "scope") == "Device") continue; // мышь и наушники — не батарея ноутбука
            const long long capacity = ReadNum(e.path() / "capacity");
            if (capacity < 0) continue;
            s.hasBattery = true;
            s.battery = static_cast<int>(std::clamp(capacity, 0LL, 100LL));
            const std::string st = ReadLine(e.path() / "status");
            s.charging = st == "Charging" || st == "Full" || st == "Not charging"; // как ACLineStatus в Windows: от сети
            return;
        }
    }

    void Loop() {
        using Clock = std::chrono::steady_clock;
        Sensors sensors;
        sensors.Find();
        Gpus gpus;
        gpus.Find();
        Nvml nvml;
        bool nvmlTried = false, nvmlOk = false;
        const std::string cpuName = CpuName();
        const int cores = static_cast<int>(std::max(1L, sysconf(_SC_NPROCESSORS_ONLN)));

        unsigned long long total0 = 0, idle0 = 0;
        CpuTimes(total0, idle0);
        unsigned long long in0 = 0, out0 = 0;
        NetBytes(in0, out0);
        Disks disk0 = Disks::Now();
        long long rc60 = gpus.igpuRc6.empty() ? 0 : ReadNum(gpus.igpuRc6, 0);
        auto t0 = Clock::now();
        float diskTemp = Sensors::Read(sensors.disk);
        int tick = 0;

        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            SystemMonitor::Stats s;
            s.ready = true;
            const auto t = Clock::now();
            const float seconds = std::max(0.001f, std::chrono::duration<float>(t - t0).count());
            t0 = t;

            unsigned long long total = 0, idle = 0;
            if (CpuTimes(total, idle) && total > total0) {
                const unsigned long long dt = total - total0, di = idle >= idle0 ? idle - idle0 : 0;
                s.cpu = std::clamp(100.0f * (dt - std::min(di, dt)) / dt, 0.0f, 100.0f);
            }
            total0 = total, idle0 = idle;
            s.cpuName = cpuName;
            s.cores = cores;
            s.cpuFreqGhz = CpuFreqGhz();
            s.cpuTemp = Sensors::Read(sensors.cpu);
            if (++tick % 10 == 0) diskTemp = Sensors::Read(sensors.disk); // меняется медленно
            s.diskTemp = diskTemp;

            { // память: занято = всего − доступно (как «Используется» в диспетчере задач)
                std::ifstream f("/proc/meminfo");
                unsigned long long totalKb = 0, availKb = 0;
                for (std::string key; f >> key;) {
                    unsigned long long v = 0;
                    f >> v;
                    f.ignore(64, '\n');
                    if (key == "MemTotal:") totalKb = v;
                    else if (key == "MemAvailable:") availKb = v;
                }
                if (totalKb) {
                    s.ramTotalGb = totalKb * 1024.0f / kGb;
                    s.ramUsedGb = (totalKb - std::min(availKb, totalKb)) * 1024.0f / kGb;
                    s.ram = 100.0f * s.ramUsedGb / s.ramTotalGb;
                }
            }

            // NVIDIA: пока карта спит (ноутбук), не трогаем — опрос её разбудит и посадит батарею
            if (gpus.NvidiaAwake()) {
                if (!nvmlTried) {
                    nvmlTried = true;
                    nvmlOk = nvml.Load();
                    if (!nvmlOk) Log::Write("показатели: libnvidia-ml не загрузилась — видеокарту NVIDIA не показываю");
                }
                if (nvmlOk) {
                    s.hasGpu = true;
                    s.gpuName = nvml.name;
                    unsigned v = 0;
                    if (nvml.temp(nvml.device, 0, &v) == 0) s.gpuTemp = static_cast<float>(v);
                    Nvml::Utilization u{};
                    if (nvml.util(nvml.device, &u) == 0) s.gpu = static_cast<float>(u.gpu);
                    Nvml::Memory m{};
                    if (nvml.memory(nvml.device, &m) == 0) { s.vramUsedGb = m.used / kGb; s.vramTotalGb = m.total / kGb; }
                    if (nvml.power && nvml.power(nvml.device, &v) == 0) s.gpuPowerW = v / 1000.0f;
                    if (nvml.fan && nvml.fan(nvml.device, &v) == 0) s.gpuFan = static_cast<float>(v);
                    if (nvml.clock && nvml.clock(nvml.device, 0, &v) == 0) s.gpuClockMHz = static_cast<float>(v);
                }
            } else if (nvmlOk) { // спит — показываем как простой, без опроса
                s.hasGpu = true;
                s.gpuName = nvml.name;
                std::lock_guard lock(g_mutex);
                s.vramTotalGb = g_stats.vramTotalGb;
            }

            if (!gpus.igpuName.empty()) {
                s.hasIgpu = true;
                s.igpuName = gpus.igpuName;
                if (!gpus.igpuBusy.empty()) s.igpu = static_cast<float>(std::clamp(ReadNum(gpus.igpuBusy, 0), 0LL, 100LL));
                else {
                    const long long rc6 = ReadNum(gpus.igpuRc6, rc60);
                    s.igpu = std::clamp(100.0f - (rc6 - rc60) / (seconds * 10.0f), 0.0f, 100.0f);
                    rc60 = rc6;
                }
            }

            const Disks disk = Disks::Now();
            s.diskActive = std::clamp((disk.ticks - std::min(disk0.ticks, disk.ticks)) / (seconds * 10.0f), 0.0f, 100.0f);
            s.diskReadMBs = (disk.read - std::min(disk0.read, disk.read)) * 512.0f / 1048576.0f / seconds;
            s.diskWriteMBs = (disk.written - std::min(disk0.written, disk.written)) * 512.0f / 1048576.0f / seconds;
            disk0 = disk;

            struct statvfs vfs{};
            if (statvfs("/", &vfs) == 0) {
                s.diskFreeGb = static_cast<float>(vfs.f_bavail) * vfs.f_frsize / kGb;
                s.diskTotalGb = static_cast<float>(vfs.f_blocks) * vfs.f_frsize / kGb;
            }

            unsigned long long in = 0, out = 0;
            NetBytes(in, out);
            s.netDownKbps = in >= in0 ? (in - in0) / 1024.0f / seconds : 0.0f;
            s.netUpKbps = out >= out0 ? (out - out0) / 1024.0f / seconds : 0.0f;
            in0 = in, out0 = out;

            Battery(s);

            std::lock_guard lock(g_mutex);
            auto push = [](std::array<float, SystemMonitor::kHistory>& history, const std::array<float, SystemMonitor::kHistory>& old, float value) {
                history = old;
                std::rotate(history.begin(), history.begin() + 1, history.end());
                history.back() = value;
            };
            push(s.cpuHistory, g_stats.cpuHistory, s.cpu);
            push(s.gpuHistory, g_stats.gpuHistory, s.gpu);
            push(s.ramHistory, g_stats.ramHistory, s.ram);
            push(s.diskHistory, g_stats.diskHistory, s.diskActive);
            push(s.netHistory, g_stats.netHistory, s.netDownKbps);
            push(s.igpuHistory, g_stats.igpuHistory, s.igpu);
            push(s.cpuTempHistory, g_stats.cpuTempHistory, std::max(0.0f, s.cpuTemp));
            push(s.gpuTempHistory, g_stats.gpuTempHistory, std::max(0.0f, s.gpuTemp));
            g_stats = s;
        }
    }
}

void SystemMonitor::Start() {
    static std::once_flag once;
    std::call_once(once, [] { std::thread(Loop).detach(); });
}

SystemMonitor::Stats SystemMonitor::Snapshot() {
    std::lock_guard lock(g_mutex);
    return g_stats;
}

std::string SystemMonitor::Report() {
    const Stats s = Snapshot();
    if (!s.ready) return "Ещё собираю данные о компьютере";
    char text[512];
    std::string cpu = "Процессор " + std::to_string(static_cast<int>(s.cpu)) + "%";
    if (s.cpuTemp > 0) cpu += ", " + std::to_string(static_cast<int>(s.cpuTemp)) + "°";
    std::string gpu;
    if (s.hasGpu) {
        gpu = ". Видеокарта " + std::to_string(static_cast<int>(s.gpu)) + "%";
        if (s.gpuTemp > 0) gpu += ", " + std::to_string(static_cast<int>(s.gpuTemp)) + "°";
        if (s.vramTotalGb > 0) {
            snprintf(text, sizeof(text), ", видеопамять %.1f из %.1f ГБ", s.vramUsedGb, s.vramTotalGb);
            gpu += text;
        }
    }
    snprintf(text, sizeof(text), ". Память %.1f из %.0f ГБ (%d%%). На системном диске свободно %.0f ГБ", s.ramUsedGb, s.ramTotalGb,
        static_cast<int>(s.ram), s.diskFreeGb);
    return cpu + gpu + text + ".";
}
