#include "../Crypto.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#include <dpapi.h>
#include <bcrypt.h>

#include <algorithm>
#include <cstdio>

#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace {
    const char kPrefix[] = "dpapi:";
}

bool Crypto::Random(void* out, size_t size) {
    return BCryptGenRandom(nullptr, static_cast<PUCHAR>(out), static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

bool Crypto::Sha256(const void* data, size_t size, unsigned char out[32]) {
    return BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, static_cast<PUCHAR>(const_cast<void*>(data)), static_cast<ULONG>(size), out, 32) == 0;
}

std::string Crypto::Sha256FileHex(const std::wstring& path) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    std::string result;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 && BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
        std::vector<UCHAR> buffer(1 << 20);
        DWORD got = 0;
        bool ok = true;
        while (ok && ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &got, nullptr) && got > 0) ok = BCryptHashData(hash, buffer.data(), got, 0) == 0;
        UCHAR digest[32];
        if (ok && BCryptFinishHash(hash, digest, 32, 0) == 0) {
            char hex[3];
            for (UCHAR byte : digest) { sprintf_s(hex, "%02x", byte); result += hex; }
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(file);
    return result;
}

namespace {
    struct HashState { BCRYPT_ALG_HANDLE alg = nullptr; BCRYPT_HASH_HANDLE hash = nullptr; };
}

void* Crypto::Sha256Begin() {
    auto* state = new HashState;
    if (BCryptOpenAlgorithmProvider(&state->alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 && BCryptCreateHash(state->alg, &state->hash, nullptr, 0, nullptr, 0, 0) == 0) return state;
    if (state->alg) BCryptCloseAlgorithmProvider(state->alg, 0);
    delete state;
    return nullptr;
}

void Crypto::Sha256Update(void* state, const void* data, size_t size) {
    if (state) BCryptHashData(static_cast<HashState*>(state)->hash, static_cast<PUCHAR>(const_cast<void*>(data)), static_cast<ULONG>(size), 0);
}

std::string Crypto::Sha256EndHex(void* state) {
    if (!state) return {};
    auto* s = static_cast<HashState*>(state);
    UCHAR digest[32];
    std::string result;
    if (BCryptFinishHash(s->hash, digest, 32, 0) == 0) {
        char hex[3];
        for (UCHAR byte : digest) { sprintf_s(hex, "%02x", byte); result += hex; }
    }
    BCryptDestroyHash(s->hash);
    BCryptCloseAlgorithmProvider(s->alg, 0);
    delete s;
    return result;
}

bool Crypto::HmacSha1(const void* key, size_t keySize, const void* data, size_t size, unsigned char out[20]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) return false;
    const NTSTATUS status = BCryptHash(alg, static_cast<PUCHAR>(const_cast<void*>(key)), static_cast<ULONG>(keySize),
                                       static_cast<PUCHAR>(const_cast<void*>(data)), static_cast<ULONG>(size), out, 20);
    BCryptCloseAlgorithmProvider(alg, 0);
    return status == 0;
}

bool Crypto::AesGcm(const unsigned char* key32, bool encrypt, const unsigned char nonce[12],
                    const unsigned char* in, size_t size, unsigned char* out, unsigned char tag[16]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) == 0 &&
        BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)), sizeof(BCRYPT_CHAIN_MODE_GCM), 0) == 0 &&
        BCryptGenerateSymmetricKey(alg, &key, nullptr, 0, const_cast<PUCHAR>(key32), 32, 0) == 0) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = const_cast<PUCHAR>(nonce); info.cbNonce = 12; info.pbTag = tag; info.cbTag = 16;
        std::vector<UCHAR> result(size ? size : 1);
        ULONG written = 0;
        const NTSTATUS status = encrypt
            ? BCryptEncrypt(key, const_cast<PUCHAR>(in), static_cast<ULONG>(size), &info, nullptr, 0, result.data(), static_cast<ULONG>(size), &written, 0)
            : BCryptDecrypt(key, const_cast<PUCHAR>(in), static_cast<ULONG>(size), &info, nullptr, 0, result.data(), static_cast<ULONG>(size), &written, 0);
        if (status == 0) {
            if (size) std::copy(result.begin(), result.begin() + size, out);
            ok = true;
        }
    }
    if (key) BCryptDestroyKey(key);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

std::string Crypto::Base64(const unsigned char* data, size_t size) {
    DWORD length = 0;
    const DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    if (!CryptBinaryToStringA(data, static_cast<DWORD>(size), flags, nullptr, &length)) return {};
    std::string out(length, '\0');
    if (!CryptBinaryToStringA(data, static_cast<DWORD>(size), flags, out.data(), &length)) return {};
    out.resize(length);
    return out;
}

bool Crypto::FromBase64(const std::string& text, std::vector<unsigned char>& out) {
    DWORD size = 0;
    if (text.empty() || !CryptStringToBinaryA(text.c_str(), static_cast<DWORD>(text.size()), CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr)) return false;
    out.resize(size);
    if (!CryptStringToBinaryA(text.c_str(), static_cast<DWORD>(text.size()), CRYPT_STRING_BASE64, out.data(), &size, nullptr, nullptr)) return false;
    out.resize(size);
    return true;
}

bool Crypto::IsProtected(const std::string& stored) { return stored.rfind(kPrefix, 0) == 0 || stored.rfind("keyring:", 0) == 0; }

std::string Crypto::Protect(const std::string& plain) {
    DATA_BLOB in{ static_cast<DWORD>(plain.size()), reinterpret_cast<BYTE*>(const_cast<char*>(plain.data())) }, out{};
    if (!CryptProtectData(&in, L"ZAVIRIA", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    const std::string encoded = Base64(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return encoded.empty() ? std::string() : kPrefix + encoded;
}

std::string Crypto::Unprotect(const std::string& stored) {
    if (stored.rfind(kPrefix, 0) != 0) return {}; // «keyring:» — секрет из Linux, здесь не расшифровать
    std::vector<unsigned char> raw;
    if (!FromBase64(stored.substr(sizeof(kPrefix) - 1), raw)) return {};
    DATA_BLOB in{ static_cast<DWORD>(raw.size()), raw.data() }, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    std::string plain(reinterpret_cast<char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return plain;
}

void Crypto::HardenLibrarySearch() {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS);
    SetDllDirectoryW(L""); // текущая папка не участвует в поиске
}
