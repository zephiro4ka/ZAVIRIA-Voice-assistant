#include "Security.h"

#include <cstring>

#include "Platform.h"
#include "Settings.h"
#include "TextUtils.h"
#include "../platform/Crypto.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <system_error>

namespace {
    struct KnownFile { const wchar_t* path; const char* sha256; };
    const KnownFile kKnownFiles[] = {
#include "IntegrityHashes.inc"
    };

    std::atomic<bool> g_accepted{ false };

    // ------------------------------------------------------------ код из аутентификатора
    constexpr uint64_t kPassMs = 15 * 60 * 1000, kBlockMs = 15 * 60 * 1000;
    constexpr int kMaxFails = 5;
    std::mutex g_mutex;
    uint64_t g_passedUntil = 0, g_blockedUntil = 0;
    long long g_lastStep = 0;
    int g_fails = 0;
    std::string g_pending;

    const char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

    std::vector<unsigned char> DecodeBase32(const std::string& text) {
        std::vector<unsigned char> out;
        unsigned buffer = 0;
        int bits = 0;
        for (char c : text) {
            const char* at = strchr(kAlphabet, c);
            if (!at || !c) continue;
            buffer = (buffer << 5) | static_cast<unsigned>(at - kAlphabet);
            bits += 5;
            if (bits >= 8) { out.push_back(static_cast<unsigned char>((buffer >> (bits - 8)) & 0xFF)); bits -= 8; buffer &= (1u << bits) - 1; }
        }
        return out;
    }

    std::string TotpCode(const std::string& secret, long long step) {
        const std::vector<unsigned char> key = DecodeBase32(secret);
        unsigned char message[8];
        for (int i = 0; i < 8; ++i) message[i] = static_cast<unsigned char>((step >> ((7 - i) * 8)) & 0xFF);
        unsigned char digest[20];
        if (!Crypto::HmacSha1(key.data(), key.size(), message, 8, digest)) return {};
        const int offset = digest[19] & 15;
        const unsigned number = ((digest[offset] & 0x7Fu) << 24) | (digest[offset + 1] << 16) | (digest[offset + 2] << 8) | digest[offset + 3];
        char text[8];
        sprintf_s(text, "%06u", number % 1000000u);
        return text;
    }

    long long NowStep() { return static_cast<long long>(std::time(nullptr)) / 30; }

    long long MatchStep(const std::string& secret, const std::string& code, long long after) {
        const long long now = NowStep();
        for (long long step = now - 1; step <= now + 1; ++step)
            if (step > after && TotpCode(secret, step) == code) return step;
        return 0;
    }
}

bool Security::IsProtected(const std::string& stored) { return Crypto::IsProtected(stored); }
std::string Security::Protect(const std::string& plain) { return Crypto::Protect(plain); }
std::string Security::Unprotect(const std::string& stored) { return Crypto::Unprotect(stored); }

std::string Security::FileSha256(const std::wstring& path) { return Crypto::Sha256FileHex(path); }

void Security::HardenDllSearch() { Crypto::HardenLibrarySearch(); }

std::vector<std::string> Security::ChangedFiles() {
    std::vector<std::string> changed;
    if (g_accepted) return changed;
    const std::wstring base = Text::RuntimeDirectory() + Os::kSepStr;
    for (const KnownFile& known : kKnownFiles) {
        std::wstring path = base + known.path;
        for (wchar_t& c : path) if (c == L'\\') c = Os::kSep; // в списке пути с «\»
        std::error_code error;
        if (!std::filesystem::exists(Os::FsPath(path), error)) continue; // необязательный файл не поставлен
        if (Crypto::Sha256FileHex(path) != known.sha256) changed.push_back(Text::ToUtf8(known.path));
    }
    return changed;
}

void Security::AcceptChangedFiles() { g_accepted = true; }

bool Security::TwoFactorEnabled() {
    return Config::Value("telegram", "totp_on", "0") == "1" && !Config::Value("telegram", "totp_secret", "").empty();
}

std::string Security::NewTwoFactorSecret() {
    unsigned char bytes[20];
    if (!Crypto::Random(bytes, sizeof(bytes))) return {};
    std::string out;
    unsigned buffer = 0;
    int bits = 0;
    for (unsigned char byte : bytes) {
        buffer = (buffer << 8) | byte;
        bits += 8;
        while (bits >= 5) { out += kAlphabet[(buffer >> (bits - 5)) & 31]; bits -= 5; }
        buffer &= (1u << bits) - 1;
    }
    if (bits > 0) out += kAlphabet[(buffer << (5 - bits)) & 31];
    return out;
}

bool Security::EnableTwoFactor(const std::string& secret, const std::string& code) {
    const long long step = MatchStep(secret, Text::Trim(code), 0);
    if (step == 0) return false;
    Config::SetValue("telegram", "totp_secret", secret);
    Config::SetValue("telegram", "totp_on", "1");
    std::lock_guard lock(g_mutex);
    g_lastStep = step;
    g_passedUntil = 0;
    return true;
}

void Security::DisableTwoFactor() {
    Config::SetValue("telegram", "totp_on", "0");
    Config::SetValue("telegram", "totp_secret", "");
    std::lock_guard lock(g_mutex);
    g_passedUntil = 0;
    g_pending.clear();
}

bool Security::Passed() {
    std::lock_guard lock(g_mutex);
    return Os::TickMs() < g_passedUntil;
}

bool Security::CheckCode(const std::string& code, std::string& message) {
    const std::string secret = Config::Value("telegram", "totp_secret", "");
    std::lock_guard lock(g_mutex);
    const uint64_t now = Os::TickMs();
    if (now < g_blockedUntil) { message = "Слишком много ошибок. Подожди " + std::to_string((g_blockedUntil - now) / 60000 + 1) + " мин."; return false; }
    const long long step = secret.empty() ? 0 : MatchStep(secret, Text::Trim(code), g_lastStep);
    if (step == 0) {
        if (++g_fails >= kMaxFails) { g_fails = 0; g_blockedUntil = now + kBlockMs; g_pending.clear(); }
        message = "Неверный код.";
        return false;
    }
    g_lastStep = step;
    g_fails = 0;
    g_passedUntil = now + kPassMs;
    return true;
}

std::string Security::Base64(const unsigned char* data, size_t size) { return Crypto::Base64(data, size); }

namespace {
    std::mutex g_phoneMutex;
    std::string g_phoneCode;
    uint64_t g_phoneUntil = 0;
    int g_phoneFails = 0;
    constexpr uint64_t kPhoneCodeMs = 5 * 60 * 1000;
}

std::string Security::OpenPhoneCode() {
    static const char kChars[] = "ABCDEFGHJKMNPQRSTUVWXYZ23456789"; // без похожих букв и цифр
    unsigned char bytes[8];
    if (!Crypto::Random(bytes, sizeof(bytes))) return {};
    std::string code;
    for (unsigned char byte : bytes) code += kChars[byte % (sizeof(kChars) - 1)];
    std::lock_guard lock(g_phoneMutex);
    g_phoneCode = code;
    g_phoneUntil = Os::TickMs() + kPhoneCodeMs;
    g_phoneFails = 0;
    return code;
}

std::string Security::PhoneCode() {
    std::lock_guard lock(g_phoneMutex);
    if (Os::TickMs() >= g_phoneUntil) g_phoneCode.clear();
    return g_phoneCode;
}

bool Security::ConsumePhoneCode(const std::string& code, std::string& message) {
    std::lock_guard lock(g_phoneMutex);
    if (g_phoneCode.empty() || Os::TickMs() >= g_phoneUntil) { message = "Код устарел. Получи новый на компьютере."; return false; }
    if (code != g_phoneCode) {
        if (++g_phoneFails >= 5) g_phoneCode.clear();
        message = "Неверный код.";
        return false;
    }
    g_phoneCode.clear(); // одноразовый
    return true;
}

namespace {
    // AES-256-GCM: nonce(12) | шифротекст | метка(16). encrypt=false — расшифровка с проверкой метки
    bool Gcm(const unsigned char* key32, bool encrypt, const std::vector<unsigned char>& in, std::vector<unsigned char>& out) {
        unsigned char nonce[12], tag[16];
        const unsigned char* data = in.data();
        size_t size = in.size();
        if (encrypt) { if (!Crypto::Random(nonce, 12)) return false; }
        else {
            if (size < 28) return false;
            std::memcpy(nonce, data, 12);
            std::memcpy(tag, data + size - 16, 16);
            data += 12;
            size -= 28;
        }
        std::vector<unsigned char> result(size);
        if (!Crypto::AesGcm(key32, encrypt, nonce, data, size, result.data(), tag)) return false;
        if (encrypt) { out.assign(nonce, nonce + 12); out.insert(out.end(), result.begin(), result.end()); out.insert(out.end(), tag, tag + 16); }
        else out = std::move(result);
        return true;
    }
}

std::string Security::Seal(const unsigned char* key32, const std::string& text) {
    std::vector<unsigned char> out;
    if (!Gcm(key32, true, std::vector<unsigned char>(text.begin(), text.end()), out)) return {};
    return Base64(out.data(), out.size());
}

bool Security::Open(const unsigned char* key32, const std::string& sealed, std::string& text) {
    std::vector<unsigned char> raw, out;
    if (!Crypto::FromBase64(sealed, raw) || !Gcm(key32, false, raw, out)) return false;
    text.assign(out.begin(), out.end());
    return true;
}

std::string Security::SealForPhone(const std::string& text) {
    const std::string keyText = "zaviria-url" + Config::Value("phone", "key", "");
    unsigned char aes[32];
    if (!Crypto::Sha256(keyText.data(), keyText.size(), aes)) return {};
    return Seal(aes, text);
}

bool Security::PhoneCodeFailed() {
    std::lock_guard lock(g_phoneMutex);
    if (++g_phoneFails >= 5) g_phoneCode.clear(); // пять неверных попыток — код сгорает
    return g_phoneCode.empty();
}

void Security::ClosePhoneCode() {
    std::lock_guard lock(g_phoneMutex);
    g_phoneCode.clear();
}

void Security::RememberCommand(const std::string& text) {
    std::lock_guard lock(g_mutex);
    g_pending = text;
}

bool Security::AwaitingCode() {
    std::lock_guard lock(g_mutex);
    return !g_pending.empty();
}

std::string Security::TakeCommand() {
    std::lock_guard lock(g_mutex);
    std::string text;
    text.swap(g_pending);
    return text;
}
