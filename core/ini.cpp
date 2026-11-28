#include "core/ini.h"

#include "core/module.h"

#include <windows.h>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace core {

namespace {

std::string trim(const std::string& s) {
    size_t begin = s.find_first_not_of(" \t");
    if (begin == std::string::npos) {
        return std::string();
    }
    size_t end = s.find_last_not_of(" \t");
    return s.substr(begin, end - begin + 1);
}

// "1920 ; Breite" -> "1920"
std::string stripComment(const std::string& s) {
    size_t cut = s.find_first_of(";#");
    return trim(cut == std::string::npos ? s : s.substr(0, cut));
}

}  // namespace

Ini::Ini() : path_(selfPathWithExtension(".ini")) {}

Ini::Ini(std::string path) : path_(std::move(path)) {}

bool Ini::exists() const {
    DWORD attributes = GetFileAttributesA(path_.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::string Ini::getString(const char* section, const char* key, const char* fallback) const {
    // Marker erkennt "Schlüssel fehlt", auch wenn fallback leer ist.
    static const char missing[] = "\x01missing\x01";
    char buffer[1024];
    GetPrivateProfileStringA(section, key, missing, buffer, sizeof(buffer), path_.c_str());
    if (std::strcmp(buffer, missing) == 0) {
        return fallback;
    }
    return stripComment(buffer);
}

int Ini::getInt(const char* section, const char* key, int fallback) const {
    std::string value = getString(section, key);
    if (value.empty()) {
        return fallback;
    }
    char* end = nullptr;
    long parsed = std::strtol(value.c_str(), &end, 0);
    return (end != nullptr && *end == '\0') ? static_cast<int>(parsed) : fallback;
}

float Ini::getFloat(const char* section, const char* key, float fallback) const {
    std::string value = getString(section, key);
    if (value.empty()) {
        return fallback;
    }
    char* end = nullptr;
    double parsed = std::strtod(value.c_str(), &end);
    return (end != nullptr && *end == '\0') ? static_cast<float>(parsed) : fallback;
}

bool Ini::getBool(const char* section, const char* key, bool fallback) const {
    std::string value = getString(section, key);
    if (_stricmp(value.c_str(), "1") == 0 || _stricmp(value.c_str(), "true") == 0 ||
        _stricmp(value.c_str(), "yes") == 0 || _stricmp(value.c_str(), "on") == 0) {
        return true;
    }
    if (_stricmp(value.c_str(), "0") == 0 || _stricmp(value.c_str(), "false") == 0 ||
        _stricmp(value.c_str(), "no") == 0 || _stricmp(value.c_str(), "off") == 0) {
        return false;
    }
    return fallback;
}

}  // namespace core
