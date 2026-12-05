#include "AudioDevices.h"

#include "Log.h"
#include "TextUtils.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <devicetopology.h>
#include <setupapi.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace {
    const PROPERTYKEY kFriendlyName = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };
    const PROPERTYKEY kFormFactor = { { 0x1da5d803, 0xd492, 0x4edd, { 0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e } }, 0 };

    // контейнер устройства у выхода звука — по нему находим узел Bluetooth с зарядом
    const PROPERTYKEY kContainerId = { { 0x8c7ed206, 0x3f8a, 0x4827, { 0xb3, 0xab, 0xae, 0x9e, 0x1f, 0xae, 0xfc, 0x6c } }, 2 };
    // заряд, который Windows показывает в «Bluetooth и устройства» (Windows 10 2004+), байт 0…100
    const DEVPROPKEY kBtBattery = { { 0x104ea319, 0x6ee2, 0x4701, { 0xbd, 0x47, 0x8d, 0xdb, 0xf4, 0x25, 0xbb, 0xe5 } }, 2 };

    const GUID kNoContainer = { 0x00000000, 0x0000, 0x0000, { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff } }; // встроенные устройства
    const DEVPROPKEY kDevContainer = { { 0x8c7ed206, 0x3f8a, 0x4827, { 0xb3, 0xab, 0xae, 0x9e, 0x1f, 0xae, 0xfc, 0x6c } }, 2 }; // DEVPKEY_Device_ContainerId
    std::mutex g_curMutex;
    AudioDevices::Output g_cur;

    int BatteryOf(const GUID& container) {
        const HDEVINFO set = SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
        if (set == INVALID_HANDLE_VALUE) return -1;
        int best = -1;
        SP_DEVINFO_DATA d{ sizeof(d) };
        for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); ++i) {
            DEVPROPTYPE type = 0;
            GUID c{};
            if (!SetupDiGetDevicePropertyW(set, &d, &kDevContainer, &type, reinterpret_cast<PBYTE>(&c), sizeof(c), nullptr, 0) || type != DEVPROP_TYPE_GUID || c != container) continue;
            BYTE pct = 0;
            if (SetupDiGetDevicePropertyW(set, &d, &kBtBattery, &type, &pct, sizeof(pct), nullptr, 0) && type == DEVPROP_TYPE_BYTE && pct <= 100)
                best = (std::max)(best, static_cast<int>(pct));
        }
        SetupDiDestroyDeviceInfoList(set);
        return best;
    }

    struct Raw { std::wstring id; bool connected = false; bool isDefault = false; ULONGLONG at = 0; };

    std::mutex g_mutex;
    std::condition_variable g_cv;
    std::deque<Raw> g_raw;                  // из обратных вызовов Windows — разбираем в своём потоке
    std::deque<AudioDevices::Event> g_out;  // готовые события для островка
    std::atomic<bool> g_stop{ false };

    void PushRaw(const wchar_t* id, bool connected, bool isDefault) {
        if (!id) return;
        {
            std::lock_guard lock(g_mutex);
            if (g_raw.size() > 64) g_raw.pop_front();
            g_raw.push_back({ id, connected, isDefault, GetTickCount64() });
        }
        g_cv.notify_one();
    }

    // Обратные вызовы приходят в потоке Windows: ничего не делаем, только кладём в очередь
    class Client final : public IMMNotificationClient {
    public:
        ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
        ULONG STDMETHODCALLTYPE Release() override { const ULONG r = --refs_; if (!r) delete this; return r; }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
            if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) { *out = static_cast<IMMNotificationClient*>(this); AddRef(); return S_OK; }
            *out = nullptr;
            return E_NOINTERFACE;
        }
        HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR id, DWORD state) override {
            if (state == DEVICE_STATE_ACTIVE) PushRaw(id, true, false);
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR id) override {
            if (flow == eRender && role == eConsole) PushRaw(id, false, true);
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
    private:
        std::atomic<ULONG> refs_{ 1 };
    };

    template <class T> void Free(T*& p) { if (p) { p->Release(); p = nullptr; } }

    // Bluetooth: у драйвера, к которому подключён выход, в имени «bthenum» / «bthhfenum» / «bthledevice»
    bool IsBluetooth(IMMDevice* dev) {
        IDeviceTopology* topo = nullptr;
        IConnector* conn = nullptr, * other = nullptr;
        IPart* part = nullptr;
        IDeviceTopology* otherTopo = nullptr;
        bool bt = false;
        if (SUCCEEDED(dev->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&topo))) &&
            SUCCEEDED(topo->GetConnector(0, &conn)) && SUCCEEDED(conn->GetConnectedTo(&other)) &&
            SUCCEEDED(other->QueryInterface(__uuidof(IPart), reinterpret_cast<void**>(&part))) &&
            SUCCEEDED(part->GetTopologyObject(&otherTopo))) {
            LPWSTR id = nullptr;
            if (SUCCEEDED(otherTopo->GetDeviceId(&id)) && id) {
                std::wstring s = id;
                CoTaskMemFree(id);
                std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
                bt = s.find(L"bthenum") != std::wstring::npos || s.find(L"bthhfenum") != std::wstring::npos || s.find(L"bthledevice") != std::wstring::npos;
            }
        }
        Free(otherTopo); Free(part); Free(other); Free(conn); Free(topo);
        return bt;
    }

    bool Describe(IMMDeviceEnumerator* en, const std::wstring& id, AudioDevices::Event& e) {
        IMMDevice* dev = nullptr;
        if (FAILED(en->GetDevice(id.c_str(), &dev)) || !dev) return false;
        bool ok = false;
        IMMEndpoint* ep = nullptr;
        EDataFlow flow = eCapture;
        if (SUCCEEDED(dev->QueryInterface(__uuidof(IMMEndpoint), reinterpret_cast<void**>(&ep))) && SUCCEEDED(ep->GetDataFlow(&flow)) && flow == eRender) {
            IPropertyStore* props = nullptr;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props))) {
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(props->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) e.name = v.pwszVal;
                PropVariantClear(&v);
                UINT ff = 10;
                if (SUCCEEDED(props->GetValue(kFormFactor, &v)) && v.vt == VT_UI4) ff = v.ulVal;
                PropVariantClear(&v);
                props->Release();
                using K = AudioDevices::Kind;
                e.kind = ff == 1 ? K::Speakers : ff == 3 ? K::Headphones : ff == 5 || ff == 6 ? K::Headset : ff == 9 ? K::Display : K::Other;
                e.bluetooth = IsBluetooth(dev);
                if (e.kind == K::Other && e.name.find(L"USB") != std::wstring::npos) e.kind = K::Usb;
                ok = !e.name.empty();
            }
        }
        Free(ep);
        dev->Release();
        return ok;
    }

    void RefreshCurrent(IMMDeviceEnumerator* en) {
        AudioDevices::Output o;
        IMMDevice* dev = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev) {
            LPWSTR id = nullptr;
            AudioDevices::Event e;
            if (SUCCEEDED(dev->GetId(&id)) && id) {
                if (Describe(en, id, e)) { o.name = e.name; o.kind = e.kind; o.bluetooth = e.bluetooth; }
                CoTaskMemFree(id);
            }
            IPropertyStore* props = nullptr;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props))) {
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(props->GetValue(kContainerId, &v)) && v.vt == VT_CLSID && v.puuid && !IsEqualGUID(*v.puuid, kNoContainer)) o.battery = BatteryOf(*v.puuid);
                PropVariantClear(&v);
                props->Release();
            }
            dev->Release();
        }
        std::lock_guard lock(g_curMutex);
        g_cur = std::move(o);
    }

    void Worker() {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
        IMMDeviceEnumerator* en = nullptr;
        Client* client = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en)))) {
            client = new Client();
            if (FAILED(en->RegisterEndpointNotificationCallback(client))) Free(client);
        }
        std::wstring lastDefault;
        ULONGLONG lastDefaultAt = 0;
        if (en) RefreshCurrent(en);
        while (en && client && !g_stop) {
            std::vector<Raw> batch;
            {
                std::unique_lock lock(g_mutex);
                if (!g_cv.wait_for(lock, std::chrono::seconds(30), [] { return g_stop || !g_raw.empty(); })) {
                    lock.unlock();
                    RefreshCurrent(en); // заряд меняется медленно — раз в 30 с хватает
                    continue;
                }
                if (g_stop) break;
                // подключение и смена основного устройства приходят друг за другом — ждём немного и склеиваем
                lock.unlock();
                std::this_thread::sleep_for(std::chrono::milliseconds(700));
                lock.lock();
                batch.assign(g_raw.begin(), g_raw.end());
                g_raw.clear();
            }
            std::vector<Raw> merged;
            for (const auto& r : batch) {
                auto it = std::find_if(merged.begin(), merged.end(), [&](const Raw& m) { return m.id == r.id; });
                if (it == merged.end()) merged.push_back(r);
                else { it->connected |= r.connected; it->isDefault |= r.isDefault; }
            }
            for (const auto& r : merged) {
                if (r.isDefault && !r.connected && r.id == lastDefault && GetTickCount64() - lastDefaultAt < 3000) continue; // повтор
                AudioDevices::Event e;
                if (!Describe(en, r.id, e)) continue; // микрофон или устройство уже пропало
                e.connected = r.connected;
                e.isDefault = r.isDefault;
                if (r.isDefault) { lastDefault = r.id; lastDefaultAt = GetTickCount64(); }
                Log::Write("звук: " + Text::ToUtf8(e.name) + (e.bluetooth ? " (bluetooth)" : "") + (e.connected ? ", подключено" : "") + (e.isDefault ? ", теперь основное" : ""));
                std::lock_guard lock(g_mutex);
                if (g_out.size() > 8) g_out.pop_front();
                g_out.push_back(std::move(e));
            }
            RefreshCurrent(en);
        }
        if (en && client) en->UnregisterEndpointNotificationCallback(client);
        Free(client);
        Free(en);
        CoUninitialize();
    }
}

void AudioDevices::Start() {
    static std::atomic<bool> started{ false };
    if (started.exchange(true)) return;
    g_stop = false;
    std::thread(Worker).detach(); // отпущен: глобальный joinable std::thread при выходе вызвал бы std::terminate
}

void AudioDevices::Stop() {
    g_stop = true;
    g_cv.notify_all();
}

AudioDevices::Output AudioDevices::Current() {
    std::lock_guard lock(g_curMutex);
    return g_cur;
}

bool AudioDevices::Poll(Event& out) {
    std::lock_guard lock(g_mutex);
    if (g_out.empty()) return false;
    out = std::move(g_out.front());
    g_out.pop_front();
    return true;
}
