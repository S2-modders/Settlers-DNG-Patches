/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */

#include <cstring>

#include <Logger.h>
#include <Helper.h>

#include "MainPatchASM.h"

namespace MainPatchASM_Logger {
    Logging::Logger logger("ASM");
}
using MainPatchASM_Logger::logger;


/*
 * Fog distance patch
 *
 * The time-of-day interpolator computes the fog start / end every frame and stores
 * them in the environment object (+0x6C / +0x70). Everything fog related reads them
 * from there: the D3D fog range, the distance haze and the terrain cell culling.
 * We hook both stores and multiply the value by fogScale before it is written.
 */
namespace FogPatch {

    extern "C" {
        float fogScale = 1.0f;
        DWORD fogRetStart;
        DWORD fogRetEnd;
    }

    // replaces: fstp dword ptr [esi+0x6C]; fld st(0)
    __attribute__((naked)) void jumperFogStart() {
        asm(
            ".intel_syntax noprefix\n"
            "fmul dword ptr [_fogScale]\n"
            "fstp dword ptr [esi + 0x6C]\n"
            "fld st(0)\n"
            "jmp dword ptr [_fogRetStart]\n"
            ".att_syntax prefix\n"
        );
    }

    // replaces: fstp dword ptr [esi+0x70]; fmul dword ptr [eax+0x40]
    __attribute__((naked)) void jumperFogEnd() {
        asm(
            ".intel_syntax noprefix\n"
            "fmul dword ptr [_fogScale]\n"
            "fstp dword ptr [esi + 0x70]\n"
            "fmul dword ptr [eax + 0x40]\n"
            "jmp dword ptr [_fogRetEnd]\n"
            ".att_syntax prefix\n"
        );
    }

    // writes JMP + NOP padding with a single write, so the code is never half patched
    static void writeJump(BYTE* at, void* target, int len, DWORD& ret) {
        BYTE buf[8];
        memset(buf, 0x90, sizeof(buf));
        buf[0] = 0xE9;
        DWORD rel = (DWORD)target - (DWORD)at - 5;
        memcpy(buf + 1, &rel, sizeof(rel));

        ret = (DWORD)at + len;
        writeBytes(at, buf, len);
    }

    bool injectFogScale(BYTE* fogStartStore, BYTE* fogEndStore) {
        const BYTE expectedStart[] = { 0xD9, 0x5E, 0x6C, 0xD9, 0xC0 };      // fstp [esi+6C]; fld st(0)
        const BYTE expectedEnd[] = { 0xD9, 0x5E, 0x70, 0xD8, 0x48, 0x40 };  // fstp [esi+70]; fmul [eax+40]

        if (memcmp(fogStartStore, expectedStart, sizeof(expectedStart)) != 0
            || memcmp(fogEndStore, expectedEnd, sizeof(expectedEnd)) != 0) {
            logger.error("fog patch: unexpected code in fog interpolation, skipping");
            return false;
        }

        writeJump(fogStartStore, (void*)jumperFogStart, sizeof(expectedStart), fogRetStart);
        writeJump(fogEndStore, (void*)jumperFogEnd, sizeof(expectedEnd), fogRetEnd);

        logger.info("Fog distance function inject");
        return true;
    }
}
