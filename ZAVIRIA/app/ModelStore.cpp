#include "ModelStore.h"

#include "Platform.h"
#include "Ears.h"
#include "LocalAi.h"
#include "Log.h"
#include "Settings.h"
#include "TextUtils.h"
#include "SystemMonitor.h"

#ifdef _WIN32
#include <bcrypt.h>
#include <winhttp.h>
#endif

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include "../platform/Crypto.h"
#ifndef _WIN32
#include <curl/curl.h>
#endif
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "winhttp.lib")
#endif

namespace fs = std::filesystem;

namespace {
    const ModelStore::Model kModels[] = {
#include "ModelCatalog.inc"
    };
    constexpr int kCount = static_cast<int>(sizeof(kModels) / sizeof(kModels[0]));

    std::mutex g_mutex;
    ModelStore::Progress g_now;
    std::atomic<bool> g_cancel{ false }, g_busy{ false };

    fs::path Folder(int index) { return Os::FsPath(Text::ExecutableDirectory()) / "models" / kModels[index].id; }

    void Status(const std::string& text) {
        std::lock_guard lock(g_mutex);
        g_now.status = text;
    }

#ifdef _WIN32
    struct Handle {
        HINTERNET h = nullptr;
        ~Handle() { if (h) WinHttpCloseHandle(h); }
    };

    // Скачать один файл, сверить SHA-256; true — готово. Оборвалась связь — недокачанный кусок (.part) остаётся,
    // и следующая попытка продолжает с того же места, если сервер умеет докачку (Range), иначе начинает заново
    bool Fetch(const ModelStore::File& file, const fs::path& target) {
        std::error_code ec;
        if (fs::exists(target, ec) && fs::file_size(target, ec) == file.size) {
            std::lock_guard lock(g_mutex);
            g_now.done += file.size;
            return true;
        }
        std::wstring url = Text::ToWide(file.url), host(256, L'\0'), path(2048, L'\0');
        URL_COMPONENTS parts{ sizeof(parts) };
        parts.lpszHostName = host.data();
        parts.dwHostNameLength = 256;
        parts.lpszUrlPath = path.data();
        parts.dwUrlPathLength = 2048;
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) return false;
        fs::path part = target;
        part += ".part";
        uint64_t have = 0;
        if (fs::exists(part, ec)) {
            have = fs::file_size(part, ec);
            if (ec || have >= file.size) { fs::remove(part, ec); have = 0; }
        }
        const std::wstring range = L"Range: bytes=" + std::to_wstring(have) + L"-";
        Handle session{ WinHttpOpen(L"ZAVIRIA/1.3", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0) };
        if (!session.h) return false;
        WinHttpSetTimeouts(session.h, 15000, 15000, 30000, 60000);
        Handle connect{ WinHttpConnect(session.h, host.c_str(), parts.nPort, 0) };
        Handle request{ connect.h ? WinHttpOpenRequest(connect.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr };
        if (!request.h || !WinHttpSendRequest(request.h, have ? range.c_str() : WINHTTP_NO_ADDITIONAL_HEADERS, have ? static_cast<DWORD>(-1L) : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(request.h, nullptr)) return false;
        DWORD code = 0, codeSize = sizeof(code);
        WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &codeSize, nullptr);
        if (code == 200) have = 0;          // сервер отдаёт файл целиком — начинаем заново
        else if (code == 416) { fs::remove(part, ec); return false; } // кусок не подходит к файлу на сервере
        else if (code != 206 || !have) return false;

        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return false;
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0);
        bool ok = true, broken = false; // broken — файл испорчен, кусок не сохраняем
        uint64_t received = 0;
        std::vector<char> buffer(1 << 18);
        if (have) { // уже скачанное — в контрольную сумму
            std::ifstream in(part, std::ios::binary);
            while (in && received < have) {
                in.read(buffer.data(), static_cast<std::streamsize>(std::min<uint64_t>(buffer.size(), have - received)));
                const auto got = static_cast<ULONG>(in.gcount());
                if (got == 0) break;
                BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), got, 0);
                received += got;
            }
            if (received != have) { ok = false; broken = true; }
            std::lock_guard lock(g_mutex);
            g_now.done += received;
        }
        if (ok) {
            std::ofstream out(part, std::ios::binary | (have ? std::ios::app : std::ios::trunc));
            for (;;) {
                if (g_cancel.load()) { ok = false; break; }
                DWORD got = 0;
                if (!WinHttpReadData(request.h, buffer.data(), static_cast<DWORD>(buffer.size()), &got)) { ok = false; break; }
                if (got == 0) break;
                out.write(buffer.data(), got);
                BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), got, 0);
                received += got;
                std::lock_guard lock(g_mutex);
                g_now.done += got;
            }
            if (!out) { ok = false; broken = true; }
        }
        unsigned char digest[32] = {};
        BCryptFinishHash(hash, digest, 32, 0);
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(alg, 0);
        char hex[65] = {};
        for (int i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
        if (ok && received < file.size) ok = false; // связь оборвалась на середине — докачаем в следующий раз
        else if (ok && (received != file.size || std::string(hex) != file.sha256)) { ok = false; broken = true; Log::Write("нейросеть: контрольная сумма не сошлась"); }
        if (ok) fs::rename(part, target, ec);
        else if (broken || g_cancel.load()) fs::remove(part, ec);
        return ok && !ec;
    }

#else
    // Linux: libcurl. Скачать один файл, сверить SHA-256; true — готово. Недокачанный кусок (.part) остаётся,
    // и следующая попытка продолжает с того же места, если сервер умеет докачку (Range), иначе начинает заново
    struct Download {
        std::ofstream out;
        void* hash = nullptr;
        uint64_t received = 0;
        long code = 0;
        bool reset = false; // сервер отдал файл целиком (200) вместо докачки — пишем заново
        CURL* curl = nullptr;
    };

    size_t OnBody(char* data, size_t size, size_t count, void* user) {
        auto* d = static_cast<Download*>(user);
        const size_t bytes = size * count;
        if (g_cancel.load()) return 0; // 0 — прервать
        if (!d->out) return 0;
        d->out.write(data, static_cast<std::streamsize>(bytes));
        Crypto::Sha256Update(d->hash, data, bytes);
        d->received += bytes;
        std::lock_guard lock(g_mutex);
        g_now.done += bytes;
        return bytes;
    }

    // код ответа узнаём до первого байта тела: 200 на докачку — начать файл заново
    size_t WriteBody(char* data, size_t size, size_t count, void* user) {
        auto* d = static_cast<Download*>(user);
        if (!d->code) {
            curl_easy_getinfo(d->curl, CURLINFO_RESPONSE_CODE, &d->code);
            if (d->code != 200 && d->code != 206) return 0;
            if (d->code == 200 && d->received) { // сервер отдаёт файл целиком — начинаем заново
                d->reset = true;
                std::lock_guard lock(g_mutex);
                g_now.done -= std::min<uint64_t>(g_now.done, d->received);
                return 0;
            }
        }
        return OnBody(data, size, count, d);
    }

    bool Fetch(const ModelStore::File& file, const fs::path& target) {
        std::error_code ec;
        if (fs::exists(target, ec) && fs::file_size(target, ec) == file.size) {
            std::lock_guard lock(g_mutex);
            g_now.done += file.size;
            return true;
        }
        fs::path part = target;
        part += ".part";
        uint64_t have = 0;
        if (fs::exists(part, ec)) {
            have = fs::file_size(part, ec);
            if (ec || have >= file.size) { fs::remove(part, ec); have = 0; }
        }
        // спросим докачку; что ответит сервер, узнаем по коду
        CURL* curl = curl_easy_init();
        if (!curl) return false;
        Download d;
        bool ok = true, broken = false; // broken — файл испорчен, кусок не сохраняем
        d.hash = Crypto::Sha256Begin();
        std::vector<char> buffer(1 << 18);
        if (have) { // уже скачанное — в контрольную сумму
            std::ifstream in(part, std::ios::binary);
            uint64_t read = 0;
            while (in && read < have) {
                in.read(buffer.data(), static_cast<std::streamsize>(std::min<uint64_t>(buffer.size(), have - read)));
                const auto got = static_cast<size_t>(in.gcount());
                if (got == 0) break;
                Crypto::Sha256Update(d.hash, buffer.data(), got);
                read += got;
            }
            if (read != have) { ok = false; broken = true; }
            d.received = read;
            std::lock_guard lock(g_mutex);
            g_now.done += read;
        }
        const std::string range = std::to_string(have) + "-";
        if (ok) {
            d.out.open(part, std::ios::binary | (have ? std::ios::app : std::ios::trunc));
            curl_easy_setopt(curl, CURLOPT_URL, file.url);
            curl_easy_setopt(curl, CURLOPT_USERAGENT, "ZAVIRIA/1.3");
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");       // только https, и при переадресации тоже
            curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
            curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);   // минута без единого байта — связь оборвалась
            curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            if (have) curl_easy_setopt(curl, CURLOPT_RANGE, range.c_str());
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &WriteBody);
            d.curl = curl;
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &d);
            const CURLcode result = curl_easy_perform(curl);
            if (!d.code) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &d.code);
            d.out.close();
            if (d.reset) { // докачку не умеет: в следующий раз — с нуля
                fs::remove(part, ec);
                ok = false;
            } else if (d.code == 416) { fs::remove(part, ec); ok = false; } // кусок не подходит к файлу на сервере
            else if (result != CURLE_OK || (d.code != 200 && d.code != 206)) ok = false;
            if (d.out.fail() && !d.reset) { ok = false; broken = true; }
        }
        curl_easy_cleanup(curl);
        const std::string hex = Crypto::Sha256EndHex(d.hash);
        if (ok && d.received < file.size) ok = false; // связь оборвалась на середине — докачаем в следующий раз
        else if (ok && (d.received != file.size || hex != file.sha256)) { ok = false; broken = true; Log::Write("нейросеть: контрольная сумма не сошлась"); }
        if (ok) fs::rename(part, target, ec);
        else if (broken || g_cancel.load()) fs::remove(part, ec);
        return ok && !ec;
    }
#endif

    void Worker(int index, bool activate) {
        const auto& model = kModels[index];
        std::error_code ec;
        fs::create_directories(Folder(index), ec);
        bool ok = !ec;
        const auto space = fs::space(Folder(index), ec);
        if (!ec && space.available < ModelStore::SizeOf(index) + (1ull << 28)) {
            Status("Мало места на диске");
            { std::lock_guard lock(g_mutex); g_now.noSpace = true; }
            ok = false;
        }
        if (ok && !model.files[0].url && !fs::exists(Folder(index) / fs::u8path(model.files[0].name), ec)) {
            ok = false; // своя модель без адреса: приходит только вместе с программой — «скачана» без файла была бы враньём
            Status("Эта модель ставится только вместе с программой");
        }
        for (const auto& file : model.files) {
            if (!ok || !file.url) break;
            Status(std::string("Качаю ") + file.name);
            if (!Fetch(file, Folder(index) / fs::u8path(file.name))) {
                ok = false;
                Status(g_cancel.load() ? "Отменено" : "Не получилось скачать. Проверь интернет и нажми ещё раз");
            }
        }
        if (ok) {
            Status("Готово");
            Log::Write(std::string("нейросеть: скачана ") + model.tech);
            if (activate && std::string(model.id) == "speech") {
                Config::SetValue("ears", "model", model.files[0].name);
                Ears::ReloadModel();
            } else if (activate) {
                Config::Update([&](Settings& s) { s.model = ModelStore::Path(index); });
                Ai::Restart();
            }
        }
        {
            std::lock_guard lock(g_mutex);
            g_now.running = false;
            g_now.ok = ok;
        }
        g_busy = false;
    }
}

int ModelStore::Count() { return kCount - 5; }
int ModelStore::SpeechFirst() { return kCount - 5; }
int ModelStore::SpeechCount() { return 5; }
const ModelStore::Model& ModelStore::Get(int index) { return kModels[std::clamp(index, 0, kCount - 1)]; }

uint64_t ModelStore::SizeOf(int index) {
    uint64_t total = 0;
    for (const auto& file : Get(index).files) if (file.url) total += file.size;
    return total;
}

std::string ModelStore::Path(int index) { return Text::ToUtf8(Os::FromFsPath(Folder(index) / fs::u8path(Get(index).files[0].name))); }

bool ModelStore::Installed(int index) {
    if (std::string(Get(index).id) == "speech") return Ears::ModelPresent(Get(index).files[0].name);
    std::error_code ec;
    return fs::exists(Folder(index) / fs::u8path(Get(index).files[0].name), ec);
}

ModelStore::Progress ModelStore::Now() {
    std::lock_guard lock(g_mutex);
    return g_now;
}

void ModelStore::Download(int index, bool activate) {
    if (g_busy.exchange(true)) return;
    g_cancel = false;
    {
        std::lock_guard lock(g_mutex);
        g_now = {};
        g_now.running = true;
        g_now.index = index;
        g_now.total = SizeOf(index);
    }
    std::thread(Worker, index, activate).detach();
}

void ModelStore::Cancel() { g_cancel = true; }

int ModelStore::Recommended() {
    SystemMonitor::Stats s = SystemMonitor::Snapshot();
    for (int i = 0; i < 30 && !s.ready; ++i) { // замеры только начались — подождём первый (до 3 с)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        s = SystemMonitor::Snapshot();
    }
    auto find = [](const char* id) { for (int i = 0; i < ModelStore::Count(); ++i) if (std::string(kModels[i].id) == id) return i; return 0; };
    if (s.hasGpu && s.vramTotalGb >= 5.5f) return find("q4"); // «Обычная (советую)»: видеокарта от 6 ГБ
    if (s.hasGpu && s.vramTotalGb >= 3.5f) return find("q2");
    return s.ramTotalGb >= 12.0f ? find("q2") : find("q08");   // без видеокарты — на процессоре: лёгкая
}

#ifndef _WIN32
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;

bool ModelStore::InstallEngine(const std::wstring& folder) {
    // Закреплённый выпуск: сумма — из описания выпуска на GitHub. Сборка под Ubuntu, на Arch идёт (нужен только libvulkan)
    static const File kEngine{ "https://github.com/ggml-org/llama.cpp/releases/download/b13146/llama-b13146-bin-ubuntu-vulkan-x64.tar.gz",
                               "llama-b13146-bin-ubuntu-vulkan-x64.tar.gz", "fddf8052d740f6c072e2deff3a9e8d8194a7f6a51ef57330d97eb7f51c3db331", 36732957 };
    if (g_busy.exchange(true)) return false; // качается нейросеть — движок потом
    {
        std::lock_guard lock(g_mutex);
        g_now = {};
        g_now.running = true;
        g_now.total = kEngine.size;
        g_now.status = "Качаю движок нейросети";
    }
    const fs::path dir = Os::FsPath(folder), fresh = dir.string() + ".new", archive = dir.string() + ".tar.gz";
    std::error_code ec;
    fs::create_directories(dir.parent_path(), ec);
    bool ok = !ec && Fetch(kEngine, archive);
    if (ok) { // tar сам: без shell, аргументы как есть
        fs::remove_all(fresh, ec);
        fs::create_directories(fresh, ec);
        std::string a = archive.string(), d = fresh.string();
        std::vector<std::string> args = { "tar", "-xzf", a, "--strip-components=1", "--no-same-owner", "-C", d };
        std::vector<char*> argv;
        for (auto& x : args) argv.push_back(x.data());
        argv.push_back(nullptr);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
        pid_t pid = 0;
        int status = 0;
        ok = posix_spawnp(&pid, "tar", &actions, nullptr, argv.data(), environ) == 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
        posix_spawn_file_actions_destroy(&actions);
        ok = ok && fs::exists(fresh / "llama-server", ec);
        if (ok) {
            fs::remove_all(dir, ec);
            fs::rename(fresh, dir, ec);
            ok = !ec;
        } else fs::remove_all(fresh, ec);
        fs::remove(archive, ec);
    }
    Log::Write(ok ? "нейросеть: движок llama.cpp b13146 скачан" : "нейросеть: движок скачать не получилось");
    {
        std::lock_guard lock(g_mutex);
        g_now.running = false;
        g_now.ok = ok;
        g_now.status = ok ? "Готово" : "Не получилось скачать. Проверь интернет";
    }
    g_busy = false;
    return ok;
}
#endif
