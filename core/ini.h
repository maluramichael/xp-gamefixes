// INI-Leser für die Plugin-Einstellungen (<plugin>.ini neben dem Plugin).
// Nutzt GetPrivateProfileStringA. Kommentare hinter dem Wert (; oder #) werden abgeschnitten.
#pragma once

#include <string>

namespace core {

class Ini {
public:
    // <eigenes Modul>.ini
    Ini();
    explicit Ini(std::string path);

    const std::string& path() const { return path_; }
    bool exists() const;

    // Leerer String, wenn der Schlüssel fehlt.
    std::string getString(const char* section, const char* key, const char* fallback = "") const;
    // Dezimal oder 0x-Hex. Fallback, wenn der Schlüssel fehlt oder keine Zahl ist.
    int getInt(const char* section, const char* key, int fallback) const;
    float getFloat(const char* section, const char* key, float fallback) const;
    // 1/0, true/false, yes/no, on/off (Groß/Klein egal).
    bool getBool(const char* section, const char* key, bool fallback) const;

private:
    std::string path_;
};

}  // namespace core
