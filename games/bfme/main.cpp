// Die Schlacht um Mittelerde (game.dat 1.03 deutsch, SafeDisc 2): Auflösungs-Fix.
// game.dat ist bis zum Start verschlüsselt. Ein Thread wartet ohne Hooks, bis der Code entpackt ist
// (SafeDisc beendet das Spiel, wenn Kernel32 gehookt wird), und patcht dann im Speicher.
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

bool g_resolutionList = true;
bool g_horPlus = true;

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
    core::log::write("Einstellungen: ResolutionList=%d HorPlus=%d (INI %s)", g_resolutionList ? 1 : 0,
                     g_horPlus ? 1 : 0, ini.exists() ? "gefunden" : "fehlt");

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
