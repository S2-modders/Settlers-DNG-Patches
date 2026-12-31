#pragma once

#include <windows.h>

namespace FogPatch {
    // multiplier for the interpolated fog start / end, updated every frame
    extern "C" float fogScale;

    bool injectFogScale(BYTE* fogStartStore, BYTE* fogEndStore);
}
