// Exporte von d3d9.dll (Windows XP SP3, DirectX 9.0c), Ordinale in d3d9.def.
#pragma once

#define PROXY_NAME "d3d9"
#define PROXY_DLL PROXY_NAME ".dll"

#define PROXY_EXPORTS(X)               \
    X(CheckFullscreen)                 \
    X(Direct3DShaderValidatorCreate9)  \
    X(PSGPError)                       \
    X(PSGPSampleTexture)               \
    X(D3DPERF_BeginEvent)              \
    X(D3DPERF_EndEvent)                \
    X(D3DPERF_GetStatus)               \
    X(D3DPERF_QueryRepeatFrame)        \
    X(D3DPERF_SetMarker)               \
    X(D3DPERF_SetOptions)              \
    X(D3DPERF_SetRegion)               \
    X(DebugSetLevel)                   \
    X(DebugSetMute)                    \
    X(Direct3DCreate9)
