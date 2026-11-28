// Byte-Muster-Suche mit Platzhaltern, z. B. "8B 0D ?? ?? ?? ?? 85 C9 74 ?".
// "??" und "?" stehen für ein beliebiges Byte.
#pragma once

#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace core {

class Pattern {
public:
    explicit Pattern(const char* text);

    // false bei leerem Muster, ungültigem Token oder nur Platzhaltern.
    bool valid() const { return valid_; }
    size_t size() const { return bytes_.size(); }
    const std::string& text() const { return text_; }

    // Erster Treffer in [begin, begin + length), nullptr wenn keiner.
    const uint8_t* find(const uint8_t* begin, size_t length) const;
    // Alle Treffer, höchstens limit.
    std::vector<const uint8_t*> findAll(const uint8_t* begin, size_t length, size_t limit = SIZE_MAX) const;

    bool matchesAt(const uint8_t* p) const;

private:
    std::string text_;
    std::vector<uint8_t> bytes_;
    std::vector<uint8_t> fixed_;  // 1 = Byte muss passen, 0 = Platzhalter
    size_t anchor_ = 0;           // erstes festes Byte, danach wird mit memchr gesucht
    bool valid_ = false;
};

// Sucht im Image eines geladenen Moduls, nur in lesbaren, belegten Seiten
// (verschlüsselte oder geschützte Bereiche lösen so keine Zugriffsverletzung aus).
std::vector<uint8_t*> findInModule(HMODULE module, const Pattern& pattern, size_t limit = SIZE_MAX);

}  // namespace core
