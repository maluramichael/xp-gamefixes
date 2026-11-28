// Die Schlacht um Mittelerde (game.dat 1.03 deutsch, SafeDisc 2): Auflösungs-Fix.
// game.dat ist bis zum Start verschlüsselt. Ein Thread wartet ohne Hooks, bis der Code entpackt ist
// (SafeDisc beendet das Spiel, wenn Kernel32 gehookt wird), und patcht dann im Speicher.
#include "core/hook.h"
#include "core/ini.h"
#include "core/log.h"
#include "core/mem.h"
#include "core/module.h"
#include "core/pattern.h"
#include "core/unpack.h"
#include "core/version.h"

#include <windows.h>

#include <cmath>
#include <vector>

namespace {

const char kExpectedMd5[] = "20fd2630f5fc89dd91b621575a2dff38";

// Auflösungsliste: Anzahl (unrolled, 5 Stellen) und Beschreibung (1 Stelle) der Anzeigemodi prüfen je
//   fsub [4/3]; fabs; fcomp [0.01]; fnstsw ax; test ah,5; jp <Modus überspringen>
// Nur Modi mit |Breite/Höhe - 1,3333| < 0,01 kommen in die Liste. Die beiden Konstanten nutzt die Exe
// auch anderswo, darum wird nur der Sprung (7A xx) überschrieben. Die Prüfung auf 24 Bit und
// mindestens 800 Pixel Breite davor bleibt.
const char kAspectCheck[] = "D8 25 ?? ?? ?? ?? D9 E1 D8 1D ?? ?? ?? ?? DF E0 F6 C4 05 7A";
const size_t kAspectJump = 19;  // Offset des 7A im Muster
const size_t kAspectSites = 6;

// Kamera: CameraClass::Set_View_Plane(float hfov, float vfov), thiscall, ret 8 (W3D-Engine).
// Mit vfov == -1 bleibt die horizontale Breite fest und die Höhe folgt aus dem Seitenverhältnis
// [this+0xEC]: bei 16:9 fehlt oben und unten Bild (Vert-). Das Muster deckt den Anfang bis zum Zugriff
// auf das Seitenverhältnis ab, damit die Offsets unten zur Exe passen.
const char kSetViewPlane[] =
    "D9 44 24 04 DC 0D ?? ?? ?? ?? D9 F2 DD D8 D9 05 ?? ?? ?? ?? D9 44 24 08 DA E9 DF E0 F6 C4 44 7A 10 "
    "D9 05 ?? ?? ?? ?? D8 B1 EC 00 00 00";
const size_t kAspectRatio = 0xEC;  // float AspectRatio
const size_t kViewPlaneMin = 0xDC; // Vector2 ViewPlane.Min (x, y)
const size_t kViewPlaneMax = 0xE4; // Vector2 ViewPlane.Max (x, y)
const size_t kFrustumValid = 0x100;  // bool FrustumValid
const float kFourByThree = 4.0f / 3.0f;

// Oberfläche (APT/Flash, Bühne 1024x768): Callback des Spiels für APT, setzt die Wurzel-Matrix
// (a, b, c, d, tx, ty) aus dem Argument und multipliziert sie mit scaleX = Bildbreite/Bühnenbreite und
// scaleY = Bildhöhe/Bühnenhöhe, getrennt je Achse: bei 16:9 wird alles in die Breite gezogen.
// Anfang der Funktion (kopiert die Matrix in globale Variablen):
const char kUiRootStart[] = "8B 44 24 04 8B 08 89 0D ?? ?? ?? ?? 8B 50 04 89 15 ?? ?? ?? ?? 8B 48 08 89 0D";
// Darin: Vergleich mit der gemerkten Bildgröße und Berechnung von scaleX.
const char kUiRootScale[] =
    "A1 ?? ?? ?? ?? 8B 74 24 28 8B 54 24 30 8B 7C 24 24 83 C4 18 3B C8 75 1C 3B 15 ?? ?? ?? ?? 75 14 "
    "3B 3D ?? ?? ?? ?? 75 0C 3B 35 ?? ?? ?? ?? 0F 84 ?? ?? ?? ?? 85 C9 74 10 DB 44 24 0C DA 74 24 14 D9 1D";
// Bildgröße des Renderers (liefert die Funktion, die die Wurzel-Matrix fragt).
const char kScreenSize[] = "8B 0D ?? ?? ?? ?? 8B 44 24 04 8B 54 24 08 89 08 A1 ?? ?? ?? ?? 8B 4C 24 0C 89 02";

struct UiRoot {
    float* matrix = nullptr;   // a, b, c, d, tx, ty nach dem Skalieren
    float* copyTx = nullptr;   // Kopie von tx, ty, die das Spiel daneben ablegt
    float* scale = nullptr;    // scaleX, scaleY, 1/scaleX, 1/scaleY
    int* cacheKey = nullptr;   // gemerkte Bildbreite: 0 erzwingt Neuberechnung der Skalen
    int* screenWidth = nullptr;
};
UiRoot g_ui;
typedef void(__cdecl* UiRootFn)(const float*);
UiRootFn g_uiRootOriginal = nullptr;
float g_uiOffset = 0.0f;  // Rand links in Pixeln (für die Maus, sobald die Stelle gefunden ist)

// Ruft das Original und macht danach aus der getrennten Skalierung eine gleichmäßige mit scaleY,
// die Bühne steht dann als 4:3 in der Mitte. Bei 4:3 und schmaler ändert sich nichts.
void __cdecl uiRoot(const float* m) {
    *g_ui.cacheKey = 0;  // Skalen jedes Mal frisch rechnen lassen, sonst stünde unser Wert drin
    g_uiRootOriginal(m);
    float scaleX = g_ui.scale[0];
    float scaleY = g_ui.scale[1];
    static float loggedX = 0.0f;
    static float loggedY = 0.0f;
    if (scaleX != loggedX || scaleY != loggedY) {
        core::log::write("Oberfläche: Bildbreite %d, scaleX %.4f, scaleY %.4f%s", *g_ui.screenWidth, scaleX, scaleY,
                         scaleX > scaleY * 1.01f ? ", wird 4:3 in der Mitte" : ", bleibt");
        loggedX = scaleX;
        loggedY = scaleY;
    }
    if (scaleX <= scaleY * 1.01f) {
        g_uiOffset = 0.0f;
        return;
    }
    float offset = *g_ui.screenWidth * (1.0f - scaleY / scaleX) * 0.5f;
    g_ui.scale[0] = scaleY;
    g_ui.scale[2] = 1.0f / scaleY;
    g_ui.matrix[0] = m[0] * scaleY;
    g_ui.matrix[2] = m[2] * scaleY;
    g_ui.matrix[4] = m[4] * scaleY + offset;
    g_ui.copyTx[0] = g_ui.matrix[4];
    g_uiOffset = offset;
}

// Offen: Die Maus der Oberfläche rechnet mit der neuen Skala, aber ohne den Rand (auf usagi gemessen:
// Bühnen-x = Maus-x / scaleY). Die Stelle ist noch nicht gefunden, darum ist HUD in der INI aus.

bool g_resolutionList = true;
bool g_horPlus = true;
bool g_hud = false;

float& field(void* camera, size_t offset) {
    return *reinterpret_cast<float*>(static_cast<uint8_t*>(camera) + offset);
}

// Ersetzt Set_View_Plane ganz (gleiche Rechnung wie das Original). Einziger Unterschied: Ist das Bild
// breiter als 4:3, wird die halbe Breite um Seitenverhältnis/(4/3) vergrößert. Die Höhe bleibt dann die
// von 4:3, links und rechts kommt Bild dazu (Hor+). fastcall mit Dummy-edx entspricht thiscall.
void __fastcall setViewPlane(void* camera, void*, float hfov, float vfov) {
    float widthHalf = std::tan(hfov * 0.5f);
    float heightHalf;
    if (vfov == -1.0f) {
        float aspect = field(camera, kAspectRatio);
        if (aspect > kFourByThree + 0.01f) {
            widthHalf *= aspect / kFourByThree;
        }
        heightHalf = widthHalf / aspect;
    } else {
        heightHalf = std::tan(vfov * 0.5f);
        field(camera, kAspectRatio) = widthHalf / heightHalf;
    }
    field(camera, kViewPlaneMin) = -widthHalf;
    field(camera, kViewPlaneMin + 4) = -heightHalf;
    field(camera, kViewPlaneMax) = widthHalf;
    field(camera, kViewPlaneMax + 4) = heightHalf;
    static_cast<uint8_t*>(camera)[kFrustumValid] = 0;
}

template <class T>
T* addressAt(const uint8_t* p) {
    return reinterpret_cast<T*>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t*>(p)));
}

uint8_t* findOne(const char* text) {
    std::vector<uint8_t*> hits = core::findInModule(GetModuleHandleA(nullptr), core::Pattern(text), 2);
    return hits.size() == 1 ? hits[0] : nullptr;
}

void patchUi() {
    if (!g_hud) {
        core::log::write("Oberfläche: per INI aus");
        return;
    }
    uint8_t* start = findOne(kUiRootStart);
    uint8_t* scale = findOne(kUiRootScale);
    uint8_t* screen = findOne(kScreenSize);
    // Die Kopie von tx/ty steht weiter hinten in derselben Funktion: mov [tx], ecx; mov [ty], edx; pop esi
    uint8_t* copy = nullptr;
    if (start != nullptr) {
        static const uint8_t kCopy[] = {0x89, 0x0D};
        for (uint8_t* p = start; p < start + 0x200; ++p) {
            if (p[0] == kCopy[0] && p[1] == kCopy[1] && p[6] == 0x89 && p[7] == 0x15 && p[12] == 0x5E) {
                copy = p;
                break;
            }
        }
    }
    if (start == nullptr || scale == nullptr || screen == nullptr || copy == nullptr || scale < start ||
        scale > start + 0x100) {
        core::log::write("Oberfläche: Stellen nicht eindeutig (Anfang %p, Skala %p, Bildgröße %p, Kopie %p), "
                         "nichts geändert",
                         start, scale, screen, copy);
        return;
    }
    g_ui.matrix = addressAt<float>(start + 8);
    g_ui.cacheKey = addressAt<int>(scale + 1);
    g_ui.scale = addressAt<float>(scale + 66);  // Operand von fstp [scaleX] am Ende des Musters
    g_ui.screenWidth = addressAt<int>(screen + 2);
    g_ui.copyTx = addressAt<float>(copy + 2);
    const char* error = nullptr;
    void* original = nullptr;
    if (!core::hook::install(start, reinterpret_cast<const void*>(&uiRoot), &original, &error)) {
        core::log::write("Oberfläche: Umleitung bei %p fehlgeschlagen: %s", start, error ? error : "?");
        return;
    }
    g_uiRootOriginal = reinterpret_cast<UiRootFn>(original);
    core::log::write("Oberfläche: Wurzel-Matrix bei %p umgeleitet (Matrix %p, Skalen %p, Bildbreite %p, Kopie %p)",
                     start, g_ui.matrix, g_ui.scale, g_ui.screenWidth, g_ui.copyTx);
}

void patchCamera() {
    if (!g_horPlus) {
        core::log::write("Kamera Hor+: per INI aus");
        return;
    }
    std::vector<uint8_t*> hits =
        core::findInModule(GetModuleHandleA(nullptr), core::Pattern(kSetViewPlane), 2);
    if (hits.size() != 1) {
        core::log::write("Kamera Hor+: Set_View_Plane %u-mal gefunden statt 1, nichts geändert",
                         static_cast<unsigned>(hits.size()));
        return;
    }
    core::mem::hookJump(hits[0], reinterpret_cast<const void*>(&setViewPlane));
    core::log::write("Kamera Hor+: Set_View_Plane bei %p umgeleitet", hits[0]);
}

void patchResolutionList() {
    if (!g_resolutionList) {
        core::log::write("Auflösungsliste: per INI aus");
        return;
    }
    std::vector<uint8_t*> hits =
        core::findInModule(GetModuleHandleA(nullptr), core::Pattern(kAspectCheck), kAspectSites + 1);
    // Anzahl und Beschreibung müssen dieselben Modi zählen, sonst zeigt die Liste falsche Einträge:
    // alles oder nichts.
    if (hits.size() != kAspectSites) {
        core::log::write("Auflösungsliste: 4:3-Prüfung %u-mal gefunden statt %u, nichts geändert",
                         static_cast<unsigned>(hits.size()), static_cast<unsigned>(kAspectSites));
        return;
    }
    for (uint8_t* hit : hits) {
        core::mem::nop(hit + kAspectJump, 2);
        core::log::write("Auflösungsliste: 4:3-Prüfung bei %p aufgehoben", hit + kAspectJump);
    }
}

void onUnpacked(const char*) {
    patchResolutionList();
    patchCamera();
    patchUi();
    std::string md5 = core::fileMd5(core::modulePath(nullptr));
    core::log::write("Exe-md5 %s%s", md5.c_str(),
                     md5 == kExpectedMd5 ? " (die Version, für die der Fix gebaut ist)"
                                         : ", ANDERE Version: das Log oben zeigt, welche Stellen gefunden wurden");
}

void start() {
    core::log::open();
    core::log::write("xp-gamefixes bfme.asi, Commit %s", GAMEFIXES_COMMIT);
    core::log::write("Exe: %s", core::log::ansi(core::modulePath(nullptr)).c_str());

    core::Ini ini;
    if (!ini.getBool("Resolution", "Enabled", true)) {
        core::log::write("Plugin per INI aus (INI %s)", ini.exists() ? "gefunden" : "fehlt");
        return;
    }
    g_resolutionList = ini.getBool("Resolution", "ResolutionList", true);
    g_horPlus = ini.getBool("Resolution", "HorPlus", true);
    g_hud = ini.getBool("Resolution", "HUD", false);
    core::log::write("Einstellungen: ResolutionList=%d HorPlus=%d HUD=%d (INI %s)", g_resolutionList ? 1 : 0,
                     g_horPlus ? 1 : 0, g_hud ? 1 : 0, ini.exists() ? "gefunden" : "fehlt");

    // Die 4:3-Prüfung selbst ist das Probe-Muster: steht erst nach dem Entpacken im Code.
    if (!core::unpack::whenFound(onUnpacked, kAspectCheck)) {
        core::log::write("Warten auf das Entpacken nicht möglich, nichts gepatcht");
    }
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        start();
    } else if (reason == DLL_PROCESS_DETACH) {
        core::log::close();
    }
    return TRUE;
}
