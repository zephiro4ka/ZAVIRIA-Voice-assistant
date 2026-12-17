// Linux (Wayland): чужие нажатия программе не показывают, поэтому клавиатуру и мышь читаем прямо из /dev/input
// (нужно разрешение — правило udev «uaccess»: доступ только у того, кто сейчас сидит за компьютером),
// действия — через свою виртуальную мышь uinput, активную программу сообщает скрипт KWin по D-Bus.
// Нажатия не перехватываются: игра тоже видит сочетание (в Wayland без root иначе нельзя).
#include "KeyBinds.h"

#include "Log.h"
#include "MediaNow.h"
#include "Notch.h"
#include "Settings.h"
#include "TextUtils.h"
#include "../Os.h"

#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include "../Desktop.h"
#include <poll.h>
#include <sys/ioctl.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
    using Clock = std::chrono::steady_clock;
    constexpr const char* kVirtualName = "ZAVIRIA virtual input";

    struct Chord { int mods = 0, code = 0; };
    struct Bind { Chord chord; std::string action, app; };
    std::mutex g_mutex;
    bool g_mouseOn = true;
    Chord g_mouseKey;
    Bind g_binds[3];
    std::string g_active;          // «класс окна + имя процесса» активной программы, маленькими буквами
    void (*g_middle)() = nullptr;
    std::atomic<bool> g_access{ false };

    // VK Windows (так хранятся сочетания в настройках) → код клавиши evdev
    int CodeFromVk(int vk) {
        static const char kRow[] = "\0\0" "1234567890" "\0\0\0\0" "QWERTYUIOP" "\0\0\0\0" "ASDFGHJKL" "\0\0\0\0\0" "ZXCVBNM";
        if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
            for (int c = 0; c < static_cast<int>(sizeof(kRow) - 1); ++c) if (kRow[c] == vk) return c;
        if (vk >= 0x70 && vk <= 0x7B) return vk - 0x70 < 10 ? KEY_F1 + (vk - 0x70) : KEY_F11 + (vk - 0x7A);
        switch (vk) {
        case 0x20: return KEY_SPACE; case 0x0D: return KEY_ENTER; case 0x09: return KEY_TAB; case 0x08: return KEY_BACKSPACE;
        case 0x2D: return KEY_INSERT; case 0x2E: return KEY_DELETE; case 0x24: return KEY_HOME; case 0x23: return KEY_END;
        case 0x21: return KEY_PAGEUP; case 0x22: return KEY_PAGEDOWN; case 0x25: return KEY_LEFT; case 0x26: return KEY_UP;
        case 0x27: return KEY_RIGHT; case 0x28: return KEY_DOWN; case 0x13: return KEY_PAUSE; case 0x2C: return KEY_SYSRQ;
        case 0xBD: return KEY_MINUS; case 0xBB: return KEY_EQUAL; case 0xDB: return KEY_LEFTBRACE; case 0xDD: return KEY_RIGHTBRACE;
        case 0xBA: return KEY_SEMICOLON; case 0xDE: return KEY_APOSTROPHE; case 0xC0: return KEY_GRAVE; case 0xDC: return KEY_BACKSLASH;
        case 0xBC: return KEY_COMMA; case 0xBE: return KEY_DOT; case 0xBF: return KEY_SLASH;
        default: return 0;
        }
    }
    Chord Parse(const std::string& s) {
        Chord c;
        int vk = 0;
        char kind = 0;
        if (std::sscanf(s.c_str(), "%d|%c|%d", &c.mods, &kind, &vk) != 3 || kind != 'k') return {};
        c.code = CodeFromVk(vk);
        return c;
    }
    int ModBit(int code) {
        switch (code) {
        case KEY_LEFTCTRL: case KEY_RIGHTCTRL: return 1;
        case KEY_LEFTALT: case KEY_RIGHTALT: return 2;
        case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT: return 4;
        case KEY_LEFTMETA: case KEY_RIGHTMETA: return 8;
        default: return 0;
        }
    }

    // ---------------------------------------------------------------- виртуальная мышь и клавиши для действий
    int g_uinput = -1;
    void Emit(int type, int code, int value) {
        input_event e{};
        e.type = static_cast<unsigned short>(type);
        e.code = static_cast<unsigned short>(code);
        e.value = value;
        if (write(g_uinput, &e, sizeof e) < 0) {}
    }
    bool OpenUinput() {
        if (g_uinput >= 0) return true;
        const int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) return false;
        ioctl(fd, UI_SET_EVBIT, EV_KEY);
        ioctl(fd, UI_SET_EVBIT, EV_REL);
        ioctl(fd, UI_SET_EVBIT, EV_SYN);
        for (const int r : { REL_X, REL_Y, REL_WHEEL }) ioctl(fd, UI_SET_RELBIT, r);
        for (const int k : { BTN_LEFT, BTN_RIGHT, BTN_MIDDLE, KEY_PAGEDOWN, KEY_PAGEUP, KEY_SPACE, KEY_ENTER, KEY_NEXTSONG, KEY_PLAYPAUSE,
                             KEY_LEFTCTRL, KEY_LEFTSHIFT, KEY_LEFTALT, KEY_ESC, KEY_INSERT, KEY_BACKSPACE, KEY_TAB, KEY_UP, KEY_DOWN,
                             KEY_A, KEY_F, KEY_K, KEY_V })
            ioctl(fd, UI_SET_KEYBIT, k);
        uinput_setup setup{};
        setup.id.bustype = BUS_VIRTUAL;
        setup.id.vendor = 0x5a56; // «ZV»
        setup.id.product = 0x0001;
        std::snprintf(setup.name, sizeof setup.name, "%s", kVirtualName);
        if (ioctl(fd, UI_DEV_SETUP, &setup) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) { close(fd); return false; }
        g_uinput = fd;
        return true;
    }
    void Do(const std::string& a) {
        if (a == "media_next") { MediaNow::Control(MediaNow::Action::Next); return; }
        if (a == "media_play") { MediaNow::Control(MediaNow::Action::PlayPause); return; }
        if (!OpenUinput()) return;
        const auto tap = [](int code) { Emit(EV_KEY, code, 1); Emit(EV_SYN, SYN_REPORT, 0); Emit(EV_KEY, code, 0); Emit(EV_SYN, SYN_REPORT, 0); };
        if (a == "wheel_down" || a == "wheel_up") { Emit(EV_REL, REL_WHEEL, a == "wheel_down" ? -1 : 1); Emit(EV_SYN, SYN_REPORT, 0); }
        else if (a == "lclick") tap(BTN_LEFT);
        else if (a == "rclick") tap(BTN_RIGHT);
        else if (a == "mclick") tap(BTN_MIDDLE);
        else if (a == "page_down") tap(KEY_PAGEDOWN);
        else if (a == "page_up") tap(KEY_PAGEUP);
        else if (a == "space") tap(KEY_SPACE);
        else if (a == "enter") tap(KEY_ENTER);
    }

    // ---------------------------------------------------------------- активная программа: скрипт KWin → D-Bus
    int OnActive(sd_bus_message* m, void*, sd_bus_error*) {
        const char* cls = nullptr;
        const char* caption = nullptr;
        int pid = 0;
        if (sd_bus_message_read(m, "ssi", &cls, &caption, &pid) < 0) return sd_bus_reply_method_return(m, "");
        std::string comm;
        if (pid > 0) { std::ifstream in("/proc/" + std::to_string(pid) + "/comm"); std::getline(in, comm); }
        const std::string all = Text::ToUtf8(Text::LowerRu(Text::ToWide(std::string(cls ? cls : "") + " " + comm)));
        { std::lock_guard lock(g_mutex); g_active = all; }
        return sd_bus_reply_method_return(m, "");
    }
    const sd_bus_vtable kVtable[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_METHOD("Active", "ssi", "", OnActive, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_VTABLE_END
    };
    void FocusLoop() {
        sd_bus* bus = nullptr;
        if (sd_bus_open_user(&bus) < 0) return;
        sd_bus_slot* slot = nullptr;
        if (sd_bus_add_object_vtable(bus, &slot, "/Focus", "org.zaviria.Focus", kVtable, nullptr) < 0 || sd_bus_request_name(bus, "org.zaviria.Focus", 0) < 0) {
            Log::Write("особые клавиши: не получилось занять org.zaviria.Focus");
            sd_bus_unref(bus);
            return;
        }
        const std::filesystem::path dir = Os::FsPath(Text::DataDirectory()) / "kwin";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::filesystem::path script = dir / "zaviria-focus.js";
        {
            std::ofstream out(script, std::ios::trunc);
            out << "function send(w) {\n"
                   "    if (!w) return;\n"
                   "    callDBus(\"org.zaviria.Focus\", \"/Focus\", \"org.zaviria.Focus\", \"Active\", String(w.resourceClass || \"\"), String(w.caption || \"\"), w.pid || 0);\n"
                   "}\n"
                   "workspace.windowActivated.connect(send);\n"
                   "send(workspace.activeWindow);\n";
        }
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message* reply = nullptr;
        sd_bus_call_method(bus, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "unloadScript", &err, nullptr, "s", "zaviria-focus");
        sd_bus_error_free(&err);
        if (sd_bus_call_method(bus, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "loadScript", &err, &reply, "ss", script.c_str(), "zaviria-focus") >= 0) {
            sd_bus_message_unref(reply);
            sd_bus_error_free(&err);
            sd_bus_call_method(bus, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "start", &err, nullptr, "");
        } else Log::Write(std::string("особые клавиши: KWin не загрузил скрипт — ") + (err.message ? err.message : "?"));
        sd_bus_error_free(&err);
        for (;;) {
            const int r = sd_bus_process(bus, nullptr);
            if (r < 0) break;
            if (r == 0) sd_bus_wait(bus, UINT64_MAX);
        }
        sd_bus_slot_unref(slot);
        sd_bus_unref(bus);
    }
    bool AppMatches(const std::string& want) {
        if (want.empty()) return true;
        const std::string w = Text::ToUtf8(Text::LowerRu(Text::ToWide(want)));
        std::lock_guard lock(g_mutex);
        return !g_active.empty() && g_active.find(w) != std::string::npos;
    }

    // ---------------------------------------------------------------- чтение клавиатуры и мыши
    struct Device { std::string path; int fd = -1; };
    std::vector<Device> g_devices;

    bool HasBit(const unsigned long* bits, int n) { return (bits[n / (8 * sizeof(long))] >> (n % (8 * sizeof(long)))) & 1; }

    void Rescan() {
        bool any = false;
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator("/dev/input", ec)) {
            const std::string path = e.path().string();
            if (path.find("/event") == std::string::npos) continue;
            if (std::any_of(g_devices.begin(), g_devices.end(), [&](const Device& d) { return d.path == path; })) { any = true; continue; }
            const int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;
            any = true;
            char name[256] = {};
            ioctl(fd, EVIOCGNAME(sizeof name), name);
            unsigned long keys[(KEY_MAX + 1) / (8 * sizeof(long)) + 1] = {};
            ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys);
            // только клавиатуры и мыши, и не своя виртуальная (иначе свои же нажатия поймаем)
            if (std::strcmp(name, kVirtualName) == 0 || !(HasBit(keys, KEY_A) || HasBit(keys, BTN_MIDDLE))) { close(fd); continue; }
            g_devices.push_back({ path, fd });
        }
        g_access = any;
    }

    void InputLoop() {
        int mods = 0;
        int heldBind = -1, mouseHeld = 0;
        Clock::time_point nextRepeat{}, lastScan{}, middleAt{};
        bool middleDown = false, middleFired = false;
        int modCount[9] = {};
        for (;;) {
            const auto now = Clock::now();
            if (now - lastScan > std::chrono::seconds(3)) { Rescan(); lastScan = now; }
            if (g_devices.empty()) { std::this_thread::sleep_for(std::chrono::seconds(3)); continue; }
            std::vector<pollfd> fds;
            for (const Device& d : g_devices) fds.push_back({ d.fd, POLLIN, 0 });
            int timeout = 1000;
            if (heldBind >= 0) timeout = 60;
            if (middleDown && !middleFired) timeout = std::min(timeout, 50);
            poll(fds.data(), fds.size(), timeout);
            for (size_t i = 0; i < fds.size(); ++i) {
                if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL)) { close(g_devices[i].fd); g_devices[i].fd = -1; continue; }
                if (!(fds[i].revents & POLLIN)) continue;
                input_event ev[64];
                const ssize_t n = read(fds[i].fd, ev, sizeof ev);
                if (n <= 0) continue;
                for (ssize_t k = 0; k < n / static_cast<ssize_t>(sizeof(input_event)); ++k) {
                    if (ev[k].type != EV_KEY) continue;
                    const int code = ev[k].code, value = ev[k].value; // 1 нажали, 0 отпустили, 2 автоповтор
                    if (const int bit = ModBit(code)) {
                        if (value == 1) ++modCount[bit]; else if (value == 0 && modCount[bit] > 0) --modCount[bit];
                        mods = (modCount[1] ? 1 : 0) | (modCount[2] ? 2 : 0) | (modCount[4] ? 4 : 0) | (modCount[8] ? 8 : 0);
                        continue;
                    }
                    if (code == BTN_MIDDLE) {
                        middleDown = value != 0;
                        if (value == 1) { middleAt = Clock::now(); middleFired = false; }
                        continue;
                    }
                    if (value == 2) continue;
                    Chord mouseKey;
                    bool mouseOn;
                    Bind binds[3];
                    { std::lock_guard lock(g_mutex); mouseKey = g_mouseKey; mouseOn = g_mouseOn; std::copy(std::begin(g_binds), std::end(g_binds), binds); }
                    if (mouseOn && mouseKey.code && code == mouseKey.code) {
                        if (value == 1 && !mouseHeld && mods == mouseKey.mods) { mouseHeld = 1; Notch::MouseMode(true); }
                        else if (value == 0 && mouseHeld) { mouseHeld = 0; Notch::MouseMode(false); }
                        continue;
                    }
                    for (int b = 0; b < 3; ++b) {
                        if (!binds[b].chord.code || code != binds[b].chord.code || binds[b].action.empty()) continue;
                        if (value == 1 && heldBind < 0 && mods == binds[b].chord.mods && AppMatches(binds[b].app)) {
                            heldBind = b;
                            Do(binds[b].action);
                            nextRepeat = Clock::now() + std::chrono::milliseconds(250); // как у клавиатуры: пауза, потом ровный повтор
                        } else if (value == 0 && heldBind == b) heldBind = -1;
                    }
                }
            }
            std::erase_if(g_devices, [](const Device& d) { return d.fd < 0; });
            if (heldBind >= 0 && Clock::now() >= nextRepeat) {
                std::string action;
                { std::lock_guard lock(g_mutex); action = g_binds[heldBind].action; }
                Do(action);
                nextRepeat = Clock::now() + std::chrono::milliseconds(60);
            }
            if (middleDown && !middleFired && Clock::now() - middleAt > std::chrono::milliseconds(300)) {
                middleFired = true;
                void (*fn)() = nullptr;
                { std::lock_guard lock(g_mutex); fn = g_middle; }
                if (fn) fn();
            }
        }
    }
}

void KeyBinds::Reload() {
    std::lock_guard lock(g_mutex);
    g_mouseOn = Config::Value("keys", "mouse", "1") == "1";
    g_mouseKey = Parse(Config::Value("keys", "mouse_key", "1|k|192"));
    for (int i = 0; i < 3; ++i) {
        const std::string n = std::to_string(i + 1);
        g_binds[i].chord = Parse(Config::Value("keys", ("bind" + n + "_key").c_str(), ""));
        g_binds[i].action = Config::Value("keys", ("bind" + n + "_do").c_str(), "wheel_down");
        g_binds[i].app = Config::Value("keys", ("bind" + n + "_app").c_str(), "");
    }
}
void KeyBinds::Start() {
    static std::once_flag once;
    std::call_once(once, [] {
        Reload();
        std::thread(InputLoop).detach();
        std::thread(FocusLoop).detach();
    });
}
bool KeyBinds::HasAccess() { return g_access.load(); }
std::string KeyBinds::AccessStatus() { return g_access ? "есть доступ" : "нужно разрешение"; }
void KeyBinds::OnMiddleHold(void (*fn)()) { std::lock_guard lock(g_mutex); g_middle = fn; }

std::string KeyBinds::ActiveApp() { std::lock_guard lock(g_mutex); return g_active; }

bool KeyBinds::Activate(const std::string& part) {
    std::string clean; // в скрипт попадают только буквы, цифры, точка и дефис — без кавычек
    for (const char c : part) if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-') clean += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (clean.empty()) return false;
    const std::filesystem::path script = Os::FsPath(Text::DataDirectory()) / "kwin" / "zaviria-activate.js";
    std::error_code ec;
    std::filesystem::create_directories(script.parent_path(), ec);
    {
        std::ofstream out(script, std::ios::trunc);
        out << "for (const w of workspace.windowList()) {\n"
               "    if (!w.normalWindow || String(w.resourceClass || '').toLowerCase().indexOf('" << clean << "') < 0) continue;\n"
               "    if (w.minimized) w.minimized = false;\n"
               "    workspace.activeWindow = w;\n"
               "    break;\n"
               "}\n";
    }
    sd_bus* bus = nullptr;
    if (sd_bus_open_user(&bus) < 0) return false;
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;
    sd_bus_call_method(bus, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "unloadScript", &err, nullptr, "s", "zaviria-activate");
    sd_bus_error_free(&err);
    bool ok = false;
    if (sd_bus_call_method(bus, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "loadScript", &err, &reply, "ss", script.c_str(), "zaviria-activate") >= 0) {
        sd_bus_message_unref(reply);
        sd_bus_error_free(&err);
        ok = sd_bus_call_method(bus, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "start", &err, nullptr, "") >= 0;
    }
    sd_bus_error_free(&err);
    sd_bus_unref(bus);
    for (int i = 0; ok && i < 20; ++i) { // ждём, пока KWin переключит окно (скрипт KWin сообщит новую активную программу)
        if (ActiveApp().find(clean) != std::string::npos) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return ActiveApp().find(clean) != std::string::npos;
}

bool KeyBinds::Press(const std::string& combo) {
    static const std::pair<const char*, int> kNames[] = { { "ctrl", KEY_LEFTCTRL }, { "shift", KEY_LEFTSHIFT }, { "alt", KEY_LEFTALT },
        { "esc", KEY_ESC }, { "enter", KEY_ENTER }, { "insert", KEY_INSERT }, { "backspace", KEY_BACKSPACE }, { "tab", KEY_TAB },
        { "up", KEY_UP }, { "down", KEY_DOWN }, { "space", KEY_SPACE }, { "a", KEY_A }, { "f", KEY_F }, { "k", KEY_K }, { "v", KEY_V } };
    std::vector<int> keys;
    size_t from = 0;
    while (from <= combo.size()) {
        const size_t plus = combo.find('+', from);
        const std::string part = combo.substr(from, plus == std::string::npos ? std::string::npos : plus - from);
        const auto it = std::find_if(std::begin(kNames), std::end(kNames), [&](const auto& n) { return part == n.first; });
        if (it == std::end(kNames)) return false;
        keys.push_back(it->second);
        if (plus == std::string::npos) break;
        from = plus + 1;
    }
    static std::mutex pressMutex;
    std::lock_guard lock(pressMutex);
    if (keys.empty() || !OpenUinput()) return false;
    static bool fresh = true; // новое устройство система подхватывает не сразу — первое нажатие иначе теряется
    if (fresh) { fresh = false; std::this_thread::sleep_for(std::chrono::milliseconds(300)); }
    for (const int k : keys) { Emit(EV_KEY, k, 1); Emit(EV_SYN, SYN_REPORT, 0); std::this_thread::sleep_for(std::chrono::milliseconds(12)); }
    for (auto k = keys.rbegin(); k != keys.rend(); ++k) { Emit(EV_KEY, *k, 0); Emit(EV_SYN, SYN_REPORT, 0); std::this_thread::sleep_for(std::chrono::milliseconds(12)); }
    return true;
}

bool KeyBinds::Paste(const std::string& text) {
    if (text.empty()) return true;
    std::string old; // текст, который был в буфере, — вернём после вставки
    if (FILE* p = popen("wl-paste --no-newline --type text 2>/dev/null", "r")) {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, p)) > 0 && old.size() < (1u << 20)) old.append(buf, n);
        pclose(p);
    }
    if (!Desktop::Run({ "wl-copy", "--", text })) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    const bool ok = Press("shift+insert"); // вставка, не зависящая от раскладки (Ctrl+V на русской — это «Ctrl+М»)
    std::thread([old] {
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        if (!old.empty()) Desktop::Run({ "wl-copy", "--", old }); // в буфере была картинка или ничего — не трогаем
    }).detach();
    return ok;
}
void KeyBinds::RequestAccess() {
    std::thread([] {
        // доступ к клавиатуре, мыши и uinput — только у того, кто сейчас сидит за компьютером (uaccess), не у всех
        const char* cmd =
            "pkexec sh -c 'printf \"%s\\n\" "
            "\"# ZAVIRIA: особые клавиши и круговое меню по колёсику. Удалить файл — и доступа снова нет\" "
            "\"SUBSYSTEM==\\\"input\\\", KERNEL==\\\"event*\\\", TAG+=\\\"uaccess\\\"\" "
            "\"KERNEL==\\\"uinput\\\", SUBSYSTEM==\\\"misc\\\", TAG+=\\\"uaccess\\\", OPTIONS+=\\\"static_node=uinput\\\"\" "
            "> /etc/udev/rules.d/70-zaviria-input.rules && udevadm control --reload-rules && "
            "udevadm trigger --subsystem-match=input --action=change && udevadm trigger --subsystem-match=misc --action=change'";
        const int r = std::system(cmd);
        Log::Write(r == 0 ? "особые клавиши: доступ выдан" : "особые клавиши: доступ не выдан (отменили или нет pkexec)");
    }).detach();
}
