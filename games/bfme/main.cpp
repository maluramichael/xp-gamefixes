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
#include <d3d9.h>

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

// Oberfläche (APT/Flash, Bühne 1024x768): Callback des Spiels für APT, gerufen bei jeder Änderung des
// APT-Matrixstapels (0xcd2e00, 0xcd2cc0), setzt die aktuelle Matrix (a, b, c, d, tx, ty) aus dem Argument und multipliziert sie mit scaleX = Bildbreite/Bühnenbreite und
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
float g_uiOffset = 0.0f;  // Rand links in Pixeln, auch für die Maus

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

// Maus der Oberfläche: TheAptPlayer->setMousePosition (0x865d50) rechnet Bildschirm -> Bühne nur mit
// den Kehrwerten der Skalen (über [vtable+0x2c] auf 0x12bb874) und schiebt das Ergebnis in die
// Eingabe-Warteschlange von APT (0xc92080). Für x:
//   fild [esi] (Maus x); push eax (y); fmul [edi] (1/scaleX); call _ftol
// Die 5 Bytes "fild [esi]; push eax; fmul [edi]" werden ein call auf uiMouseX, der zusätzlich den
// linken Rand abzieht. Gefunden von zwei Agenten unabhängig (Notizen .local/bfme/notes-*.md).
const char kUiMouse[] =
    "8B 17 8B CF FF 52 2C DB 46 04 8B F8 D8 4F 04 E8 ?? ?? ?? ?? DB 06 50 D8 0F E8 ?? ?? ?? ?? 50 E8";
const size_t kUiMouseX = 0x14;

__declspec(naked) void uiMouseX() {
    __asm {
        xchg eax, [esp]          // eax = Rücksprung, auf dem Stapel steht jetzt y (wie push eax)
        push eax                 // Rücksprung wieder obenauf
        fild dword ptr [esi]     // Maus x in Pixeln
        fsub dword ptr [g_uiOffset]
        fmul dword ptr [edi]     // * 1/scaleX
        ret
    }
}

// Videos (VP6, nicht Bink): das Filmrechteck steht als x0, y0, x1, y1 (Floats) bei [display+0xF8].
// Zwei Funktionen setzen es, beide thiscall auf dem Display-Objekt (vtable +0x2C Breite, +0x30 Höhe):
// - 0x80dc50 "an Breite einpassen" (Intros über playLogoMovie, Display::update): ohne Argumente,
//   arbeitet nur bei [display+0x108] != 0 und Film [display+0x34] (vtable +0x2C Höhe, +0x30 Breite).
//   Original: volle Breite, oben und unten abgeschnitten.
// - 0x6ed2e0 setMovieRect(nx0, ny0, nx1, ny1), normiert, ret 10h: Kartenrolle und Skriptfilme mit
//   (0,0,1,1) = gestreckt, dazu ein kleines Fenster auf dem Ladebildschirm.
const char kMovieFit[] = "83 EC 08 56 8B F1 8A 86 08 01 00 00 84 C0 0F 84 ?? ?? ?? ?? 8B 46 34 85 C0";
const char kMovieRect[] =
    "51 56 8B F1 8B 06 FF 50 2C 85 C0 89 44 24 04 DB 44 24 04 7D 06 D8 05 ?? ?? ?? ?? D8 4C 24 0C "
    "8B 16 8B CE D9 9E F8 00 00 00";
const size_t kMovieRectOffset = 0xF8;
typedef unsigned(__thiscall* GetSizeFn)(void*);

unsigned callSize(void* object, size_t slot) {
    void** vtable = *reinterpret_cast<void***>(object);
    return reinterpret_cast<GetSizeFn>(vtable[slot / 4])(object);
}

float* movieRect(void* display) {
    return reinterpret_cast<float*>(static_cast<uint8_t*>(display) + kMovieRectOffset);
}

// Film in seinem eigenen Seitenverhältnis ganz zeigen: bei breitem Bild links und rechts Rand
// statt oben und unten abgeschnitten. Sonst wie das Original.
void __fastcall movieFit(void* display, void*) {
    uint8_t* d = static_cast<uint8_t*>(display);
    void* movie = *reinterpret_cast<void**>(d + 0x34);
    if (d[0x108] == 0 || movie == nullptr) {
        return;
    }
    float videoH = static_cast<float>(callSize(movie, 0x2C));
    float videoW = static_cast<float>(callSize(movie, 0x30));
    float screenW = static_cast<float>(callSize(display, 0x2C));
    float screenH = static_cast<float>(callSize(display, 0x30));
    if (videoW <= 0.0f || videoH <= 0.0f) {
        return;
    }
    float* r = movieRect(display);
    if (screenW * videoH > screenH * videoW * 1.01f) {
        float w = screenH * videoW / videoH;
        r[0] = (screenW - w) * 0.5f;
        r[1] = 0.0f;
        r[2] = r[0] + w;
        r[3] = screenH;
    } else {
        float h = screenW * videoH / videoW;
        r[0] = 0.0f;
        r[1] = (screenH - h) * 0.5f;
        r[2] = screenW;
        r[3] = r[1] + h;
    }
}

// Normierte x-Werte auf den 4:3-Bereich in der Mitte beziehen (wie die Oberfläche), y unverändert.
struct Area43 {
    float x, w, h;
};

Area43 area43(void* display) {
    float screenW = static_cast<float>(callSize(display, 0x2C));
    float screenH = static_cast<float>(callSize(display, 0x30));
    Area43 a = {0.0f, screenW, screenH};
    if (screenW * 3.0f > screenH * 4.0f * 1.01f) {
        a.w = screenH * 4.0f / 3.0f;
        a.x = (screenW - a.w) * 0.5f;
    }
    return a;
}

void __fastcall movieSetRect(void* display, void*, float nx0, float ny0, float nx1, float ny1) {
    Area43 a = area43(display);
    float* r = movieRect(display);
    r[0] = a.x + nx0 * a.w;
    r[1] = ny0 * a.h;
    r[2] = a.x + nx1 * a.w;
    r[3] = ny1 * a.h;
}

// Bildebenen des Displays (Titelbild "TitleScreenLogo", Karten-Ladebild mit Rahmen, Standbild hinter
// dem Hauptmenü): Layer::set 0x80d820, thiscall auf der Ebene, ret 1Ch. Ebene: +0 Image*, +4..+10h
// x0, y0, x1, y1 in Pixeln, +14h Modus. Das Original rechnet W*nx und H*ny, also gestreckt.
const char kLayerSet[] =
    "8B 44 24 08 56 8B 74 24 08 57 8B F9 89 07 8B 16 8B CE FF 52 2C 85 C0 89 44 24 10 DB 44 24 10 "
    "7D 06 D8 05 ?? ?? ?? ?? D8 4C 24 14 8B CE D9 5F 04";

void __fastcall layerSet(uint8_t* layer, void*, void* display, void* image, float nx0, float ny0, float nx1,
                         float ny1, int mode) {
    Area43 a = area43(display);
    float* r = reinterpret_cast<float*>(layer + 4);
    *reinterpret_cast<void**>(layer) = image;
    r[0] = a.x + nx0 * a.w;
    r[1] = ny0 * a.h;
    r[2] = a.x + nx1 * a.w;
    r[3] = ny1 * a.h;
    *reinterpret_cast<int*>(layer + 0x14) = mode;
}

// Schriftgröße: GlobalLanguage::adjustFontSize (0x839000) rechnet floor(pt * xRes / 1024) mit
// xRes = [GlobalData]+0x2C. Bei 1920x1080 wird die Schrift damit 1,875-fach, die Oberfläche aber nur
// 1,40625-fach: Text in Feldern und Listen wird abgeschnitten. Die 6 Bytes "fild [eax+2Ch]; sub esp,8"
// werden ein call auf uiFontWidth, der die Breite des 4:3-Bereichs lädt.
const char kFontSize[] =
    "51 A1 ?? ?? ?? ?? DB 40 2C 83 EC 08 D8 0D ?? ?? ?? ?? DB 44 24 10 D8 C9 DD 1C 24 DD D8 FF 15";
const size_t kFontSizeAt = 6;

float __cdecl fontWidth(const int* globalData) {
    int w = globalData[0x2C / 4];
    int h = globalData[0x30 / 4];  // Annahme: yRes direkt hinter xRes (wird beim ersten Aufruf geloggt)
    static bool logged = false;
    if (!logged) {
        core::log::write("Schrift: GlobalData %p, xRes %d, yRes (Annahme +30h) %d", globalData, w, h);
        logged = true;
    }
    if (h > 0 && h <= w && w * 3 > h * 4) {
        return h * 4.0f / 3.0f;
    }
    return static_cast<float>(w);
}

__declspec(naked) void uiFontWidth() {
    __asm {
        push eax                 // GlobalData
        call fontWidth           // Ergebnis in st(0), wie fild
        add esp, 4
        pop edx                  // Rücksprung
        sub esp, 8               // ersetzter Befehl
        jmp edx
    }
}

// ActionScript-Aufrufe, die eine Bildschirmposition in Bühnenkoordinaten umrechnen (nur * 1/scaleX):
// MoveToolTip (0x910c70): fld x; ...; fmul [esi]; sub esp,8
// MoveRegionPopup (0x91b1a0) und MoveRegionConqueredNotice (0x91b3d0): fld x; fmul [edi]; sub esp,8
// Die 5 Bytes "fmul [reg]; sub esp,8" werden ein call, der vorher den Rand abzieht.
const char kToolTip[] =
    "8B 0D ?? ?? ?? ?? 8B 01 83 EC 20 56 57 FF 50 2C D9 44 24 2C 8B 3D ?? ?? ?? ?? 8B F0 D8 0E 83 EC 08";
const size_t kToolTipAt = 0x1C;
const char kRegionPopup[] =
    "8B 0D ?? ?? ?? ?? 8B 11 83 C4 10 FF 52 2C D9 44 24 40 8B F8 D8 0F 83 EC 08 8D 44 24 20";
const size_t kRegionPopupAt = 0x14;

__declspec(naked) void uiToolTipX() {
    __asm {
        fsub dword ptr [g_uiOffset]
        fmul dword ptr [esi]
        pop edx
        sub esp, 8
        jmp edx
    }
}

__declspec(naked) void uiRegionX() {
    __asm {
        fsub dword ptr [g_uiOffset]
        fmul dword ptr [edi]
        pop edx
        sub esp, 8
        jmp edx
    }
}

// Fenster der APT-Ebene (0x8703f0): Größe = Bühne * Skala. Mit gleicher Skala wäre es nur 1440 breit
// (bei 1920x1080), die Bühne reicht aber bis 1680. "fild [esp+0Ch]; mov edi,eax; fmul [edi]" (8 Bytes)
// wird ein call, der zusätzlich zweimal den Rand addiert: wieder volle Bildbreite.
const char kLayerWindow[] =
    "8B 0D ?? ?? ?? ?? 8B 11 83 C4 08 FF 52 28 DB 44 24 0C 8B F8 D8 0F E8 ?? ?? ?? ?? DB 44 24 10 8B D8";
const size_t kLayerWindowAt = 0x0E;

__declspec(naked) void uiLayerWidth() {
    __asm {
        mov edi, eax
        fild dword ptr [esp + 10h]  // [esp+0Ch] des Originals, der call hat 4 Bytes gepusht
        fmul dword ptr [edi]
        fadd dword ptr [g_uiOffset]
        fadd dword ptr [g_uiOffset]
        ret
    }
}

// Intro-Videos überspringen: zwei Stellen prüfen GlobalData.m_playIntro ([GlobalData]+0xBB6, INI-Feld
// "PlayIntro") mit "mov al,[ecx+0BB6h]; test al,al; jz ...":
// - 0x82ed69: EALogoMovie (jz short)
// - 0x832816: NewLineMovie, IntelLogo, THXLogo, Opening_Game_Cinematic (jz near), Ziel setzt danach
//   wie nach den Filmen [GlobalData]+0xBB7 = 1.
// Beide Sprünge werden unbedingt.
const char kIntroEaLogo[] = "8B 0D ?? ?? ?? ?? 8A 81 B6 0B 00 00 84 C0 74 ?? 6A 08 6A 00";
const char kIntroMovies[] = "8B 0D ?? ?? ?? ?? 8A 81 B6 0B 00 00 84 C0 0F 84";

// Oberfläche auf den 4:3-Bereich beschneiden (ClipUI): APT parkt Teile außerhalb der Bühne, die jetzt
// im Rand zu sehen wären. Alle APT-Zeichnungen laufen durch TheAptPlayer vtable +0x1C (0xb8ac20):
// call Rahmen-Anfang (+0x11), Zeichnen, call Rahmen-Ende (+0x1D), beide cdecl ohne Argumente. Die Welt
// ist da schon gezeichnet. Zwischen Anfang und Ende gilt ein D3D9-Scissor-Rechteck auf den 4:3-Bereich.
// Befehlsring um ein gewähltes Objekt (ControlBar-Knöpfe, Layout 0x8b1c80): Knopfbreite = W * 0.046875,
// Knopfhöhe = H * 0.0625, Radius aus der Breite. Bei 16:9 werden die runden Knöpfe oval. Breite wie die
// Höhe rechnen: getWidth (+2Ch) wird getHeight (+30h), der Faktor zeigt auf die 0.0625 der Höhe.
// Klickfläche ist das Fensterrechteck, sie folgt mit.
const char kRadialSize[] =
    "8B 0D ?? ?? ?? ?? 8B 11 FF 52 2C 85 C0 89 44 24 1C DB 44 24 1C 7D 06 D8 05 ?? ?? ?? ?? D8 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 89 46 28 8B 0D ?? ?? ?? ?? 8B 01 FF 50 30 85 C0 89 44 24 1C DB 44 24 1C 7D 06 D8 05 ?? ?? ?? ?? "
    "D8 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 89 46 2C";

const char kAptPass[] =
    "53 8A 1D ?? ?? ?? ?? 56 8B F1 C6 05 ?? ?? ?? ?? 00 E8 ?? ?? ?? ?? 8B CE E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 5E 88 1D";
const size_t kAptPassBegin = 0x11;
const size_t kAptPassEnd = 0x1D;
// Direct3D-9-Device: global, gelesen in einer Hülle um SetViewport (A1 <adresse> bei +4).
const char kD3dDevice[] = "8B 54 24 04 A1 ?? ?? ?? ?? 8B 08 52 50 FF 91 BC 00 00 00 FF 05 ?? ?? ?? ?? C3";
typedef void(__cdecl* VoidFn)();
VoidFn g_aptBegin = nullptr;
VoidFn g_aptEnd = nullptr;
IDirect3DDevice9** g_device = nullptr;
int* g_screenHeight = nullptr;

bool g_resolutionList = true;
bool g_horPlus = true;
bool g_hud = true;
bool g_videos = true;
bool g_skipIntro = true;
bool g_clipUi = true;
bool g_edgeLeft = true;

// Palantir und Banner an den linken Bildrand (EdgeLeft). Die APT-Filme liegen in 12 Ebenen (_level0..11),
// jede Ebene ist ein Objekt ohne Eltern ([obj+4Ch] == 0, Ebene [obj+8]) mit eigener Matrix ab [obj+10h],
// tx bei [obj+20h] in Bühnenpunkten. APT rechnet sie beim Zeichnen (0xcbda00), in die Knopfliste für den
// Treffertest und in Bounds/_xmouse ein. tx der Ebene um -Rand/scaleY verschoben: Bild, Klicks und
// Minikarte (Extern-Objekt, folgt der Matrix) sitzen zusammen am Bildrand.
// Zeichnen je Objekt: 0xcbdbb0 lädt "mov ebp, <zeichne>" (2D bei +0Fh, 3D bei +08h des Musters) und
// ruft ebp cdecl (ctx, obj, n). Die Operanden werden auf eigene Funktionen umgebogen.
const char kAptDrawList[] = "F6 05 ?? ?? ?? ?? 04 BD ?? ?? ?? ?? 75 05 BD";
// Laden von Palantir.apt: mov ecx,[TheAptPlayer]; ...; call [eax+3Ch] (loadMovie); mov [ebene],eax.
const char kPalantirLoad[] = "8B 0D ?? ?? ?? ?? 8B 01 89 7C 24 34 FF 50 3C 3B C7 A3";
// APT-Mausereignis: x = Ereignis >> 17 vorzeichenlos (shr eax,11h). Links der Bühne (x < 0) käme
// ~32600 an. Solange eine Ebene am Rand hängt, wird daraus sar (Byte C1 E8 -> C1 F8 bei +0Eh).
const char kAptMouseDecode[] = "8B C7 C1 EF 02 8B CF 81 E1 FF 7F 00 00 C1 E8 11";
// APT sammelt Dreiecke und zeichnet bei Zustandswechsel: flush 0xb8bd40, thiscall auf [renderer].
const char kAptFlush[] = "83 EC 44 56 8B F1 8B 8E D8 00 00 00 85 C9 7E 3F B8 56 55 55 55";
const char kAptRenderer[] = "51 A1 ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? 8B 4C 24 08 85 C9 0F 84";
const char* const kEdgeMovies[] = {"Palantir.apt", "BannerUI.apt"};

typedef void(__cdecl* DrawObjFn)(void* ctx, uint8_t* obj, int n);
typedef void(__thiscall* FlushFn)(void* renderer);
DrawObjFn g_drawObj2d = nullptr;
DrawObjFn g_drawObj3d = nullptr;
uint8_t** g_aptPlayer = nullptr;
uint8_t* g_mouseShift = nullptr;  // Byte E8 (shr) oder F8 (sar)
FlushFn g_aptFlush = nullptr;
void** g_aptRenderer = nullptr;
bool g_edgeSeen = false;    // in diesem Durchgang eine Rand-Ebene gezeichnet
bool g_edgeActive = false;  // Stand des Maus-Bytes

struct EdgeRoot {
    uint8_t* obj;
    float base;     // tx, wie APT es gesetzt hat
    float written;  // tx, wie wir es gesetzt haben
};
EdgeRoot g_edgeRoots[12] = {};

void scissor(IDirect3DDevice9* device, float left) {
    RECT rect;
    rect.left = static_cast<LONG>(left);
    rect.top = 0;
    rect.right = static_cast<LONG>(*g_ui.screenWidth - g_uiOffset + 0.5f);
    rect.bottom = *g_screenHeight;
    device->SetScissorRect(&rect);
}

bool clipping() {
    return g_clipUi && g_device != nullptr && *g_device != nullptr && g_uiOffset > 0.0f && g_screenHeight != nullptr;
}

bool isEdgeLevel(int level) {
    uint8_t* player = g_aptPlayer ? *g_aptPlayer : nullptr;
    if (player == nullptr || level < 0 || level >= 12) {
        return false;
    }
    uint8_t* slot = player + 0xA8 + level * 0x14;
    if (*reinterpret_cast<int*>(slot + 0x0C) != level || (slot[0x10] & 2) == 0) {
        return false;
    }
    const char* buffer = *reinterpret_cast<const char**>(slot);  // AsciiString, Zeichen ab +8
    if (buffer == nullptr) {
        return false;
    }
    for (const char* name : kEdgeMovies) {
        if (_stricmp(buffer + 8, name) == 0) {
            return true;
        }
    }
    return false;
}

void drawObj(DrawObjFn original, void* ctx, uint8_t* obj, int n) {
    int level = *reinterpret_cast<int*>(obj + 8);
    if (*reinterpret_cast<void**>(obj + 0x4C) != nullptr || !isEdgeLevel(level)) {
        original(ctx, obj, n);
        return;
    }
    // tx bleibt nach dem Zeichnen stehen: Treffertest und Bounds lesen es später.
    EdgeRoot& root = g_edgeRoots[level];
    float* tx = reinterpret_cast<float*>(obj + 0x20);
    if (root.obj != obj || *tx != root.written) {  // neue Ebene, oder ActionScript hat _x gesetzt
        root.obj = obj;
        root.base = *tx;
    }
    root.written = root.base - (g_uiOffset > 0.0f ? g_uiOffset / g_ui.scale[1] : 0.0f);
    *tx = root.written;
    g_edgeSeen = true;
    if (!clipping() || g_aptFlush == nullptr || *g_aptRenderer == nullptr) {
        original(ctx, obj, n);
        return;
    }
    // Nur diese Ebene darf in den linken Rand: vorher und nachher den Dreieckspuffer leeren.
    IDirect3DDevice9* device = *g_device;
    g_aptFlush(*g_aptRenderer);
    scissor(device, 0.0f);
    original(ctx, obj, n);
    g_aptFlush(*g_aptRenderer);
    scissor(device, g_uiOffset);
}

void __cdecl drawObj2d(void* ctx, uint8_t* obj, int n) {
    drawObj(g_drawObj2d, ctx, obj, n);
}

void __cdecl drawObj3d(void* ctx, uint8_t* obj, int n) {
    drawObj(g_drawObj3d, ctx, obj, n);
}

// Maus links der Bühne nur annehmen, solange eine Rand-Ebene sichtbar ist (im Menü bleiben links
// geparkte, unsichtbare Knöpfe so wie bisher unerreichbar).
void edgeFrame() {
    bool active = g_edgeSeen && g_uiOffset > 0.0f;
    g_edgeSeen = false;
    if (g_mouseShift != nullptr && active != g_edgeActive) {
        uint8_t byte = active ? 0xF8 : 0xE8;
        core::mem::write(g_mouseShift, &byte, 1);
        g_edgeActive = active;
    }
}

void __cdecl aptBeginClipped() {
    g_aptBegin();
    edgeFrame();
    if (!clipping()) {
        return;
    }
    scissor(*g_device, g_uiOffset);
    (*g_device)->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
}

void __cdecl aptEndClipped() {
    g_aptEnd();
    if (g_clipUi && g_device != nullptr && *g_device != nullptr) {
        (*g_device)->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    }
}

uint8_t* findOne(const char* text);

void patchIntro() {
    if (!g_skipIntro) {
        core::log::write("Intro: per INI an (Videos laufen)");
        return;
    }
    uint8_t* ea = findOne(kIntroEaLogo);
    uint8_t* movies = findOne(kIntroMovies);
    if (ea == nullptr || movies == nullptr) {
        core::log::write("Intro: Stellen nicht eindeutig (EA-Logo %p, Filme %p), nichts geändert", ea, movies);
        return;
    }
    static const uint8_t kJmpShort = 0xEB;
    static const uint8_t kNopJmpNear[] = {0x90, 0xE9};
    core::mem::write(ea + 14, &kJmpShort, 1);
    core::mem::write(movies + 14, kNopJmpNear, 2);  // 0F 84 rel32 -> 90 E9 rel32, gleiches Ende, gleiches Ziel
    core::log::write("Intro: Videos übersprungen (EA-Logo bei %p, weitere bei %p)", ea + 14, movies + 14);
}

// Ersetzt an jeder Fundstelle (genau expected Stück) count Bytes ab offset durch call stub + nop.
bool patchCalls(const char* name, const char* pattern, size_t expected, size_t offset, size_t count,
                const void* stub) {
    std::vector<uint8_t*> hits =
        core::findInModule(GetModuleHandleA(nullptr), core::Pattern(pattern), expected + 1);
    if (hits.size() != expected) {
        core::log::write("Oberfläche: %s %u-mal gefunden statt %u, nicht geändert", name,
                         static_cast<unsigned>(hits.size()), static_cast<unsigned>(expected));
        return false;
    }
    for (uint8_t* hit : hits) {
        core::mem::hookCall(hit + offset, stub);
        if (count > 5) {
            core::mem::nop(hit + offset + 5, count - 5);
        }
        core::log::write("Oberfläche: %s bei %p", name, hit + offset);
    }
    return true;
}

void patchVideos() {
    if (!g_videos) {
        core::log::write("Videos: per INI aus");
        return;
    }
    uint8_t* fit = nullptr;
    uint8_t* rect = nullptr;
    {
        std::vector<uint8_t*> a = core::findInModule(GetModuleHandleA(nullptr), core::Pattern(kMovieFit), 2);
        std::vector<uint8_t*> b = core::findInModule(GetModuleHandleA(nullptr), core::Pattern(kMovieRect), 2);
        fit = a.size() == 1 ? a[0] : nullptr;
        rect = b.size() == 1 ? b[0] : nullptr;
    }
    if (fit == nullptr || rect == nullptr) {
        core::log::write("Videos: Stellen nicht eindeutig (Einpassen %p, Rechteck %p), nichts geändert", fit, rect);
        return;
    }
    core::mem::hookJump(fit, reinterpret_cast<const void*>(&movieFit));
    core::mem::hookJump(rect, reinterpret_cast<const void*>(&movieSetRect));
    core::log::write("Videos: Einpassen bei %p und setMovieRect bei %p ersetzt", fit, rect);
    std::vector<uint8_t*> layer = core::findInModule(GetModuleHandleA(nullptr), core::Pattern(kLayerSet), 2);
    if (layer.size() != 1) {
        core::log::write("Ladebilder: Layer::set nicht eindeutig (%u Treffer), bleiben gestreckt",
                         static_cast<unsigned>(layer.size()));
        return;
    }
    core::mem::hookJump(layer[0], reinterpret_cast<const void*>(&layerSet));
    core::log::write("Ladebilder: Layer::set bei %p ersetzt (Titel- und Ladebild 4:3)", layer[0]);
}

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

void patchEdgeLeft() {
    uint8_t* list = findOne(kAptDrawList);
    uint8_t* load = findOne(kPalantirLoad);
    uint8_t* mouse = findOne(kAptMouseDecode);
    uint8_t* flush = findOne(kAptFlush);
    uint8_t* renderer = findOne(kAptRenderer);
    if (list == nullptr || load == nullptr || mouse == nullptr) {
        core::log::write("Rand: Stellen nicht eindeutig (Zeichenliste %p, Palantir-Laden %p, Maus %p), "
                         "Palantir bleibt mittig",
                         list, load, mouse);
        return;
    }
    if (flush != nullptr && renderer != nullptr) {
        g_aptFlush = reinterpret_cast<FlushFn>(flush);
        g_aptRenderer = addressAt<void*>(renderer + 2);
    } else {
        core::log::write("Rand: Puffer-Leeren nicht gefunden (%p, %p), Rand-Ebenen werden mit beschnitten",
                         flush, renderer);
    }
    g_aptPlayer = addressAt<uint8_t*>(load + 2);
    g_mouseShift = mouse + 0x0E;
    g_drawObj3d = *reinterpret_cast<DrawObjFn*>(list + 0x08);
    g_drawObj2d = *reinterpret_cast<DrawObjFn*>(list + 0x0F);
    DrawObjFn mine3d = &drawObj3d;
    DrawObjFn mine2d = &drawObj2d;
    core::mem::write(list + 0x08, &mine3d, sizeof(mine3d));
    core::mem::write(list + 0x0F, &mine2d, sizeof(mine2d));
    core::log::write("Rand: Palantir und Banner am linken Bildrand (Zeichenliste %p, Original 2D %p, 3D %p, "
                     "TheAptPlayer %p, Maus-Byte %p)",
                     list, g_drawObj2d, g_drawObj3d, g_aptPlayer, g_mouseShift);
}

void patchUi() {
    if (!g_hud) {
        core::log::write("Oberfläche: per INI aus");
        return;
    }
    uint8_t* start = findOne(kUiRootStart);
    uint8_t* scale = findOne(kUiRootScale);
    uint8_t* screen = findOne(kScreenSize);
    uint8_t* mouse = findOne(kUiMouse);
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
    // Ohne passende Maus wäre die Oberfläche nicht bedienbar: alles oder nichts.
    if (start == nullptr || scale == nullptr || screen == nullptr || copy == nullptr || mouse == nullptr ||
        scale < start || scale > start + 0x100) {
        core::log::write("Oberfläche: Stellen nicht eindeutig (Anfang %p, Skala %p, Bildgröße %p, Kopie %p, "
                         "Maus %p), nichts geändert",
                         start, scale, screen, copy, mouse);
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
    core::mem::hookCall(mouse + kUiMouseX, reinterpret_cast<const void*>(&uiMouseX));
    core::log::write("Oberfläche: Maus-x bei %p um den Rand verschoben", mouse + kUiMouseX);
    // Folgestellen: jede für sich, fehlt eine, bleibt nur sie wie im Original.
    patchCalls("Schriftgröße", kFontSize, 1, kFontSizeAt, 6, reinterpret_cast<const void*>(&uiFontWidth));
    patchCalls("Tooltip-x", kToolTip, 1, kToolTipAt, 5, reinterpret_cast<const void*>(&uiToolTipX));
    patchCalls("Region-Popup-x", kRegionPopup, 2, kRegionPopupAt, 5, reinterpret_cast<const void*>(&uiRegionX));
    patchCalls("Ebenen-Fensterbreite", kLayerWindow, 1, kLayerWindowAt, 8,
               reinterpret_cast<const void*>(&uiLayerWidth));
    if (uint8_t* radial = findOne(kRadialSize)) {
        uint8_t getHeight = 0x30;
        core::mem::write(radial + 0x0A, &getHeight, 1);
        core::mem::write(radial + 0x1F, radial + 0x4A, 4);
        core::log::write("Oberfläche: Befehlsring rund (Knopfbreite aus der Höhe) bei %p", radial);
    } else {
        core::log::write("Oberfläche: Befehlsring nicht eindeutig gefunden, bleibt gestreckt");
    }
    // Anfang und Ende des APT-Durchgangs: für ClipUI und für das Maus-Byte von EdgeLeft.
    if (g_clipUi || g_edgeLeft) {
        uint8_t* pass = findOne(kAptPass);
        uint8_t* dev = findOne(kD3dDevice);
        void* begin = pass ? core::mem::branchTarget(pass + kAptPassBegin) : nullptr;
        void* end = pass ? core::mem::branchTarget(pass + kAptPassEnd) : nullptr;
        if (begin == nullptr || end == nullptr || dev == nullptr) {
            core::log::write("Oberfläche: APT-Durchgang nicht gefunden (Durchgang %p, Device %p), "
                             "kein Beschneiden, kein Rand",
                             pass, dev);
            g_clipUi = false;
            g_edgeLeft = false;
        } else {
            g_aptBegin = reinterpret_cast<VoidFn>(begin);
            g_aptEnd = reinterpret_cast<VoidFn>(end);
            g_device = addressAt<IDirect3DDevice9*>(dev + 5);
            g_screenHeight = addressAt<int>(screen + 0x11);
            core::mem::hookCall(pass + kAptPassBegin, reinterpret_cast<const void*>(&aptBeginClipped));
            core::mem::hookCall(pass + kAptPassEnd, reinterpret_cast<const void*>(&aptEndClipped));
            core::log::write("Oberfläche: APT-Durchgang %p, Device-Zeiger %p, beschneiden %d", pass, g_device,
                             g_clipUi ? 1 : 0);
        }
    }
    if (g_edgeLeft) {
        patchEdgeLeft();
    }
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
    patchVideos();
    patchIntro();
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
    g_hud = ini.getBool("Resolution", "HUD", true);
    g_videos = ini.getBool("Resolution", "Videos", true);
    g_skipIntro = ini.getBool("Resolution", "SkipIntro", true);
    g_clipUi = ini.getBool("Resolution", "ClipUI", true);
    g_edgeLeft = ini.getBool("Resolution", "EdgeLeft", true);
    core::log::write("Einstellungen: ResolutionList=%d HorPlus=%d HUD=%d Videos=%d SkipIntro=%d ClipUI=%d "
                     "EdgeLeft=%d (INI %s)",
                     g_resolutionList ? 1 : 0, g_horPlus ? 1 : 0, g_hud ? 1 : 0, g_videos ? 1 : 0,
                     g_skipIntro ? 1 : 0, g_clipUi ? 1 : 0, g_edgeLeft ? 1 : 0, ini.exists() ? "gefunden" : "fehlt");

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
