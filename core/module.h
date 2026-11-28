// Angaben über geladene Module: eigener Pfad, Exe, Image-Grenzen, md5 der Datei.
#pragma once

#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <string>

namespace core {

// Das Modul (DLL/ASI/EXE), in das core gelinkt ist.
HMODULE selfModule();

// Voller Pfad eines Moduls, nullptr = die Exe des Prozesses.
std::string modulePath(HMODULE module);

// Pfad des eigenen Moduls mit anderer Endung, z. B. ".log" oder ".ini".
std::string selfPathWithExtension(const char* extension);

// Dateiname ohne Ordner.
std::string fileName(const std::string& path);

// Image eines geladenen Moduls im Speicher (Basis und SizeOfImage aus dem PE-Kopf).
struct Image {
    uint8_t* base = nullptr;
    size_t size = 0;
    uint32_t timeDateStamp = 0;
    uint32_t entryPoint = 0;  // RVA
    bool valid() const { return base != nullptr && size != 0; }
};
Image imageOf(HMODULE module);

// Erster Abschnitt mit Code (bei kopiergeschützten Exes der Spielcode, nicht der Schutz-Stub).
struct Range {
    uint8_t* begin = nullptr;
    size_t size = 0;
    bool contains(const void* p) const {
        return p >= begin && p < begin + size;
    }
};
Range codeSection(HMODULE module);

// md5 einer Datei als 32 Hex-Zeichen, leer bei Fehler. CryptoAPI, gibt es auf XP.
std::string fileMd5(const std::string& path);

}  // namespace core
