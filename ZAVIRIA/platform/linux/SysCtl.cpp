// Системные регуляторы в Linux (KDE Plasma 6): яркость — org.kde.ScreenBrightness, ночной свет — KWin,
// «Не беспокоить» — запрет уведомлений org.freedesktop.Notifications, Wi‑Fi — NetworkManager, Bluetooth — BlueZ,
// микрофон — wpctl (PipeWire). Запреты ночного света и уведомлений держатся, пока жива программа (своё соединение D-Bus).
#include "SysCtl.h"

#include "Log.h"
#include "../Desktop.h"

#include <systemd/sd-bus.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {
    std::mutex g_mutex;
    sd_bus* g_user = nullptr;   // постоянные соединения: на них держатся запреты (ночной свет, уведомления)
    sd_bus* g_system = nullptr;
    uint32_t g_nightCookie = 0, g_dndCookie = 0;

    sd_bus* User() { if (!g_user && sd_bus_open_user(&g_user) < 0) g_user = nullptr; return g_user; }
    sd_bus* System() { if (!g_system && sd_bus_open_system(&g_system) < 0) g_system = nullptr; return g_system; }

    bool GetBool(sd_bus* bus, const char* dest, const char* path, const char* iface, const char* prop, bool& out) {
        if (!bus) return false;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        int v = 0;
        const int r = sd_bus_get_property_trivial(bus, dest, path, iface, prop, &err, 'b', &v);
        sd_bus_error_free(&err);
        if (r < 0) return false;
        out = v != 0;
        return true;
    }
    bool GetInt(sd_bus* bus, const char* dest, const char* path, const char* iface, const char* prop, int& out) {
        if (!bus) return false;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        int32_t v = 0;
        const int r = sd_bus_get_property_trivial(bus, dest, path, iface, prop, &err, 'i', &v);
        sd_bus_error_free(&err);
        if (r < 0) return false;
        out = v;
        return true;
    }
    bool SetBool(sd_bus* bus, const char* dest, const char* path, const char* iface, const char* prop, bool value) {
        if (!bus) return false;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        const int r = sd_bus_set_property(bus, dest, path, iface, prop, &err, "b", static_cast<int>(value));
        if (r < 0) Log::Write(std::string("система: не получилось поменять ") + prop + " — " + (err.message ? err.message : "?"));
        sd_bus_error_free(&err);
        return r >= 0;
    }

    // ---------------------------------------------------------------- яркость: встроенный экран, иначе первый
    std::string BrightnessPath() {
        sd_bus* bus = User();
        if (!bus) return {};
        sd_bus_error err = SD_BUS_ERROR_NULL;
        char** names = nullptr;
        const int r = sd_bus_get_property_strv(bus, "org.kde.ScreenBrightness", "/org/kde/ScreenBrightness", "org.kde.ScreenBrightness", "DisplaysDBusNames", &err, &names);
        sd_bus_error_free(&err);
        if (r < 0 || !names) return {};
        std::string first, internal;
        for (char** n = names; *n; ++n) {
            const std::string path = std::string("/org/kde/ScreenBrightness/") + *n;
            if (first.empty()) first = path;
            bool isInternal = false;
            if (internal.empty() && GetBool(bus, "org.kde.ScreenBrightness", path.c_str(), "org.kde.ScreenBrightness.Display", "IsInternal", isInternal) && isInternal) internal = path;
            free(*n);
        }
        free(names);
        return internal.empty() ? first : internal;
    }

    // ---------------------------------------------------------------- микрофон через wpctl
    bool MicRead(int& level, bool& muted) {
        FILE* p = popen("wpctl get-volume @DEFAULT_AUDIO_SOURCE@ 2>/dev/null", "r");
        if (!p) return false;
        char buf[128] = {};
        const bool got = fgets(buf, sizeof buf, p) != nullptr;
        pclose(p);
        double v = -1;
        if (!got || std::sscanf(buf, "Volume: %lf", &v) != 1 || v < 0) return false;
        level = std::clamp(static_cast<int>(std::lround(v * 100)), 0, 100);
        muted = std::strstr(buf, "MUTED") != nullptr;
        return true;
    }

    // ---------------------------------------------------------------- запрет (ночной свет, уведомления): один на программу
    bool Inhibit(bool on, const char* dest, const char* path, const char* iface, bool notifications, uint32_t& cookie) {
        sd_bus* bus = User();
        if (!bus) return false;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message* reply = nullptr;
        int r;
        if (on) {
            if (cookie) return true;
            r = notifications ? sd_bus_call_method(bus, dest, path, iface, "Inhibit", &err, &reply, "ssa{sv}", "zaviria", "Круговое меню", 0)
                              : sd_bus_call_method(bus, dest, path, iface, "inhibit", &err, &reply, "");
            if (r >= 0) r = sd_bus_message_read(reply, "u", &cookie);
        } else {
            if (!cookie) return true;
            r = sd_bus_call_method(bus, dest, path, iface, notifications ? "UnInhibit" : "uninhibit", &err, nullptr, "u", cookie);
            cookie = 0;
        }
        if (r < 0) Log::Write(std::string("система: запрет не сработал — ") + (err.message ? err.message : "?"));
        sd_bus_message_unref(reply);
        sd_bus_error_free(&err);
        return r >= 0;
    }
    bool HasMethod(const char* dest, const char* path, const char* method) {
        sd_bus* bus = User();
        if (!bus) return false;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message* reply = nullptr;
        bool has = false;
        if (sd_bus_call_method(bus, dest, path, "org.freedesktop.DBus.Introspectable", "Introspect", &err, &reply, "") >= 0) {
            const char* xml = nullptr;
            if (sd_bus_message_read(reply, "s", &xml) >= 0 && xml) has = std::strstr(xml, (std::string("name=\"") + method + "\"").c_str()) != nullptr;
        }
        sd_bus_message_unref(reply);
        sd_bus_error_free(&err);
        return has;
    }
}

SysCtl::Kind SysCtl::FromName(const std::string& n) {
    if (n == "brightness") return Kind::Brightness;
    if (n == "mic") return Kind::Mic;
    if (n == "wifi") return Kind::Wifi;
    if (n == "bluetooth") return Kind::Bluetooth;
    if (n == "nightlight") return Kind::NightLight;
    if (n == "dnd") return Kind::Dnd;
    return Kind::None;
}
const char* SysCtl::Name(Kind k) {
    switch (k) {
    case Kind::Brightness: return "brightness";
    case Kind::Mic: return "mic";
    case Kind::Wifi: return "wifi";
    case Kind::Bluetooth: return "bluetooth";
    case Kind::NightLight: return "nightlight";
    case Kind::Dnd: return "dnd";
    default: return "";
    }
}
const char* SysCtl::Title(Kind k) {
    switch (k) {
    case Kind::Brightness: return "Яркость";
    case Kind::Mic: return "Микрофон";
    case Kind::Wifi: return "Wi‑Fi";
    case Kind::Bluetooth: return "Bluetooth";
    case Kind::NightLight: return "Ночной свет";
    case Kind::Dnd: return "Не беспокоить";
    default: return "";
    }
}

SysCtl::Info SysCtl::Read(Kind k) {
    std::lock_guard lock(g_mutex);
    Info i;
    switch (k) {
    case Kind::Brightness: {
        const std::string path = BrightnessPath();
        int now = 0, max = 0;
        if (path.empty() || !GetInt(User(), "org.kde.ScreenBrightness", path.c_str(), "org.kde.ScreenBrightness.Display", "Brightness", now) ||
            !GetInt(User(), "org.kde.ScreenBrightness", path.c_str(), "org.kde.ScreenBrightness.Display", "MaxBrightness", max) || max <= 0) break;
        i.available = i.hasLevel = true;
        i.level = std::clamp(static_cast<int>(std::lround(now * 100.0 / max)), 0, 100);
        i.on = true;
        break;
    }
    case Kind::Mic: {
        bool muted = false;
        if (!MicRead(i.level, muted)) break;
        i.available = i.hasLevel = i.canToggle = true;
        i.on = !muted;
        break;
    }
    case Kind::Wifi: {
        bool hw = true;
        if (!GetBool(System(), "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager", "WirelessEnabled", i.on)) break;
        GetBool(System(), "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager", "WirelessHardwareEnabled", hw);
        i.available = true;
        i.canToggle = hw; // выключено кнопкой на корпусе — программно не включить
        break;
    }
    case Kind::Bluetooth:
        if (!GetBool(System(), "org.bluez", "/org/bluez/hci0", "org.bluez.Adapter1", "Powered", i.on)) break;
        i.available = i.canToggle = true;
        break;
    case Kind::NightLight: {
        bool available = false, enabled = false, running = false;
        if (!GetBool(User(), "org.kde.KWin", "/org/kde/KWin/NightLight", "org.kde.KWin.NightLight", "available", available) || !available) break;
        GetBool(User(), "org.kde.KWin", "/org/kde/KWin/NightLight", "org.kde.KWin.NightLight", "enabled", enabled);
        GetBool(User(), "org.kde.KWin", "/org/kde/KWin/NightLight", "org.kde.KWin.NightLight", "running", running);
        i.available = true;
        i.canToggle = enabled; // выключен в настройках совсем — щелчок откроет их
        i.on = enabled && running && g_nightCookie == 0;
        break;
    }
    case Kind::Dnd: {
        static int s_has = -1; // есть ли запрет у того, кто показывает уведомления (Plasma — есть)
        if (s_has < 0) s_has = HasMethod("org.freedesktop.Notifications", "/org/freedesktop/Notifications", "Inhibit") ? 1 : 0;
        if (!s_has) break;
        bool inhibited = g_dndCookie != 0;
        GetBool(User(), "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Inhibited", inhibited);
        i.available = i.canToggle = true;
        i.on = inhibited;
        break;
    }
    default: break;
    }
    return i;
}

bool SysCtl::SetLevel(Kind k, int percent) {
    percent = std::clamp(percent, 0, 100);
    std::lock_guard lock(g_mutex);
    if (k == Kind::Brightness) {
        const std::string path = BrightnessPath();
        int max = 0;
        if (path.empty() || !GetInt(User(), "org.kde.ScreenBrightness", path.c_str(), "org.kde.ScreenBrightness.Display", "MaxBrightness", max) || max <= 0) return false;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        const int value = std::max(1, static_cast<int>(std::lround(max * percent / 100.0))); // ноль — чёрный экран
        const int r = sd_bus_call_method(User(), "org.kde.ScreenBrightness", path.c_str(), "org.kde.ScreenBrightness.Display", "SetBrightness", &err, nullptr, "iu", value, 0u);
        sd_bus_error_free(&err);
        return r >= 0;
    }
    if (k == Kind::Mic) {
        const std::string level = std::to_string(percent) + "%";
        return Desktop::Run({ "wpctl", "set-volume", "@DEFAULT_AUDIO_SOURCE@", level });
    }
    return false;
}

bool SysCtl::Toggle(Kind k) {
    const Info now = Read(k);
    if (!now.available || !now.canToggle) { OpenSettings(k); return false; }
    std::lock_guard lock(g_mutex);
    switch (k) {
    case Kind::Mic: return Desktop::Run({ "wpctl", "set-mute", "@DEFAULT_AUDIO_SOURCE@", "toggle" });
    case Kind::Wifi: return SetBool(System(), "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager", "WirelessEnabled", !now.on);
    case Kind::Bluetooth: return SetBool(System(), "org.bluez", "/org/bluez/hci0", "org.bluez.Adapter1", "Powered", !now.on);
    case Kind::NightLight:
        if (!now.on && g_nightCookie == 0) break; // днём ночной свет и так не горит — включить его можно только в настройках
        return Inhibit(now.on, "org.kde.KWin", "/org/kde/KWin/NightLight", "org.kde.KWin.NightLight", false, g_nightCookie);
    case Kind::Dnd: return Inhibit(!now.on, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", true, g_dndCookie);
    default: return false;
    }
    g_mutex.unlock();
    OpenSettings(k);
    g_mutex.lock();
    return false;
}

void SysCtl::OpenSettings(Kind k) {
    const char* kcm = nullptr;
    switch (k) {
    case Kind::Brightness: kcm = "kcm_powerdevilprofilesconfig"; break;
    case Kind::Mic: kcm = "kcm_pulseaudio"; break;
    case Kind::Wifi: kcm = "kcm_networkmanagement"; break;
    case Kind::Bluetooth: kcm = "kcm_bluetooth"; break;
    case Kind::NightLight: kcm = "kcm_nightlight"; break;
    case Kind::Dnd: kcm = "kcm_notifications"; break;
    default: return;
    }
    Desktop::Run({ "systemsettings", kcm });
}
