#pragma once

#include <windows.h>

namespace DecryptPatch {
    bool injectFileLoad(DWORD* fileloadFktAddr);
    bool injectFileStore(DWORD* fileloadEndFktAddr);
}

namespace FogPatch {
    // multiplier for the interpolated fog start / end, updated every frame
    extern "C" float fogScale;

    bool injectFogScale(BYTE* fogStartStore, BYTE* fogEndStore);
}
