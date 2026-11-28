// Exporte von dinput8.dll (Windows XP SP3), Ordinale in dinput8.def.
#pragma once

#define PROXY_NAME "dinput8"
#define PROXY_DLL PROXY_NAME ".dll"

#define PROXY_EXPORTS(X)   \
    X(DirectInput8Create)  \
    X(DllCanUnloadNow)     \
    X(DllGetClassObject)   \
    X(DllRegisterServer)   \
    X(DllUnregisterServer)
