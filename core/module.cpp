#include "core/module.h"

#include <wincrypt.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace core {

HMODULE selfModule() {
    return reinterpret_cast<HMODULE>(&__ImageBase);
}

std::string modulePath(HMODULE module) {
    char buffer[MAX_PATH];
    DWORD n = GetModuleFileNameA(module, buffer, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return std::string();
    }
    return std::string(buffer, n);
}

std::string selfPathWithExtension(const char* extension) {
    std::string path = modulePath(selfModule());
    size_t slash = path.find_last_of("\\/");
    size_t dot = path.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
        path.erase(dot);
    }
    return path + extension;
}

std::string fileName(const std::string& path) {
    size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

Image imageOf(HMODULE module) {
    Image image;
    if (module == nullptr) {
        return image;
    }
    auto* base = reinterpret_cast<uint8_t*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return image;
    }
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return image;
    }
    image.base = base;
    image.size = nt->OptionalHeader.SizeOfImage;
    image.timeDateStamp = nt->FileHeader.TimeDateStamp;
    image.entryPoint = nt->OptionalHeader.AddressOfEntryPoint;
    return image;
}

Range codeSection(HMODULE module) {
    Range range;
    Image image = imageOf(module);
    if (!image.valid()) {
        return range;
    }
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(image.base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(image.base + dos->e_lfanew);
    IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (s[i].Characteristics & IMAGE_SCN_CNT_CODE) {
            range.begin = image.base + s[i].VirtualAddress;
            range.size = s[i].Misc.VirtualSize ? s[i].Misc.VirtualSize : s[i].SizeOfRawData;
            break;
        }
    }
    return range;
}

std::string fileMd5(const std::string& path) {
    std::string result;
    HANDLE file = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return result;
    }
    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    if (CryptAcquireContextA(&provider, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT) &&
        CryptCreateHash(provider, CALG_MD5, 0, 0, &hash)) {
        BYTE buffer[64 * 1024];
        DWORD read = 0;
        bool ok = true;
        while (ReadFile(file, buffer, sizeof(buffer), &read, nullptr) && read > 0) {
            if (!CryptHashData(hash, buffer, read, 0)) {
                ok = false;
                break;
            }
        }
        BYTE digest[16];
        DWORD digestSize = sizeof(digest);
        if (ok && CryptGetHashParam(hash, HP_HASHVAL, digest, &digestSize, 0) && digestSize == 16) {
            static const char hex[] = "0123456789abcdef";
            for (BYTE b : digest) {
                result += hex[b >> 4];
                result += hex[b & 15];
            }
        }
    }
    if (hash) {
        CryptDestroyHash(hash);
    }
    if (provider) {
        CryptReleaseContext(provider, 0);
    }
    CloseHandle(file);
    return result;
}

}  // namespace core
