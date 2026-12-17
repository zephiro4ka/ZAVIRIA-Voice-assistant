#include "../Crypto.h"
#include "../Os.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <libsecret/secret.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>

// Секреты: случайный 32-байтный ключ лежит в хранилище Secret Service (KWallet в KDE, GNOME Keyring),
// значения в ini шифруются им через AES-256-GCM: «keyring:» + Base64(nonce | шифротекст | метка).

namespace {
    const char kPrefix[] = "keyring:";

    const SecretSchema* KeySchema() {
        static const SecretSchema schema = {
            "org.zaviria.Secrets", SECRET_SCHEMA_NONE,
            { { "purpose", SECRET_SCHEMA_ATTRIBUTE_STRING }, { nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING } },
            0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr
        };
        return &schema;
    }

    std::mutex g_keyMutex;
    unsigned char g_key[32];
    bool g_haveKey = false;

    // ключ из хранилища; нет — создаём и кладём. false — хранилища нет (нет сессии D-Bus, отказ пользователя)
    bool MasterKey(unsigned char out[32]) {
        std::lock_guard lock(g_keyMutex);
        if (g_haveKey) { std::memcpy(out, g_key, 32); return true; }
        GError* error = nullptr;
        gchar* found = secret_password_lookup_sync(KeySchema(), nullptr, &error, "purpose", "master-key", nullptr);
        if (error) { g_error_free(error); return false; }
        std::vector<unsigned char> raw;
        if (found) {
            const bool ok = Crypto::FromBase64(found, raw) && raw.size() == 32;
            secret_password_free(found);
            if (!ok) return false; // испорченную запись не перезаписываем: старые секреты ещё могут быть нужны
        } else {
            raw.resize(32);
            if (!Crypto::Random(raw.data(), 32)) return false;
            const std::string encoded = Crypto::Base64(raw.data(), raw.size());
            const gboolean stored = secret_password_store_sync(KeySchema(), SECRET_COLLECTION_DEFAULT, "ZAVIRIA: ключ секретов",
                                                               encoded.c_str(), nullptr, &error, "purpose", "master-key", nullptr);
            if (error) g_error_free(error);
            if (!stored) { OPENSSL_cleanse(raw.data(), raw.size()); return false; }
        }
        std::memcpy(g_key, raw.data(), 32);
        OPENSSL_cleanse(raw.data(), raw.size());
        g_haveKey = true;
        std::memcpy(out, g_key, 32);
        return true;
    }

    int Base64Value(char c) {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    }
}

bool Crypto::Random(void* out, size_t size) { return RAND_bytes(static_cast<unsigned char*>(out), static_cast<int>(size)) == 1; }

bool Crypto::Sha256(const void* data, size_t size, unsigned char out[32]) {
    unsigned int length = 0;
    return EVP_Digest(data, size, out, &length, EVP_sha256(), nullptr) == 1 && length == 32;
}

std::string Crypto::Sha256FileHex(const std::wstring& path) {
    std::unique_ptr<FILE, int (*)(FILE*)> file(std::fopen(Os::ToUtf8(path).c_str(), "rb"), &std::fclose);
    if (!file) return {};
    std::unique_ptr<EVP_MD_CTX, void (*)(EVP_MD_CTX*)> ctx(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    if (!ctx || EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1) return {};
    std::vector<unsigned char> buffer(1 << 20);
    size_t got = 0;
    while ((got = std::fread(buffer.data(), 1, buffer.size(), file.get())) > 0)
        if (EVP_DigestUpdate(ctx.get(), buffer.data(), got) != 1) return {};
    if (std::ferror(file.get())) return {};
    unsigned char digest[32];
    unsigned int length = 0;
    if (EVP_DigestFinal_ex(ctx.get(), digest, &length) != 1 || length != 32) return {};
    std::string result;
    char hex[3];
    for (unsigned char byte : digest) { std::snprintf(hex, sizeof(hex), "%02x", byte); result += hex; }
    return result;
}

void* Crypto::Sha256Begin() {
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (ctx && EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1) return ctx;
    EVP_MD_CTX_free(ctx);
    return nullptr;
}

void Crypto::Sha256Update(void* state, const void* data, size_t size) {
    if (state) EVP_DigestUpdate(static_cast<EVP_MD_CTX*>(state), data, size);
}

std::string Crypto::Sha256EndHex(void* state) {
    if (!state) return {};
    auto* ctx = static_cast<EVP_MD_CTX*>(state);
    unsigned char digest[32];
    unsigned int length = 0;
    std::string result;
    if (EVP_DigestFinal_ex(ctx, digest, &length) == 1 && length == 32) {
        char hex[3];
        for (unsigned char byte : digest) { std::snprintf(hex, sizeof(hex), "%02x", byte); result += hex; }
    }
    EVP_MD_CTX_free(ctx);
    return result;
}

bool Crypto::HmacSha1(const void* key, size_t keySize, const void* data, size_t size, unsigned char out[20]) {
    unsigned int length = 0;
    return HMAC(EVP_sha1(), key, static_cast<int>(keySize), static_cast<const unsigned char*>(data), size, out, &length) && length == 20;
}

bool Crypto::AesGcm(const unsigned char* key32, bool encrypt, const unsigned char nonce[12],
                    const unsigned char* in, size_t size, unsigned char* out, unsigned char tag[16]) {
    std::unique_ptr<EVP_CIPHER_CTX, void (*)(EVP_CIPHER_CTX*)> ctx(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    if (!ctx) return false;
    int length = 0;
    if (encrypt) {
        if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key32, nonce) != 1) return false;
        if (size && EVP_EncryptUpdate(ctx.get(), out, &length, in, static_cast<int>(size)) != 1) return false;
        unsigned char rest[16];
        if (EVP_EncryptFinal_ex(ctx.get(), rest, &length) != 1) return false;
        return EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, 16, tag) == 1;
    }
    if (EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key32, nonce) != 1) return false;
    if (size && EVP_DecryptUpdate(ctx.get(), out, &length, in, static_cast<int>(size)) != 1) return false;
    if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, 16, tag) != 1) return false;
    unsigned char rest[16];
    if (EVP_DecryptFinal_ex(ctx.get(), rest, &length) != 1) { if (size) OPENSSL_cleanse(out, size); return false; } // метка не сошлась
    return true;
}

std::string Crypto::Base64(const unsigned char* data, size_t size) {
    static const char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    for (size_t i = 0; i < size; i += 3) {
        const unsigned v = (data[i] << 16) | (i + 1 < size ? data[i + 1] << 8 : 0) | (i + 2 < size ? data[i + 2] : 0);
        out += kChars[(v >> 18) & 63];
        out += kChars[(v >> 12) & 63];
        out += i + 1 < size ? kChars[(v >> 6) & 63] : '=';
        out += i + 2 < size ? kChars[v & 63] : '=';
    }
    return out;
}

// как CryptStringToBinaryA: пробелы и переводы строк пропускаем, чужие символы — ошибка
bool Crypto::FromBase64(const std::string& text, std::vector<unsigned char>& out) {
    out.clear();
    unsigned buffer = 0;
    int bits = 0, pad = 0;
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == '=') { ++pad; continue; }
        const int value = Base64Value(c);
        if (value < 0 || pad) return false;
        buffer = (buffer << 6) | static_cast<unsigned>(value);
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back(static_cast<unsigned char>((buffer >> bits) & 0xFF)); buffer &= (1u << bits) - 1; }
    }
    return !out.empty() && pad <= 2;
}

bool Crypto::IsProtected(const std::string& stored) { return stored.rfind(kPrefix, 0) == 0 || stored.rfind("dpapi:", 0) == 0; }

std::string Crypto::Protect(const std::string& plain) {
    unsigned char key[32], nonce[12], tag[16];
    if (!MasterKey(key)) return {};
    std::vector<unsigned char> sealed(12 + plain.size() + 16);
    bool ok = Random(nonce, 12) &&
              AesGcm(key, true, nonce, reinterpret_cast<const unsigned char*>(plain.data()), plain.size(), sealed.data() + 12, tag);
    OPENSSL_cleanse(key, sizeof(key));
    if (!ok) return {};
    std::memcpy(sealed.data(), nonce, 12);
    std::memcpy(sealed.data() + 12 + plain.size(), tag, 16);
    return kPrefix + Base64(sealed.data(), sealed.size());
}

std::string Crypto::Unprotect(const std::string& stored) {
    if (stored.rfind(kPrefix, 0) != 0) return {}; // «dpapi:» — секрет из Windows, здесь не расшифровать
    std::vector<unsigned char> raw;
    if (!FromBase64(stored.substr(sizeof(kPrefix) - 1), raw) || raw.size() < 28) return {};
    unsigned char key[32], tag[16];
    if (!MasterKey(key)) return {};
    const size_t size = raw.size() - 28;
    std::memcpy(tag, raw.data() + 12 + size, 16);
    std::string plain(size, '\0');
    const bool ok = AesGcm(key, false, raw.data(), raw.data() + 12, size, reinterpret_cast<unsigned char*>(plain.data()), tag);
    OPENSSL_cleanse(key, sizeof(key));
    return ok ? plain : std::string();
}

void Crypto::HardenLibrarySearch() {} // в Linux библиотеки ищет загрузчик по RUNPATH и системным путям, текущая папка не участвует
