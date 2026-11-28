#include "core/scan.h"

#include "core/log.h"
#include "core/pattern.h"

namespace core {

uint8_t* scan(const char* name, const char* pattern, HMODULE module, size_t index, size_t expected) {
    if (module == nullptr) {
        module = GetModuleHandleA(nullptr);
    }
    Pattern p(pattern);
    if (!p.valid()) {
        log::write("Muster %s: ungültig (\"%s\")", name, pattern);
        return nullptr;
    }
    auto hits = findInModule(module, p, 64);
    auto* base = reinterpret_cast<uint8_t*>(module);
    if (hits.empty()) {
        log::write("Muster %s: nicht gefunden", name);
        return nullptr;
    }
    if (expected != 0 && hits.size() != expected) {
        log::write("Muster %s: %u Treffer statt %u, Stelle wird nicht gepatcht", name,
                   static_cast<unsigned>(hits.size()), static_cast<unsigned>(expected));
        return nullptr;
    }
    if (index >= hits.size()) {
        log::write("Muster %s: %u Treffer, Treffer %u fehlt", name, static_cast<unsigned>(hits.size()),
                   static_cast<unsigned>(index));
        return nullptr;
    }
    uint8_t* hit = hits[index];
    log::write("Muster %s: gefunden bei %08X (Modul+%X), %u Treffer", name,
               static_cast<unsigned>(reinterpret_cast<uintptr_t>(hit)), static_cast<unsigned>(hit - base),
               static_cast<unsigned>(hits.size()));
    return hit;
}

}  // namespace core
