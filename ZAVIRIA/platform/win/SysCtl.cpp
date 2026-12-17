// Системные регуляторы в Windows: яркость — WMI (встроенный экран) или DDC/CI (внешний монитор), микрофон — Core Audio,
// Wi‑Fi и Bluetooth — Windows.Devices.Radios (если Windows разрешит обычной программе; иначе — страница настроек).
// У ночного света и «Не беспокоить» в Windows нет открытого способа переключить — щелчок открывает их настройки.
#include "../../app/SysCtl.h"
#include "../../app/Com.h"
#include "../../app/Log.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <wbemidl.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Radios.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "dxva2.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "windowsapp.lib") // C++/WinRT: Windows.Devices.Radios

namespace {
    std::mutex g_mutex;

    // ---------------------------------------------------------------- яркость: WMI (ноутбук)
    struct Bstr {
        BSTR s;
        explicit Bstr(const wchar_t* text) : s(SysAllocString(text)) {}
        ~Bstr() { if (s) SysFreeString(s); }
        Bstr(const Bstr&) = delete;
        Bstr& operator=(const Bstr&) = delete;
    };
    bool WmiConnect(Com<IWbemServices>& svc) {
        Com<IWbemLocator> loc;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, reinterpret_cast<void**>(&loc))) || !loc) return false;
        Bstr ns(L"ROOT\\WMI");
        if (FAILED(loc->ConnectServer(ns.s, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc)) || !svc) return false;
        CoSetProxyBlanket(svc.p, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        return true;
    }
    bool WmiFirst(IWbemServices* svc, const wchar_t* query, Com<IWbemClassObject>& obj) {
        Bstr lang(L"WQL"), q(query);
        Com<IEnumWbemClassObject> en;
        if (FAILED(svc->ExecQuery(lang.s, q.s, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) || !en) return false;
        ULONG got = 0;
        return SUCCEEDED(en->Next(3000, 1, &obj, &got)) && got == 1 && obj;
    }
    int WmiGet() {
        ComScope com;
        Com<IWbemServices> svc;
        Com<IWbemClassObject> obj;
        if (!WmiConnect(svc) || !WmiFirst(svc.p, L"SELECT CurrentBrightness FROM WmiMonitorBrightness", obj)) return -1;
        VARIANT v;
        VariantInit(&v);
        int level = -1;
        if (SUCCEEDED(obj->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr))) {
            if (v.vt == VT_UI1) level = v.bVal;
            else if (v.vt == VT_I4) level = v.lVal;
        }
        VariantClear(&v);
        return level;
    }
    bool WmiSet(int percent) {
        ComScope com;
        Com<IWbemServices> svc;
        Com<IWbemClassObject> obj, cls, inSig, args;
        if (!WmiConnect(svc) || !WmiFirst(svc.p, L"SELECT * FROM WmiMonitorBrightnessMethods", obj)) return false;
        VARIANT path;
        VariantInit(&path);
        if (FAILED(obj->Get(L"__PATH", 0, &path, nullptr, nullptr)) || path.vt != VT_BSTR) { VariantClear(&path); return false; }
        Bstr clsName(L"WmiMonitorBrightnessMethods"), method(L"WmiSetBrightness");
        bool ok = SUCCEEDED(svc->GetObject(clsName.s, 0, nullptr, &cls, nullptr)) && cls &&
                  SUCCEEDED(cls->GetMethod(method.s, 0, &inSig, nullptr)) && inSig && SUCCEEDED(inSig->SpawnInstance(0, &args)) && args;
        if (ok) {
            VARIANT timeout, level;
            VariantInit(&timeout);
            VariantInit(&level);
            timeout.vt = VT_I4; timeout.lVal = 1;
            level.vt = VT_UI1; level.bVal = static_cast<BYTE>(percent);
            ok = SUCCEEDED(args->Put(L"Timeout", 0, &timeout, 0)) && SUCCEEDED(args->Put(L"Brightness", 0, &level, 0)) &&
                 SUCCEEDED(svc->ExecMethod(path.bstrVal, method.s, 0, nullptr, args.p, nullptr, nullptr));
        }
        VariantClear(&path);
        return ok;
    }

    // ---------------------------------------------------------------- яркость: внешний монитор (DDC/CI)
    template <class F> bool WithMonitor(F f) {
        const HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        DWORD n = 0;
        if (!GetNumberOfPhysicalMonitorsFromHMONITOR(mon, &n) || n == 0) return false;
        std::vector<PHYSICAL_MONITOR> list(n);
        if (!GetPhysicalMonitorsFromHMONITOR(mon, n, list.data())) return false;
        const bool ok = f(list[0].hPhysicalMonitor);
        DestroyPhysicalMonitors(n, list.data());
        return ok;
    }
    int DdcGet() {
        int level = -1;
        WithMonitor([&](HANDLE h) {
            DWORD mn = 0, cur = 0, mx = 0;
            if (!GetMonitorBrightness(h, &mn, &cur, &mx) || mx <= mn) return false;
            level = static_cast<int>(std::lround((cur - mn) * 100.0 / (mx - mn)));
            return true;
        });
        return level;
    }
    bool DdcSet(int percent) {
        return WithMonitor([&](HANDLE h) {
            DWORD mn = 0, cur = 0, mx = 0;
            if (!GetMonitorBrightness(h, &mn, &cur, &mx) || mx <= mn) return false;
            return SetMonitorBrightness(h, mn + static_cast<DWORD>(std::lround((mx - mn) * percent / 100.0))) != FALSE;
        });
    }
    int g_brightnessWay = 0; // 0 — не знаем, 1 — WMI, 2 — DDC/CI, -1 — нет

    // ---------------------------------------------------------------- микрофон
    template <class F> bool WithMic(F f) {
        ComScope com;
        Com<IMMDeviceEnumerator> devices;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&devices))) || !devices) return false;
        Com<IMMDevice> device;
        if (FAILED(devices->GetDefaultAudioEndpoint(eCapture, eConsole, &device)) || !device) return false;
        Com<IAudioEndpointVolume> volume;
        if (FAILED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&volume))) || !volume) return false;
        return f(volume.p);
    }

    // ---------------------------------------------------------------- Wi‑Fi и Bluetooth (WinRT — в своём потоке MTA)
    using namespace winrt::Windows::Devices::Radios;
    template <class F> void InMta(F f) {
        std::thread([&] {
            try { winrt::init_apartment(winrt::apartment_type::multi_threaded); f(); } catch (...) {}
            winrt::uninit_apartment();
        }).join();
    }
    int g_radioAccess = -1; // -1 — не спрашивали, 0 — Windows не разрешила, 1 — можно
    std::optional<Radio> FindRadio(RadioKind kind) {
        for (const Radio& r : Radio::GetRadiosAsync().get())
            if (r.Kind() == kind) return r;
        return std::nullopt;
    }
    RadioKind KindOf(SysCtl::Kind k) { return k == SysCtl::Kind::Wifi ? RadioKind::WiFi : RadioKind::Bluetooth; }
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
        int level = -1;
        if (g_brightnessWay >= 0 && g_brightnessWay != 2) { level = WmiGet(); if (level >= 0) g_brightnessWay = 1; }
        if (level < 0 && g_brightnessWay != 1) { level = DdcGet(); if (level >= 0) g_brightnessWay = 2; }
        if (level < 0) { if (g_brightnessWay == 0) g_brightnessWay = -1; break; }
        i.available = i.hasLevel = i.on = true;
        i.level = std::clamp(level, 0, 100);
        break;
    }
    case Kind::Mic:
        WithMic([&](IAudioEndpointVolume* v) {
            float level = 0;
            BOOL muted = FALSE;
            if (FAILED(v->GetMasterVolumeLevelScalar(&level)) || FAILED(v->GetMute(&muted))) return false;
            i.available = i.hasLevel = i.canToggle = true;
            i.level = std::clamp(static_cast<int>(std::lround(level * 100)), 0, 100);
            i.on = !muted;
            return true;
        });
        break;
    case Kind::Wifi:
    case Kind::Bluetooth:
        InMta([&] {
            if (g_radioAccess < 0) g_radioAccess = Radio::RequestAccessAsync().get() == RadioAccessStatus::Allowed ? 1 : 0;
            if (const auto r = FindRadio(KindOf(k))) {
                i.available = true;
                i.on = r->State() == RadioState::On;
                i.canToggle = g_radioAccess == 1 && r->State() != RadioState::Disabled;
            }
        });
        if (!i.available && g_radioAccess != 1) { i.available = true; i.canToggle = false; } // Windows не показала радио — пусть щелчок откроет настройки
        break;
    case Kind::NightLight:
    case Kind::Dnd:
        i.available = true; // открытого способа переключить нет — щелчок открывает настройки
        break;
    default: break;
    }
    return i;
}

bool SysCtl::SetLevel(Kind k, int percent) {
    percent = std::clamp(percent, 0, 100);
    std::lock_guard lock(g_mutex);
    if (k == Kind::Brightness) {
        if (g_brightnessWay == 2) return DdcSet(percent);
        if (WmiSet(percent)) { g_brightnessWay = 1; return true; }
        return DdcSet(percent);
    }
    if (k == Kind::Mic)
        return WithMic([&](IAudioEndpointVolume* v) { return SUCCEEDED(v->SetMasterVolumeLevelScalar(percent / 100.0f, nullptr)); });
    return false;
}

bool SysCtl::Toggle(Kind k) {
    const Info now = Read(k);
    if (!now.available || !now.canToggle) { OpenSettings(k); return false; }
    std::lock_guard lock(g_mutex);
    if (k == Kind::Mic) return WithMic([&](IAudioEndpointVolume* v) { return SUCCEEDED(v->SetMute(now.on ? TRUE : FALSE, nullptr)); });
    if (k == Kind::Wifi || k == Kind::Bluetooth) {
        bool ok = false;
        InMta([&] {
            if (const auto r = FindRadio(KindOf(k))) ok = r->SetStateAsync(now.on ? RadioState::Off : RadioState::On).get() == RadioAccessStatus::Allowed;
        });
        if (!ok) Log::Write(std::string("система: Windows не дала переключить ") + Name(k));
        return ok;
    }
    return false;
}

void SysCtl::OpenSettings(Kind k) {
    const wchar_t* page = nullptr;
    switch (k) {
    case Kind::Brightness: page = L"ms-settings:display"; break;
    case Kind::Mic: page = L"ms-settings:sound"; break;
    case Kind::Wifi: page = L"ms-settings:network-wifi"; break;
    case Kind::Bluetooth: page = L"ms-settings:bluetooth"; break;
    case Kind::NightLight: page = L"ms-settings:nightlight"; break;
    case Kind::Dnd: page = L"ms-settings:notifications"; break;
    default: return;
    }
    ShellExecuteW(nullptr, L"open", page, nullptr, nullptr, SW_SHOWNORMAL);
}
