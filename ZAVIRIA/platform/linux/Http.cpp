#include "Http.h"

#include "../Os.h"

#include <curl/curl.h>

#include <memory>
#include <string>
#include <vector>
#include <mutex>

namespace {
    void GlobalInit() {
        static std::once_flag once;
        std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    }

    struct Sink {
        const Http::OnData* onData = nullptr;
        bool stopped = false;
    };

    size_t OnWrite(char* data, size_t size, size_t count, void* user) {
        auto* sink = static_cast<Sink*>(user);
        const size_t n = size * count;
        if (sink->stopped) return 0;
        if (!(*sink->onData)(std::string(data, n))) { sink->stopped = true; return 0; } // CURLE_WRITE_ERROR — ожидаемо
        return n;
    }

    struct Request {
        std::string url, method = "GET", body, userAgent = "ZAVIRIA/1.6";
        std::vector<std::string> headers;
        long timeoutMs = 8000, connectMs = 8000;
        bool noProxy = false;
    };

    // 0 — сеть не ответила; иначе HTTP-статус (как WinHTTP-версия: даже если приёмник остановил чтение)
    int Perform(const Request& r, const Http::OnData& onData) {
        GlobalInit();
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), &curl_easy_cleanup);
        if (!curl) return 0;
        CURL* c = curl.get();
        curl_easy_setopt(c, CURLOPT_URL, r.url.c_str());
        curl_easy_setopt(c, CURLOPT_USERAGENT, r.userAgent.c_str());
        curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, r.timeoutMs);
        curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, r.connectMs);
        curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L); // как WinHTTP-версия с параметрами по умолчанию — без чужих переходов
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
        if (r.noProxy) curl_easy_setopt(c, CURLOPT_NOPROXY, "*");
        if (r.method == "GET") curl_easy_setopt(c, CURLOPT_HTTPGET, 1L);
        else {
            curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, r.method.c_str());
            if (!r.body.empty() || r.method == "POST" || r.method == "PUT") {
                curl_easy_setopt(c, CURLOPT_POSTFIELDS, r.body.data());
                curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(r.body.size()));
            }
        }
        curl_slist* list = nullptr;
        for (const auto& h : r.headers) if (!h.empty()) list = curl_slist_append(list, h.c_str());
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, &curl_slist_free_all);
        if (list) curl_easy_setopt(c, CURLOPT_HTTPHEADER, list);
        Sink sink{ &onData };
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, &OnWrite);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
        const CURLcode code = curl_easy_perform(c);
        long status = 0;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
        if (code != CURLE_OK && !(code == CURLE_WRITE_ERROR && sink.stopped) && status == 0) return 0;
        return static_cast<int>(status);
    }

    // «A: b\r\nC: d\r\n» → строки заголовков; перевод строки внутри значения не пропускаем
    std::vector<std::string> SplitHeaders(const std::string& raw) {
        std::vector<std::string> out;
        size_t start = 0;
        while (start < raw.size()) {
            size_t end = raw.find('\n', start);
            if (end == std::string::npos) end = raw.size();
            std::string line = raw.substr(start, end - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) out.push_back(std::move(line));
            start = end + 1;
        }
        return out;
    }

    std::string Collect(const Request& r, int* status = nullptr, size_t cap = 0) {
        std::string body;
        const int s = Perform(r, [&](const std::string& chunk) { body += chunk; return cap == 0 || body.size() < cap; });
        if (status) *status = s;
        return body;
    }
}

int Http::Local(unsigned short port, const wchar_t* method, const wchar_t* path, const std::string& body, int timeoutMs, const OnData& onData) {
    Request r;
    r.url = "http://127.0.0.1:" + std::to_string(port) + Os::ToUtf8(path);
    r.method = Os::ToUtf8(method);
    r.body = body;
    r.headers = { "Content-Type: application/json; charset=utf-8" };
    if (const std::string& key = LocalToken(); !key.empty()) r.headers.push_back("Authorization: Bearer " + key);
    r.timeoutMs = timeoutMs;
    r.connectMs = 1000;
    r.noProxy = true;
    return Perform(r, onData);
}

int Http::Remote(const std::string& url, const wchar_t* method, const std::string& body, const std::wstring& extraHeaders, int timeoutMs,
                 const OnData& onData) {
    Request r;
    r.url = url;
    r.method = Os::ToUtf8(method);
    r.body = body;
    r.headers = SplitHeaders(Os::ToUtf8(extraHeaders));
    r.headers.insert(r.headers.begin(), "Content-Type: application/json; charset=utf-8");
    r.userAgent = "ZAVIRIA/1.5";
    r.timeoutMs = timeoutMs;
    return Perform(r, onData);
}

std::string Http::HttpsPost(const wchar_t* host, const std::wstring& path, const std::string& body, const std::string& contentType, int timeoutMs) {
    Request r;
    r.url = "https://" + Os::ToUtf8(host) + Os::ToUtf8(path);
    r.method = "POST";
    r.body = body;
    if (contentType.find_first_of("\r\n") == std::string::npos) r.headers = { "Content-Type: " + contentType };
    r.timeoutMs = timeoutMs;
    r.connectMs = 6000;
    return Collect(r);
}

std::string Http::HttpsGet(const wchar_t* host, const std::wstring& path, int timeoutMs) {
    Request r;
    r.url = "https://" + Os::ToUtf8(host) + Os::ToUtf8(path);
    r.timeoutMs = timeoutMs;
    r.connectMs = 4000;
    return Collect(r);
}

std::string Http::Get(const std::string& url, int timeoutMs) {
    Request r;
    for (unsigned char c : url) { // русские буквы в адресе статьи — %XX, остальное как есть
        if (c < 0x80) { r.url.push_back(static_cast<char>(c)); continue; }
        static const char* kHex = "0123456789ABCDEF";
        r.url += '%'; r.url += kHex[c >> 4]; r.url += kHex[c & 15];
    }
    r.headers = { "Accept-Language: ru,en;q=0.8" };
    r.userAgent = "ZAVIRIA/1.6 (Linux voice assistant)";
    r.timeoutMs = timeoutMs;
    r.connectMs = 4000;
    int status = 0;
    std::string body = Collect(r, &status, 2'000'000);
    return status == 200 ? body : std::string();
}
