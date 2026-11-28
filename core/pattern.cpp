#include "core/pattern.h"

#include "core/module.h"

#include <cstring>

namespace core {

namespace {

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool isReadable(DWORD protect) {
    if (protect & (PAGE_GUARD | PAGE_NOACCESS)) {
        return false;
    }
    return (protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                       PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

}  // namespace

Pattern::Pattern(const char* text) : text_(text ? text : "") {
    const char* p = text_.c_str();
    bool ok = true;
    while (*p) {
        if (*p == ' ' || *p == '\t') {
            ++p;
            continue;
        }
        if (*p == '?') {
            ++p;
            if (*p == '?') ++p;
            bytes_.push_back(0);
            fixed_.push_back(0);
        } else {
            int hi = hexValue(p[0]);
            int lo = hi < 0 ? -1 : hexValue(p[1]);
            if (lo < 0) {
                ok = false;
                break;
            }
            bytes_.push_back(static_cast<uint8_t>(hi * 16 + lo));
            fixed_.push_back(1);
            p += 2;
        }
        // Tokens müssen durch Leerraum getrennt sein ("8B0D" ist ein Tippfehler, kein Muster).
        if (*p != '\0' && *p != ' ' && *p != '\t') {
            ok = false;
            break;
        }
    }
    anchor_ = bytes_.size();
    for (size_t i = 0; i < fixed_.size(); ++i) {
        if (fixed_[i]) {
            anchor_ = i;
            break;
        }
    }
    valid_ = ok && anchor_ < bytes_.size();
}

bool Pattern::matchesAt(const uint8_t* p) const {
    for (size_t i = 0; i < bytes_.size(); ++i) {
        if (fixed_[i] && p[i] != bytes_[i]) {
            return false;
        }
    }
    return true;
}

const uint8_t* Pattern::find(const uint8_t* begin, size_t length) const {
    if (!valid_ || begin == nullptr || length < bytes_.size()) {
        return nullptr;
    }
    // Startpositionen 0 .. length - size; das Anker-Byte liegt jeweils anchor_ dahinter.
    const uint8_t* last = begin + (length - bytes_.size());
    const uint8_t* cursor = begin + anchor_;
    const uint8_t* cursorEnd = last + anchor_;
    const uint8_t anchorByte = bytes_[anchor_];
    while (cursor <= cursorEnd) {
        auto* hit = static_cast<const uint8_t*>(
            std::memchr(cursor, anchorByte, static_cast<size_t>(cursorEnd - cursor) + 1));
        if (hit == nullptr) {
            return nullptr;
        }
        const uint8_t* start = hit - anchor_;
        if (matchesAt(start)) {
            return start;
        }
        cursor = hit + 1;
    }
    return nullptr;
}

std::vector<const uint8_t*> Pattern::findAll(const uint8_t* begin, size_t length, size_t limit) const {
    std::vector<const uint8_t*> hits;
    const uint8_t* cursor = begin;
    const uint8_t* end = begin + length;
    while (hits.size() < limit && cursor < end) {
        const uint8_t* hit = find(cursor, static_cast<size_t>(end - cursor));
        if (hit == nullptr) {
            break;
        }
        hits.push_back(hit);
        cursor = hit + 1;
    }
    return hits;
}

std::vector<uint8_t*> findInModule(HMODULE module, const Pattern& pattern, size_t limit) {
    std::vector<uint8_t*> hits;
    Image image = imageOf(module);
    if (!image.valid() || !pattern.valid()) {
        return hits;
    }
    uint8_t* const imageEnd = image.base + image.size;
    uint8_t* cursor = image.base;
    // Zusammenhängende lesbare Bereiche sammeln und am Stück durchsuchen,
    // damit auch Muster über Seitengrenzen gefunden werden.
    while (cursor < imageEnd && hits.size() < limit) {
        uint8_t* runStart = nullptr;
        uint8_t* runEnd = nullptr;
        while (cursor < imageEnd) {
            MEMORY_BASIC_INFORMATION info;
            if (VirtualQuery(cursor, &info, sizeof(info)) == 0) {
                cursor = imageEnd;
                break;
            }
            uint8_t* regionEnd = static_cast<uint8_t*>(info.BaseAddress) + info.RegionSize;
            if (regionEnd > imageEnd) {
                regionEnd = imageEnd;
            }
            bool readable = info.State == MEM_COMMIT && isReadable(info.Protect);
            if (readable) {
                if (runStart == nullptr) {
                    runStart = cursor;
                }
                runEnd = regionEnd;
                cursor = regionEnd;
            } else {
                cursor = regionEnd;
                if (runStart != nullptr) {
                    break;
                }
            }
        }
        if (runStart != nullptr) {
            for (const uint8_t* hit :
                 pattern.findAll(runStart, static_cast<size_t>(runEnd - runStart), limit - hits.size())) {
                hits.push_back(const_cast<uint8_t*>(hit));
            }
        }
    }
    return hits;
}

}  // namespace core
