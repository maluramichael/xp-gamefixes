// Exporte von dsound.dll (Windows XP SP3), Ordinale in dsound.def.
// Viele Spiele importieren dsound per Ordinal (NFSU: Ordinal 1 = DirectSoundCreate).
#pragma once

#define PROXY_NAME "dsound"
#define PROXY_DLL PROXY_NAME ".dll"

#define PROXY_EXPORTS(X)            \
    X(DirectSoundCreate)            \
    X(DirectSoundEnumerateA)        \
    X(DirectSoundEnumerateW)        \
    X(DllCanUnloadNow)              \
    X(DllGetClassObject)            \
    X(DirectSoundCaptureCreate)     \
    X(DirectSoundCaptureEnumerateA) \
    X(DirectSoundCaptureEnumerateW) \
    X(GetDeviceID)                  \
    X(DirectSoundFullDuplexCreate)  \
    X(DirectSoundCreate8)           \
    X(DirectSoundCaptureCreate8)
