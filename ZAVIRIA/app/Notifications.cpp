#include "Notifications.h"

#include "Lang.h"
#include "Settings.h"
#include "TextUtils.h"

#ifdef _WIN32
#include "Downloads.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#else
#include <systemd/sd-bus.h>
#include <cstdlib>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>
#include <set>
#include <thread>


namespace {
    std::mutex g_mutex;
    std::deque<Notifications::Item> g_own;     // свои, новые в начале
    std::vector<Notifications::Item> g_windows; // из Windows, новые в начале
    std::atomic<bool> g_started{ false };

    long long Now() { return static_cast<long long>(std::time(nullptr)); }

    std::string Unescape(std::string s) {
        static const std::pair<const char*, const char*> kEnt[] = { { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" }, { "&#10;", " " }, { "&#13;", "" }, { "&amp;", "&" } };
        for (const auto& [from, to] : kEnt)
            for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + std::strlen(to))) s.replace(p, std::strlen(from), to);
        return s;
    }
#ifdef _WIN32

    // ---------------------------------------------------------------- winsqlite3 (есть в каждой Windows 10/11)
    using Open = int(__stdcall*)(const char*, void**, int, const char*);
    using Prepare = int(__stdcall*)(void*, const char*, int, void**, const char**);
    using Step = int(__stdcall*)(void*);
    using Finalize = int(__stdcall*)(void*);
    using Close = int(__stdcall*)(void*);
    using ColText = const unsigned char*(__stdcall*)(void*, int);
    using ColInt64 = long long(__stdcall*)(void*, int);
    using ColBlob = const void*(__stdcall*)(void*, int);
    using ColBytes = int(__stdcall*)(void*, int);
    struct Sqlite {
        Open open = nullptr; Prepare prepare = nullptr; Step step = nullptr; Finalize finalize = nullptr; Close close = nullptr;
        ColText text = nullptr; ColInt64 int64 = nullptr; ColBlob blob = nullptr; ColBytes bytes = nullptr;
        bool Load() {
            HMODULE m = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!m) return false;
            open = reinterpret_cast<Open>(GetProcAddress(m, "sqlite3_open_v2"));
            prepare = reinterpret_cast<Prepare>(GetProcAddress(m, "sqlite3_prepare_v2"));
            step = reinterpret_cast<Step>(GetProcAddress(m, "sqlite3_step"));
            finalize = reinterpret_cast<Finalize>(GetProcAddress(m, "sqlite3_finalize"));
            close = reinterpret_cast<Close>(GetProcAddress(m, "sqlite3_close"));
            text = reinterpret_cast<ColText>(GetProcAddress(m, "sqlite3_column_text"));
            int64 = reinterpret_cast<ColInt64>(GetProcAddress(m, "sqlite3_column_int64"));
            blob = reinterpret_cast<ColBlob>(GetProcAddress(m, "sqlite3_column_blob"));
            bytes = reinterpret_cast<ColBytes>(GetProcAddress(m, "sqlite3_column_bytes"));
            return open && prepare && step && finalize && close && text && int64 && blob && bytes;
        }
    };

    // <text …>…</text> по порядку: первый — заголовок, остальные — текст
    std::vector<std::string> Texts(const std::string& xml) {
        std::vector<std::string> out;
        for (size_t p = xml.find("<text"); p != std::string::npos; p = xml.find("<text", p + 5)) {
            const size_t open = xml.find('>', p);
            if (open == std::string::npos) break;
            if (xml[open - 1] == '/') continue; // <text/>
            const size_t close = xml.find("</text>", open);
            if (close == std::string::npos) break;
            std::string t = Text::Trim(Unescape(xml.substr(open + 1, close - open - 1)));
            if (!t.empty()) out.push_back(t);
        }
        return out;
    }
    // «Telegram.TelegramDesktop», «Microsoft.WindowsTerminal_8wekyb3d8bbwe!App» → «TelegramDesktop», «WindowsTerminal»
    std::string AppName(std::string id) {
        if (const size_t b = id.find('!'); b != std::string::npos) id = id.substr(0, b);
        if (const size_t u = id.find('_'); u != std::string::npos) id = id.substr(0, u);
        if (const size_t s = id.find_last_of("\\/"); s != std::string::npos) id = id.substr(s + 1);
        if (id.size() > 4 && _stricmp(id.c_str() + id.size() - 4, ".exe") == 0) id.resize(id.size() - 4);
        if (const size_t d = id.find_last_of('.'); d != std::string::npos && d + 1 < id.size()) id = id.substr(d + 1);
        if (id.size() > 7 && id.compare(id.size() - 7, 7, "Desktop") == 0) id.resize(id.size() - 7);
        if (const size_t dash = id.find('-'); dash != std::string::npos && dash > 2) id.resize(dash); // «FirefoxToast-308046…» → «FirefoxToast»
        if (id.size() > 5 && id.compare(id.size() - 5, 5, "Toast") == 0) id.resize(id.size() - 5);
        return id.empty() ? "Windows" : id;
    }

    void ReadWindows(Sqlite& sql, const std::wstring& folder) {
        wchar_t local[MAX_PATH]{};
        if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local))) return;
        const std::wstring src = std::wstring(local) + L"\\Microsoft\\Windows\\Notifications\\wpndatabase.db";
        // копия — чтобы не мешать Windows и не трогать её файл
        for (const wchar_t* ext : { L"", L"-wal", L"-shm" }) {
            DeleteFileW((folder + L"\\n.db" + ext).c_str());
            CopyFileW((src + ext).c_str(), (folder + L"\\n.db" + ext).c_str(), FALSE);
        }
        void* db = nullptr;
        if (sql.open(Text::ToUtf8(folder + L"\\n.db").c_str(), &db, 0x00000002 /*READWRITE: копию можно*/, nullptr) != 0) { if (db) sql.close(db); return; }
        void* st = nullptr;
        const char* q = "SELECT h.PrimaryId, n.ArrivalTime, n.Payload FROM Notification n JOIN NotificationHandler h ON h.RecordId = n.HandlerId "
                        "WHERE n.Type = 'toast' ORDER BY n.ArrivalTime DESC LIMIT 30";
        std::vector<Notifications::Item> items;
        if (sql.prepare(db, q, -1, &st, nullptr) == 0) {
            while (sql.step(st) == 100 /*ROW*/) {
                const char* id = reinterpret_cast<const char*>(sql.text(st, 0));
                const long long ft = sql.int64(st, 1);
                const char* data = static_cast<const char*>(sql.blob(st, 2));
                const int n = sql.bytes(st, 2);
                if (!id || !data || n <= 0) continue;
                const std::string app = AppName(id);
                if (app == "ZAVIRIA" || app == "Claude") continue; // свои показываем сами; рабочие — не нужны
                const auto texts = Texts(std::string(data, data + n));
                if (texts.empty()) continue;
                Notifications::Item it;
                it.app = app;
                it.title = texts[0];
                for (size_t i = 1; i < texts.size(); ++i) it.body += (it.body.empty() ? "" : " ") + texts[i];
                it.time = ft > 116444736000000000LL ? (ft - 116444736000000000LL) / 10000000LL : Now();
                items.push_back(std::move(it));
            }
            sql.finalize(st);
        }
        sql.close(db);
        for (const wchar_t* ext : { L"", L"-wal", L"-shm" }) DeleteFileW((folder + L"\\n.db" + ext).c_str());
        std::lock_guard lock(g_mutex);
        g_windows = std::move(items);
    }

    void Loop() {
        Sqlite sql;
        const bool haveSql = sql.Load();
        wchar_t temp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, temp);
        const std::wstring folder = std::wstring(temp) + L"ZAVIRIA-notify";
        CreateDirectoryW(folder.c_str(), nullptr);
        std::set<uint64_t> seen;
        bool first = true;
        for (int tick = 0;; ++tick) {
            // готовые загрузки — своё уведомление (первый проход только запоминает)
            for (const auto& d : Downloads::Active())
                if (d.done && seen.insert(d.id).second && !first) Notifications::Push("Скачано", Text::ToUtf8(d.name));
            first = false;
            if (haveSql && tick % 5 == 0 && Config::Value("notify", "windows", "1") == "1") ReadWindows(sql, folder);
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }

#else
    // Linux: программы шлют уведомления вызовом org.freedesktop.Notifications.Notify на шине сеанса.
    // Отдельное подключение в режиме наблюдателя (как dbus-monitor) видит эти вызовы — только чтение.
    std::string Plain(const std::string& markup, size_t limit) {
        std::string out;
        bool tag = false;
        for (char c : markup) {
            if (c == '<') tag = true;
            else if (c == '>') tag = false;
            else if (!tag) out += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
        }
        out = Text::Trim(Unescape(out));
        if (out.size() > limit) { // не режем букву UTF-8 пополам
            size_t cut = limit;
            while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
            out = out.substr(0, cut) + "…";
        }
        return out;
    }

    void OnNotify(sd_bus_message* m) {
        const char *app = nullptr, *icon = nullptr, *summary = nullptr, *body = nullptr;
        uint32_t replaces = 0;
        if (sd_bus_message_read(m, "susss", &app, &replaces, &icon, &summary, &body) < 0) return;
        std::string name = app ? app : "";
        if (name.empty() && sd_bus_message_skip(m, "as") >= 0 && sd_bus_message_enter_container(m, 'a', "{sv}") > 0) {
            while (sd_bus_message_enter_container(m, 'e', "sv") > 0) { // имя из desktop-entry: «org.telegram.desktop» → «telegram»
                const char* key = nullptr;
                sd_bus_message_read_basic(m, 's', &key);
                const char* entry = nullptr;
                if (key && std::strcmp(key, "desktop-entry") == 0 && sd_bus_message_read(m, "v", "s", &entry) >= 0 && entry) {
                    std::vector<std::string> parts;
                    for (std::string e = entry; !e.empty();) {
                        const size_t dot = e.find('.');
                        parts.push_back(e.substr(0, dot));
                        e = dot == std::string::npos ? "" : e.substr(dot + 1);
                    }
                    while (parts.size() > 1 && (parts.back() == "desktop" || parts.back().empty())) parts.pop_back();
                    if (!parts.empty()) name = parts.back();
                } else sd_bus_message_skip(m, "v");
                sd_bus_message_exit_container(m);
            }
        }
        if (name == "ZAVIRIA" || name == "Claude") return; // свои показываем сами
        if (Config::Value("notify", "windows", "1") != "1") return;
        Notifications::Item it;
        it.app = Plain(name.empty() ? "Linux" : name, 60);
        it.title = Plain(summary ? summary : "", 300);
        it.body = Plain(body ? body : "", 500);
        it.time = Now();
        if (it.title.empty() && it.body.empty()) return;
        if (it.title.empty()) std::swap(it.title, it.body);
        std::lock_guard lock(g_mutex);
        // обновление того же уведомления (прогресс, «печатает…») — заменяем, а не копим
        if (!g_windows.empty() && g_windows.front().app == it.app && (replaces != 0 || g_windows.front().title == it.title)
            && it.time - g_windows.front().time < 60) g_windows.front() = it;
        else g_windows.insert(g_windows.begin(), it);
        if (g_windows.size() > 30) g_windows.resize(30);
    }

    sd_bus* OpenMonitor() {
        std::string address;
        if (const char* env = std::getenv("DBUS_SESSION_BUS_ADDRESS"); env && *env) address = env;
        else if (const char* run = std::getenv("XDG_RUNTIME_DIR"); run && *run) address = std::string("unix:path=") + run + "/bus";
        sd_bus* bus = nullptr;
        if (address.empty() || sd_bus_new(&bus) < 0) return nullptr;
        if (sd_bus_set_address(bus, address.c_str()) < 0 || sd_bus_set_bus_client(bus, 1) < 0 || sd_bus_set_monitor(bus, 1) < 0
            || sd_bus_start(bus) < 0) { sd_bus_unref(bus); return nullptr; }
        sd_bus_message* call = nullptr;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        const char* rules[] = { "type='method_call',interface='org.freedesktop.Notifications',member='Notify'", nullptr };
        int r = sd_bus_message_new_method_call(bus, &call, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus.Monitoring", "BecomeMonitor");
        if (r >= 0) r = sd_bus_message_append_strv(call, const_cast<char**>(rules));
        if (r >= 0) r = sd_bus_message_append(call, "u", 0u);
        if (r >= 0) r = sd_bus_call(bus, call, 5'000'000, &err, nullptr);
        sd_bus_message_unref(call);
        sd_bus_error_free(&err);
        if (r < 0) { sd_bus_unref(bus); return nullptr; }
        return bus;
    }

    void Loop() {
        for (;;) {
            if (sd_bus* bus = OpenMonitor()) {
                for (;;) {
                    sd_bus_message* m = nullptr;
                    const int r = sd_bus_process(bus, &m);
                    if (r < 0) break; // шина закрылась — переподключимся
                    if (m) {
                        if (sd_bus_message_is_method_call(m, "org.freedesktop.Notifications", "Notify")) OnNotify(m);
                        sd_bus_message_unref(m);
                        continue;
                    }
                    if (r == 0 && sd_bus_wait(bus, UINT64_MAX) < 0) break;
                }
                sd_bus_flush_close_unref(bus);
            }
            std::this_thread::sleep_for(std::chrono::seconds(5));
        }
    }
#endif

    std::string Ago(long long t) {
        const long long d = std::max(0LL, Now() - t);
        if (d < 60) return Lang::Tr("сейчас");
        if (d < 3600) return std::to_string(d / 60) + Lang::Tr(" мин");
        if (d < 86400) return std::to_string(d / 3600) + Lang::Tr(" ч");
        return std::to_string(d / 86400) + Lang::Tr(" дн");
    }
    long long g_clearedAt = 0; // «очистить» прячет всё, что пришло раньше
}

void Notifications::Start() {
    if (g_started.exchange(true)) return;
    std::thread(Loop).detach();
}

void Notifications::Push(const std::string& title, const std::string& body) {
    std::lock_guard lock(g_mutex);
    g_own.push_front({ "ZAVIRIA", title, body, Now(), true });
    while (g_own.size() > 30) g_own.pop_back();
}

std::vector<Notifications::Item> Notifications::Latest(size_t count) {
    std::vector<Item> all;
    {
        std::lock_guard lock(g_mutex);
        all.assign(g_own.begin(), g_own.end());
        all.insert(all.end(), g_windows.begin(), g_windows.end());
    }
    std::erase_if(all, [](const Item& i) { return i.time <= g_clearedAt; });
    std::stable_sort(all.begin(), all.end(), [](const Item& a, const Item& b) { return a.time > b.time; });
    if (all.size() > count) all.resize(count);
    return all;
}

void Notifications::Clear() { g_clearedAt = Now(); }
