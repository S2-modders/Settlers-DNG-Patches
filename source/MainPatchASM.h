#pragma once

#include <windows.h>

namespace DecryptPatch {
    bool injectFileLoad(DWORD* fileloadFktAddr);
    bool injectFileStore(DWORD* fileloadEndFktAddr);
}

namespace FogPatch {
    bool injectJumperFog(DWORD* fogStart, DWORD* fogEnd);
}
