#include <winsock2.h> // раньше windows.h
#include <ws2tcpip.h>

#include "TelegramLogin.h"

#include "Com.h"
#include "Graphics.h"
#include "Http.h"
#include "Lang.h"
#include "Log.h"
#include "Settings.h"
#include "Telegram.h"
#include "TextUtils.h"

#include "../third_party/nlohmann/json.hpp"

#include <bcrypt.h>
#include <shellapi.h>
#include <wincrypt.h>
#include <wincodec.h>

#include <atomic>
#include <cctype>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "crypt32.lib")

using nlohmann::json;

namespace {
    constexpr const char* kCallbackPath = "/telegram-login";
    constexpr ULONGLONG kWaitMs = 10 * 60 * 1000; // окно входа живёт 10 минут

    // Сервер входа автора: хранит ключ общего бота ZAVIRIA и ничего не запоминает. [telegram] login_server — свой (для форков)
    std::string Server() {
        std::string value = Text::Trim(Config::Value("telegram", "login_server", ""));
        if (value.empty()) value = TelegramLogin::kLoginServer; // пустой ключ в старом файле настроек — значит «по умолчанию»
        while (!value.empty() && value.back() == '/') value.pop_back();
        const bool usable = value.size() > 8 && value.size() < 256 && value.rfind("https://", 0) == 0 &&
                            value.find_first_of(" \t\r\n?#@") == std::string::npos;
        return usable ? value : std::string();
    }

    std::mutex g_mutex;
    TelegramLogin::State g_state;
    std::atomic<int> g_generation{ 0 };

    void SetState(int generation, TelegramLogin::Phase phase, const std::string& message = {}) {
        std::lock_guard lock(g_mutex);
        if (generation != g_generation.load()) return; // вход уже отменён или начат заново
        g_state = { phase, message };
    }

    std::string Random(size_t bytes) {
        std::string out(bytes, '\0');
        if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(out.data()), static_cast<ULONG>(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return {};
        return out;
    }

    std::string Base64Url(const std::string& data) {
        const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        std::string out;
        size_t i = 0;
        for (; i + 2 < data.size(); i += 3) {
            const unsigned v = (static_cast<unsigned char>(data[i]) << 16) | (static_cast<unsigned char>(data[i + 1]) << 8) | static_cast<unsigned char>(data[i + 2]);
            out += abc[v >> 18]; out += abc[(v >> 12) & 63]; out += abc[(v >> 6) & 63]; out += abc[v & 63];
        }
        if (i < data.size()) {
            const bool two = i + 1 < data.size();
            const unsigned v = (static_cast<unsigned char>(data[i]) << 16) | (two ? static_cast<unsigned char>(data[i + 1]) << 8 : 0);
            out += abc[v >> 18]; out += abc[(v >> 12) & 63];
            if (two) out += abc[(v >> 6) & 63];
        }
        return out;
    }

    std::string UrlDecode(const std::string& text) {
        std::string out;
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '+') { out += ' '; continue; }
            if (text[i] == '%' && i + 2 < text.size() && isxdigit(static_cast<unsigned char>(text[i + 1])) && isxdigit(static_cast<unsigned char>(text[i + 2]))) {
                out += static_cast<char>(std::stoi(text.substr(i + 1, 2), nullptr, 16));
                i += 2;
                continue;
            }
            out += text[i];
        }
        return out;
    }

    bool SameSecret(const std::string& a, const std::string& b) {
        if (a.size() != b.size()) return false;
        unsigned char diff = 0;
        for (size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
        return diff == 0;
    }

    // Имя для экрана: без управляющих символов и не длиннее 64 байт (не режем букву UTF-8 пополам)
    std::string Clean(const std::string& text) {
        std::string out;
        for (unsigned char c : text) if (c >= 0x20 && c != 0x7F) out += static_cast<char>(c);
        if (out.size() > 64) {
            size_t cut = 64;
            while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
            out.resize(cut);
        }
        return Text::Trim(out);
    }

    using Fields = std::map<std::string, std::string>;

    // Строка запроса → поля (ключи только [a-z_], не больше 16, значения до 512 байт). false — мусор
    bool ParseQuery(const std::string& query, Fields& out) {
        for (size_t at = 0; at < query.size();) {
            size_t end = query.find('&', at);
            if (end == std::string::npos) end = query.size();
            const std::string pair = query.substr(at, end - at);
            at = end + 1;
            if (pair.empty()) continue;
            const size_t eq = pair.find('=');
            const std::string key = UrlDecode(pair.substr(0, eq)), value = eq == std::string::npos ? std::string() : UrlDecode(pair.substr(eq + 1));
            if (key.empty() || key.size() > 32 || key.find_first_not_of("abcdefghijklmnopqrstuvwxyz_") != std::string::npos || value.size() > 512) return false;
            out[key] = value;
            if (out.size() > 16) return false;
        }
        return true;
    }

    bool SafePhotoUrl(const std::string& url) {
        return url.size() < 512 && (url.rfind("https://t.me/", 0) == 0 || url.rfind("https://telegram.org/", 0) == 0) &&
               url.find_first_of(" \t\r\n\"'<>\\") == std::string::npos;
    }

    struct Person { long long id = 0; std::string label, photo, picture; }; // picture — JPEG от сервера входа

    // Подписи из браузера не верим: сервер входа по HTTPS проверяет HMAC (ключ — SHA256 токена бота) и свежесть auth_date
    bool Verify(const std::string& server, const Fields& fields, Person& person, std::string& error) {
        error = "Не получилось войти. Попробуй ещё раз";
        json body = json::object();
        for (const auto& [k, v] : fields) body[k] = v;
        std::string response;
        const int status = Http::Remote(server + "/verify", L"POST", body.dump(), L"", 15000,
                                        [&](const std::string& chunk) { response += chunk; return response.size() < 512 * 1024; });
        const json answer = json::parse(response, nullptr, false);
        if (status != 200 || !answer.is_object() || !answer.value("ok", false) || !answer.contains("user") || !answer["user"].is_object()) {
            const std::string reason = answer.is_object() && answer.contains("error") && answer["error"].is_string() ? answer["error"].get<std::string>() : std::string();
            error = status == 0 ? "Нет связи с сервером входа. Попробуй позже"
                  : reason == "expired" ? "Вход устарел. Проверь часы на компьютере и попробуй ещё раз"
                  : reason == "bad_hash" ? "Telegram не подтвердил вход" : "Не получилось войти. Попробуй ещё раз";
            return false;
        }
        const json& user = answer["user"];
        const std::string id = user.value("id", "");
        const auto sent = fields.find("id");
        if (sent == fields.end() || id != sent->second) return false; // сервер ответил не про того, кто пришёл
        person.id = id.empty() || id.size() > 19 || id.find_first_not_of("0123456789") != std::string::npos ? 0 : std::atoll(id.c_str());
        if (person.id <= 0) return false;
        std::string name = Clean(user.value("first_name", ""));
        const std::string last = Clean(user.value("last_name", "")), nick = Clean(user.value("username", ""));
        if (!last.empty()) name = Clean(name.empty() ? last : name + " " + last);
        person.label = name.empty() ? (nick.empty() ? std::string("Telegram") : "@" + nick) : nick.empty() ? name : name + " (@" + nick + ")";
        const std::string photo = user.value("photo_url", "");
        if (SafePhotoUrl(photo)) person.photo = photo;
        if (answer.contains("photo_note") && answer["photo_note"].is_string()) { // почему сервер не прислал аватар (коротко, без личного)
            const std::string note = answer["photo_note"].get<std::string>();
            if (note.size() < 32 && note.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789") == std::string::npos) Log::Write("телеграм: аватар с сервера — " + note);
        }
        if (answer.contains("photo") && answer["photo"].is_string()) { // аватар через Bot API: ссылка виджета часто отдаёт 404
            const std::string b64 = answer["photo"].get<std::string>();
            DWORD size = 0;
            if (b64.size() < 400 * 1024 && CryptStringToBinaryA(b64.data(), static_cast<DWORD>(b64.size()), CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr) && size > 0) {
                person.picture.resize(size);
                if (!CryptStringToBinaryA(b64.data(), static_cast<DWORD>(b64.size()), CRYPT_STRING_BASE64, reinterpret_cast<BYTE*>(person.picture.data()), &size, nullptr, nullptr)) person.picture.clear();
                else person.picture.resize(size);
            }
        }
        error.clear();
        return true;
    }

    // Аватар — файлом рядом с программой; поток интерфейса подхватит новую версию в Avatar()
    std::atomic<int> g_avatarVersion{ 1 };
    std::wstring AvatarPath() { return Text::DataFile(L"tg-avatar.jpg"); }

    void SaveAvatar(const std::string& url, const std::string& picture = {}) {
        const std::wstring path = AvatarPath();
        if (url.empty() && picture.empty()) { DeleteFileW(path.c_str()); ++g_avatarVersion; return; }
        const std::string bytes = !picture.empty() ? picture : Http::Get(url, 10000);
        if (bytes.size() < 64 || bytes.size() > 1'500'000) { Log::Write("телеграм: аватар не скачался"); return; } // останется буква
        const std::wstring temp = path + L".tmp";
        {
            std::ofstream file(temp, std::ios::binary | std::ios::trunc);
            file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            if (!file) return;
        }
        if (MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) { ++g_avatarVersion; Log::Write("телеграм: аватар сохранён"); }
    }

    std::string Hex8(const std::string& s) {
        static const char* d = "0123456789abcdef";
        std::string out;
        for (unsigned char c : s.substr(0, 512)) { out += d[c >> 4]; out += d[c & 15]; }
        return out;
    }

    std::string Unhex8(const std::string& h) {
        auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        std::string out;
        for (size_t i = 0; i + 1 < h.size(); i += 2) {
            const int a = v(h[i]), b = v(h[i + 1]);
            if (a < 0 || b < 0) return {};
            out += static_cast<char>(a << 4 | b);
        }
        return out;
    }

    void Remember(const Person& person) {
        const std::string id = std::to_string(person.id);
        if (!Telegram::IsAllowedId(person.id)) {
            const std::string list = Text::Trim(Config::Value("telegram", "owner", ""));
            Config::SetValue("telegram", "owner", list.empty() ? id : list + ", " + id);
        }
        Config::SetValue("telegram", "account_id", id);
        Config::SetValue("telegram", "account_name", person.label);
        Config::SetValue("telegram", "account_name8", Hex8(person.label)); // в ini (cp1251) чужие буквы и эмодзи превращаются в «?»
        Config::SetValue("telegram", "account_photo", person.photo);
        Log::Write("телеграм: вход выполнен");
        Telegram::Reload();
    }

    void SendPage(SOCKET client, int status, const char* title, const char* text) {
        const std::string html =
            std::string("<!doctype html><html lang=\"") + Lang::Code() + "\"><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
            "<title>ZAVIRIA</title><style>"
            ":root{--bg:#f4f3f0;--ink:#1d1c1a;--muted:#6b6862;--line:#e2dfd8;--card:#fbfaf8}"
            "@media(prefers-color-scheme:dark){:root{--bg:#141416;--ink:#ecebe8;--muted:#9a9893;--line:#2a2a2e;--card:#1b1b1e}}"
            "body{margin:0;min-height:100vh;display:grid;place-items:center;background:var(--bg);color:var(--ink);font:16px/1.5 system-ui,sans-serif}"
            "main{max-width:420px;margin:24px;padding:40px;border:1px solid var(--line);border-radius:28px;background:var(--card)}"
            "h1{margin:0 0 8px;font-size:28px;letter-spacing:-.02em}p{margin:0;color:var(--muted)}</style>"
            "<main><h1>" + Lang::Tr(title) + "</h1><p>" + Lang::Tr(text) + "</p></main></html>";
        const std::string response = "HTTP/1.1 " + std::to_string(status) + (status == 200 ? " OK" : " Bad Request") +
                                     "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + std::to_string(html.size()) +
                                     "\r\nContent-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'"
                                     "\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n" + html;
        send(client, response.data(), static_cast<int>(response.size()), 0);
    }

    // Ждём один правильный ответ браузера: чужие и случайные запросы (favicon, сканеры) просто отбиваем
    void Listen(int generation, SOCKET listener, std::string state, std::string server) {
        const ULONGLONG until = GetTickCount64() + kWaitMs;
        Fields fields;
        bool got = false;
        while (!got && generation == g_generation.load() && GetTickCount64() < until) {
            fd_set set;
            FD_ZERO(&set);
            FD_SET(listener, &set);
            timeval wait{ 0, 500 * 1000 };
            if (select(0, &set, nullptr, nullptr, &wait) <= 0) continue;
            SOCKET client = accept(listener, nullptr, nullptr);
            if (client == INVALID_SOCKET) continue;
            const DWORD timeout = 5000;
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
            std::string request;
            char buffer[2048];
            while (request.size() < 8192 && request.find("\r\n\r\n") == std::string::npos) {
                const int read = recv(client, buffer, sizeof(buffer), 0);
                if (read <= 0) break;
                request.append(buffer, read);
            }
            const size_t lineEnd = request.find("\r\n");
            const std::string line = request.substr(0, lineEnd == std::string::npos ? 0 : lineEnd);
            const size_t space = line.find(' ', 4);
            const std::string target = line.rfind("GET ", 0) == 0 && space != std::string::npos ? line.substr(4, space - 4) : std::string();
            const size_t question = target.find('?');
            const std::string query = question == std::string::npos ? std::string() : target.substr(question + 1);
            Fields incoming;
            if (target.substr(0, question) == kCallbackPath && ParseQuery(query, incoming) && incoming.count("state") && SameSecret(incoming["state"], state)) {
                incoming.erase("state");
                fields = std::move(incoming);
                got = true;
                if (!fields.count("hash") || !fields.count("id")) SendPage(client, 400, "Вход отменён", "Вернись в ZAVIRIA и попробуй ещё раз.");
                else SendPage(client, 200, "Почти готово", "Можно закрыть вкладку и вернуться в ZAVIRIA.");
            } else {
                SendPage(client, 400, "Ссылка устарела", "Нажми «Войти через Telegram» в ZAVIRIA ещё раз.");
            }
            shutdown(client, SD_BOTH);
            closesocket(client);
        }
        closesocket(listener);
        if (generation != g_generation.load()) return;
        if (!got) { SetState(generation, TelegramLogin::Phase::Failed, "Время на вход вышло. Попробуй ещё раз"); return; }
        if (!fields.count("hash") || !fields.count("id")) { SetState(generation, TelegramLogin::Phase::Failed, "Вход отменён"); return; }
        SetState(generation, TelegramLogin::Phase::Checking);
        Person person;
        std::string error;
        bool ok = false;
        try { ok = Verify(server, fields, person, error); } catch (...) { error = "Не получилось войти. Попробуй ещё раз"; } // поля не того типа
        if (!ok) {
            Log::Write("телеграм: вход не удался — " + error);
            SetState(generation, TelegramLogin::Phase::Failed, error);
            return;
        }
        if (generation != g_generation.load()) return;
        Remember(person);
        SetState(generation, TelegramLogin::Phase::Idle);
        SaveAvatar(person.photo, person.picture);
    }
}

namespace {
    // Всё, что ходит в сеть, — в фоне: порт на этом компьютере, браузер, проверка на сервере входа
    void Run(int generation, std::string server) {
        auto fail = [generation](const char* why) { SetState(generation, TelegramLogin::Phase::Failed, why); };
        static const bool network = [] { WSADATA data; return WSAStartup(MAKEWORD(2, 2), &data) == 0; }();
        SOCKET listener = network ? socket(AF_INET, SOCK_STREAM, IPPROTO_TCP) : INVALID_SOCKET;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // только этот компьютер
        address.sin_port = 0;                              // любой свободный порт
        int size = sizeof(address);
        if (listener != INVALID_SOCKET) {
            const BOOL exclusive = TRUE;
            setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
        }
        if (listener == INVALID_SOCKET || bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
            getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) != 0 || listen(listener, 8) != 0 || ntohs(address.sin_port) < 1024) {
            if (listener != INVALID_SOCKET) closesocket(listener);
            return fail("Не получилось подготовить вход");
        }
        const std::string stateBytes = Random(32);
        if (stateBytes.empty()) { closesocket(listener); return fail("Не получилось подготовить вход"); }
        const std::string state = Base64Url(stateBytes); // 43 знака base64url — сервер входа пропускает только такие
        const std::string url = server + "/login?port=" + std::to_string(ntohs(address.sin_port)) + "&state=" + state;
        if (generation != g_generation.load()) { closesocket(listener); return; }
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", Text::ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
            closesocket(listener);
            return fail("Не получилось открыть браузер");
        }
        Listen(generation, listener, state, server);
    }
}

bool TelegramLogin::Available() { return !Server().empty(); }

bool TelegramLogin::Begin() {
    const std::string server = Server();
    if (server.empty()) return false;
    int generation;
    {
        std::lock_guard lock(g_mutex);
        generation = ++g_generation;
        g_state = { Phase::Waiting, {} };
    }
    std::thread(Run, generation, server).detach();
    return true;
}

void TelegramLogin::Cancel() {
    std::lock_guard lock(g_mutex);
    ++g_generation;
    g_state = {};
}

TelegramLogin::State TelegramLogin::Current() {
    std::lock_guard lock(g_mutex);
    return g_state;
}

std::string TelegramLogin::Account() {
    const long long id = std::atoll(Config::Value("telegram", "account_id", "").c_str());
    if (id <= 0 || !Telegram::IsAllowedId(id)) return {}; // убрали из «Кому можно» руками — значит, вышли
    std::string name = Unhex8(Config::Value("telegram", "account_name8", ""));
    if (name.empty()) {
        name = Config::Value("telegram", "account_name", "");
        // старые записи: имя уже испорчено вопросами — остаётся только ник
        const size_t at = name.find(" (@");
        if (at != std::string::npos && name.find_first_not_of("? ") >= at) name = name.substr(at + 2, name.size() - at - 3);
        else if (!name.empty() && name.find_first_not_of("? ") == std::string::npos) name.clear();
    }
    return name.empty() ? std::string("Telegram") : name;
}

void* TelegramLogin::Avatar() {
    static int s_loaded = 0;
    static void* s_texture = nullptr;
    const int version = g_avatarVersion.load();
    if (version == s_loaded) return s_texture;
    s_loaded = version;
    if (s_texture) { static_cast<IUnknown*>(s_texture)->Release(); s_texture = nullptr; }
    if (Account().empty()) return nullptr;
    ComScope com;
    Com<IWICImagingFactory> factory;
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICBitmapScaler> scaler;
    Com<IWICFormatConverter> converter;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(AvatarPath().c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0 || w > 4096 || h > 4096)
        return nullptr;
    const UINT side = 128; // хватает на кружок 40 px при любом масштабе
    if (FAILED(factory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(frame.p, side, side, WICBitmapInterpolationModeFant)) ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(scaler.p, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        return nullptr;
    std::vector<unsigned char> pixels(static_cast<size_t>(side) * side * 4);
    if (FAILED(converter->CopyPixels(nullptr, side * 4, static_cast<UINT>(pixels.size()), pixels.data()))) return nullptr;
    s_texture = Graphics::CreateTexture(pixels.data(), static_cast<int>(side), static_cast<int>(side));
    return s_texture;
}

void TelegramLogin::SignOut() {
    const std::string id = Text::Trim(Config::Value("telegram", "account_id", ""));
    if (!id.empty()) {
        const std::string list = Config::Value("telegram", "owner", "");
        std::string kept;
        for (size_t at = 0; at < list.size();) {
            size_t end = list.find_first_of(",; ", at);
            if (end == std::string::npos) end = list.size();
            const std::string item = list.substr(at, end - at);
            if (!item.empty() && item != id) kept += (kept.empty() ? "" : ", ") + item;
            at = end + 1;
        }
        Config::SetValue("telegram", "owner", kept);
    }
    Config::SetValue("telegram", "account_id", "");
    Config::SetValue("telegram", "account_name", "");
    Config::SetValue("telegram", "account_name8", "");
    Config::SetValue("telegram", "account_photo", "");
    std::thread([] { SaveAvatar({}); }).detach(); // файл удаляем в фоне, интерфейс не ждёт
    Telegram::Reload();
}
