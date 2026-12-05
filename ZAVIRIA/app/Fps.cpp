#include "Fps.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#include <dwmapi.h>
#include <shellapi.h>
#pragma comment(lib, "dwmapi.lib")

#include <algorithm>
#include <atomic>
#include <deque>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "TextUtils.h"

namespace {
    // Microsoft-Windows-DXGI и Microsoft-Windows-D3D9: событие Present_Start
    const GUID kDxgi = { 0xCA11C036, 0x0102, 0x4A2D, { 0xA6, 0xAD, 0xF0, 0x3C, 0xFE, 0xD5, 0xD3, 0xC9 } };
    const GUID kD3d9 = { 0x783ACA0A, 0x790E, 0x4D7F, { 0x84, 0x51, 0xAA, 0x85, 0x05, 0x11, 0xC6, 0xB9 } };
    constexpr USHORT kDxgiPresent = 42, kD3d9Present = 1;
    const wchar_t* kSession = L"ZAVIRIA FPS";

    std::atomic<bool> g_started{ false };
    std::atomic<int> g_state{ static_cast<int>(Fps::State::Off) };
    std::mutex g_mutex;
    std::unordered_map<DWORD, std::deque<long long>> g_times; // время каждого кадра (QPC) по процессам, последние ~6 с
    TRACEHANDLE g_session = 0;

    struct Props {
        EVENT_TRACE_PROPERTIES p;
        wchar_t name[64];
    };
    Props MakeProps() {
        Props pr{};
        pr.p.Wnode.BufferSize = sizeof(Props);
        pr.p.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
        pr.p.Wnode.ClientContext = 1; // QPC
        pr.p.LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
        pr.p.LoggerNameOffset = offsetof(Props, name);
        pr.p.FlushTimer = 1;
        return pr;
    }

    void WINAPI OnEvent(PEVENT_RECORD r) {
        const USHORT id = r->EventHeader.EventDescriptor.Id;
        const bool present = (id == kDxgiPresent && IsEqualGUID(r->EventHeader.ProviderId, kDxgi)) ||
                             (id == kD3d9Present && IsEqualGUID(r->EventHeader.ProviderId, kD3d9));
        if (!present) return;
        std::lock_guard lock(g_mutex);
        auto& d = g_times[r->EventHeader.ProcessId];
        d.push_back(r->EventHeader.TimeStamp.QuadPart); // ClientContext = 1 → время в тиках QueryPerformanceCounter
        while (d.size() > 4000) d.pop_front();
    }

    bool Begin() {
        Props pr = MakeProps();
        ControlTraceW(0, kSession, &pr.p, EVENT_TRACE_CONTROL_STOP); // осталась от прошлого запуска — закрываем
        pr = MakeProps();
        const ULONG rc = StartTraceW(&g_session, kSession, &pr.p);
        if (rc == ERROR_ACCESS_DENIED) { g_state = static_cast<int>(Fps::State::NeedRights); return false; }
        if (rc != ERROR_SUCCESS) { g_state = static_cast<int>(Fps::State::Off); return false; }
        for (const GUID* g : { &kDxgi, &kD3d9 })
            EnableTraceEx2(g_session, g, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, ~0ULL, 0, 0, nullptr);
        g_state = static_cast<int>(Fps::State::NoGame);
        return true;
    }

    void Loop() {
        for (;;) {
            if (Begin()) {
                EVENT_TRACE_LOGFILEW lf{};
                lf.LoggerName = const_cast<LPWSTR>(kSession);
                lf.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
                lf.EventRecordCallback = OnEvent;
                TRACEHANDLE th = OpenTraceW(&lf);
                if (th != INVALID_PROCESSTRACE_HANDLE) { ProcessTrace(&th, 1, nullptr, nullptr); CloseTrace(th); }
                Fps::Stop();
            }
            std::this_thread::sleep_for(std::chrono::seconds(60)); // права могли дать — пробуем ещё раз
        }
    }

    std::string ExeName(DWORD pid) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!h) return {};
        wchar_t buf[MAX_PATH]{}; DWORD n = MAX_PATH;
        std::wstring name;
        if (QueryFullProcessImageNameW(h, 0, buf, &n)) {
            name = buf;
            if (const size_t s = name.find_last_of(L"\\/"); s != std::wstring::npos) name = name.substr(s + 1);
            if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".exe") == 0) name.resize(name.size() - 4);
        }
        CloseHandle(h);
        return Text::ToUtf8(name);
    }
}

void Fps::Start() {
    if (g_started.exchange(true)) return;
    std::atexit(Fps::Stop);
    std::thread(Loop).detach();
}

bool Fps::AllowExact() {
    // группа по SID (S-1-5-32-559), чтобы не зависеть от языка Windows; спрашивает сама Windows (UAC)
    const wchar_t* args = L"-NoProfile -WindowStyle Hidden -Command \"Add-LocalGroupMember -SID 'S-1-5-32-559' -Member ([System.Security.Principal.WindowsIdentity]::GetCurrent().Name)\"";
    SHELLEXECUTEINFOW sei{ sizeof(sei) };
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas"; sei.lpFile = L"powershell.exe"; sei.lpParameters = args; sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) return false; // отказалась в окне Windows
    if (sei.hProcess) { WaitForSingleObject(sei.hProcess, 15000); CloseHandle(sei.hProcess); }
    return true;
}

void Fps::Stop() {
    if (!g_session) return;
    Props pr = MakeProps();
    ControlTraceW(g_session, kSession, &pr.p, EVENT_TRACE_CONTROL_STOP);
    g_session = 0;
}

namespace { Fps::Reading g_last; }
Fps::Reading Fps::Peek() {
    Reading r = g_last;
    if (static_cast<State>(g_state.load()) != State::Ok && static_cast<State>(g_state.load()) != State::NoGame) r.state = static_cast<State>(g_state.load());
    return r;
}

namespace {
    // Сколько кадров Windows собрала на экран (DWM) с прошлого вызова: это и есть настоящий FPS рабочего стола
    // (в покое экран не перерисовывается — честно мало), а без прав — почти FPS игры в окне и «без рамки»
    bool DwmRate(float& fps) {
        static ULONGLONG s_frames = 0, s_at = 0;
        DWM_TIMING_INFO info{}; info.cbSize = sizeof(info);
        if (FAILED(DwmGetCompositionTimingInfo(nullptr, &info))) return false;
        const ULONGLONG now = GetTickCount64();
        const bool ready = s_at && now > s_at && info.cFrame >= s_frames;
        if (ready) fps = static_cast<float>(info.cFrame - s_frames) * 1000.0f / static_cast<float>(now - s_at);
        s_frames = info.cFrame; s_at = now;
        return ready;
    }
}

Fps::Reading Fps::Sample() {
    Reading out;
    out.state = static_cast<State>(g_state.load());
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    float dwm = 0;
    const bool dwmReady = DwmRate(dwm);
    if (out.state == State::NeedRights || out.state == State::Off) {
        if (dwmReady) { out.state = State::Approx; out.fps = dwm; out.app = ExeName(pid); }
        g_last = out;
        return out;
    }
    // время кадров окна впереди: FPS — по кадрам за последнюю секунду, «1 % низких» — по самым долгим кадрам за 5 с
    std::vector<long long> t;
    LARGE_INTEGER qpc{}, freq{};
    QueryPerformanceCounter(&qpc);
    QueryPerformanceFrequency(&freq);
    const long long now = qpc.QuadPart, hz = freq.QuadPart;
    {
        std::lock_guard lock(g_mutex);
        if (auto it = g_times.find(pid); it != g_times.end()) t.assign(it->second.begin(), it->second.end());
        for (auto it = g_times.begin(); it != g_times.end();) // закрытые и затихшие процессы не копим
            it = it->second.empty() || now - it->second.back() > hz * 10 ? g_times.erase(it) : std::next(it);
    }
    // события приходят пачками (буфер ETW сбрасывается раз в секунду) — окно считаем от последнего кадра, а не от «сейчас»
    const long long last = t.empty() ? 0 : t.back();
    const auto first = std::lower_bound(t.begin(), t.end(), last - hz);
    const long long frames = t.end() - first;
    if (frames >= 2 && now - last < hz * 2) {
        out.state = State::Ok;
        out.fps = static_cast<float>(frames - 1) * static_cast<float>(hz) / static_cast<float>(t.back() - *first);
        out.frameMs = 1000.0f / std::max(out.fps, 0.001f);
        std::vector<float> gaps; // время кадра, мс, за последние 5 с
        for (auto it = std::lower_bound(t.begin(), t.end(), last - hz * 5); it + 1 < t.end(); ++it)
            gaps.push_back(static_cast<float>(*(it + 1) - *it) * 1000.0f / static_cast<float>(hz));
        if (gaps.size() >= 20) {
            std::sort(gaps.begin(), gaps.end(), std::greater<float>());
            const size_t n = std::max<size_t>(1, gaps.size() / 100);
            float sum = 0; for (size_t i = 0; i < n; ++i) sum += gaps[i];
            out.low1 = 1000.0f / std::max(sum / n, 0.001f);
        }
        out.app = ExeName(pid);
    } else if (dwmReady) { // впереди не игра — кадры рабочего стола
        out.state = State::Desktop;
        out.fps = dwm;
        out.frameMs = dwm > 0.5f ? 1000.0f / dwm : 0.0f;
    } else out.state = State::NoGame;
    g_last = out;
    return out;
}
