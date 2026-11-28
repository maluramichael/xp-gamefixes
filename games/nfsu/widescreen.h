// NFSU: Widescreen (Auflösung, Hor+-Sichtfeld, HUD/Menü/Videos unverzerrt). Stellen und Gründe: README.md.
#pragma once

namespace nfsu {

struct WidescreenSettings {
    int width = 0;   // Renderauflösung
    int height = 0;
    bool fov = true;  // Hor+: vertikales Sichtfeld wie bei 4:3, horizontal breiter
    bool hud = true;  // 640x480-Leinwand (Menü, HUD, Videos) unverzerrt in der Mitte
    bool clipMenu = true;  // Menü-Zeichnen auf den 4:3-Bereich begrenzen (außerhalb geparkte Teile ausblenden)
};

// Wendet alle noch offenen Stellen an. Mehrfach aufrufbar: Stellen, die schon sitzen, werden übersprungen,
// Stellen, deren Muster (noch) fehlt, beim nächsten Aufruf erneut versucht. lastTry: auch mit unvollständigen
// Treffern patchen (Auflösung). Rückgabe: Zahl der offenen Stellen.
int applyWidescreen(const WidescreenSettings& settings, bool lastTry = false);

// Am Ende: offene Stellen ins Log.
void logMissing();

}  // namespace nfsu
