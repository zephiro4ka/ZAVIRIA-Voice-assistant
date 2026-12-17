#pragma once
// Криптография и хранилище секретов ОС. Windows — BCrypt и DPAPI (platform/win), Linux — OpenSSL и Secret Service (platform/linux).

#include <cstddef>
#include <string>
#include <vector>

namespace Crypto {
    bool Random(void* out, size_t size);
    bool Sha256(const void* data, size_t size, unsigned char out[32]);
    std::string Sha256FileHex(const std::wstring& path); // пусто — файла нет или ошибка чтения
    // SHA-256 по кускам (скачивание): Begin → Update… → EndHex (освобождает). nullptr от Begin — ошибка
    void* Sha256Begin();
    void Sha256Update(void* state, const void* data, size_t size);
    std::string Sha256EndHex(void* state);
    bool HmacSha1(const void* key, size_t keySize, const void* data, size_t size, unsigned char out[20]);

    // AES-256-GCM: nonce 12 байт, метка 16 байт; out — size байт. Расшифровка проверяет метку
    bool AesGcm(const unsigned char* key32, bool encrypt, const unsigned char nonce[12],
                const unsigned char* in, size_t size, unsigned char* out, unsigned char tag[16]);

    std::string Base64(const unsigned char* data, size_t size); // без переводов строк
    bool FromBase64(const std::string& text, std::vector<unsigned char>& out);

    // Секрет, привязанный к пользователю ОС. Строка с префиксом своей ОС; пусто — защитить нельзя
    bool IsProtected(const std::string& stored); // «dpapi:» или «keyring:» — от любой ОС
    std::string Protect(const std::string& plain);
    std::string Unprotect(const std::string& stored); // пусто — чужая ОС, другой пользователь или нет хранилища

    void HardenLibrarySearch(); // Windows: DLL только из папки программы и системной; Linux — ничего
}
