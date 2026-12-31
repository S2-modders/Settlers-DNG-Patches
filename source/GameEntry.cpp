/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */

#include <cstring>

#include <windows.h>

#include <Logger.h>
#include <Helper.h>

#include "GameEntry.h"

namespace GameEntry_Logger {
    Logging::Logger logger("ENTRY");
}
using GameEntry_Logger::logger;


namespace GameEntry {
    PatchSettings* patchSettings = nullptr;
    Callback callback = nullptr;
    HANDLE entryEvent = nullptr;

    void run() {
        if (callback)
            callback(patchSettings);
        SetEvent(entryEvent);
    }

    // end of the UPX 3.x stub: popad; lea eax, [esp-0x80]; push 0; cmp esp, eax; jne -6; sub esp, -0x80; jmp OEP
    const BYTE upxTail[] = { 0x61, 0x8D, 0x44, 0x24, 0x80, 0x6A, 0x00, 0x39, 0xC4, 0x75, 0xFA, 0x83, 0xEC, 0x80, 0xE9 };

    BYTE* findUpxJump() {
        BYTE* base = (BYTE*)getBaseModule();
        auto* dos = (IMAGE_DOS_HEADER*)base;
        auto* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
        auto* sec = IMAGE_FIRST_SECTION(nt);

        for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
            if (strncmp((const char*)sec->Name, "UPX1", 8) != 0)
                continue;

            BYTE* start = base + sec->VirtualAddress;
            DWORD size = sec->SizeOfRawData < sec->Misc.VirtualSize ? sec->SizeOfRawData : sec->Misc.VirtualSize;
            if (size < sizeof(upxTail) + 4)
                return nullptr;

            // the stub is at the end of the section
            for (BYTE* p = start + size - sizeof(upxTail) - 4; p >= start; p--) {
                if (memcmp(p, upxTail, sizeof(upxTail)) == 0)
                    return p + sizeof(upxTail) - 1;
            }
        }
        return nullptr;
    }
}

extern "C" {
    DWORD gameEntryPoint;
    void __cdecl onGameEntry();
}

void onGameEntry() {
    logger.debug("game unpacked, running early patches");
    GameEntry::run();
}

// replaces the target of the UPX stub's "jmp OEP", the registers are those for the entry point
__attribute__((naked)) void gameEntryJumper() {
    asm(
        ".intel_syntax noprefix\n"
        "pushad\n"
        "pushfd\n"
        "call _onGameEntry\n"
        "popfd\n"
        "popad\n"
        "jmp dword ptr [_gameEntryPoint]\n"
        ".att_syntax prefix\n"
    );
}

namespace GameEntry {

    void install(PatchSettings* settings, Callback onEntry) {
        patchSettings = settings;
        callback = onEntry;
        entryEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);

        if (settings->gameVersion != V_BASE_GOG) {
            // not packed, the code is final already
            run();
            return;
        }

        BYTE* jmp = findUpxJump();
        if (!jmp) {
            logger.error("GOG exe: UPX stub not found, the early patches are skipped");
            SetEvent(entryEvent);
            return;
        }

        gameEntryPoint = (DWORD)jmp + 5 + *(int*)(jmp + 1);
        DWORD rel = (DWORD)&gameEntryJumper - (DWORD)jmp - 5;
        writeBytes(jmp + 1, &rel, sizeof(rel));

        logger.debug() << "hooked UPX stub, entry point: " << std::hex << gameEntryPoint << std::dec << std::endl;
    }

    void wait() {
        if (entryEvent)
            WaitForSingleObject(entryEvent, INFINITE);
    }
}
