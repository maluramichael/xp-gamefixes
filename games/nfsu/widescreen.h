// NFSU: Widescreen (neuer Menüeintrag für die Desktop-Auflösung, Hor+-Sichtfeld, HUD/Menü/Videos
// unverzerrt). Stellen und Gründe: README.md.
#pragma once

namespace nfsu {

struct WidescreenSettings {
    int width = 0;   // Größe des fünften Menüeintrags (ersetzt 1280x1024)
    int height = 0;
    bool fov = true;       // Hor+: vertikales Sichtfeld wie bei 4:3, horizontal breiter
    bool hud = true;       // 640x480-Leinwand (Menü, HUD, Videos) unverzerrt in der Mitte
    bool clipMenu = true;  // Menü-Zeichnen auf den 4:3-Bereich begrenzen (außerhalb geparkte Teile ausblenden)
    bool hudEdges = true;      // HUD im Rennen: Teile links und rechts der Mitte an die Bildränder
    float edgeDeadZone = 32.0f;  // Leinwand-Einheiten um die Mitte, die mittig bleiben
    bool edgeProbe = false;    // je HUD-Objekt eine Zeile ins Log (Positionen, gewählte Seite)
};

// Installiert alle noch offenen Stellen. Mehrfach aufrufbar: Stellen, die schon sitzen, werden übersprungen,
// Stellen, deren Muster (noch) fehlt, beim nächsten Aufruf erneut versucht. Rückgabe: Zahl der offenen Stellen.
int applyWidescreen(const WidescreenSettings& settings, bool lastTry = false);

// Am Ende: offene Stellen ins Log.
void logMissing();

// Aktuelle Bildgröße aus den Present-Parametern des Spiels (false, solange noch keine gesetzt ist).
bool currentSize(int& width, int& height);

// Stellt Sichtfeld, HUD, Maus und Menürand auf diese Bildgröße ein (4:3 oder schmaler: wie im Original).
void setAspect(int width, int height);

}  // namespace nfsu
