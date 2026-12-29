/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */

#include <cstring>
#include <fstream>

#include <Logger.h>
#include <Helper.h>

#include "MainPatchASM.h"

namespace MainPatchASM_Logger {
    Logging::Logger logger("ASM");
}
using MainPatchASM_Logger::logger;


namespace DecryptPatch {

    struct Stringbla {
        DWORD unknown;
        char* filename;
        DWORD unknown2;
        DWORD unknown3;
        DWORD unknown4;
        int length;
        int bufferSize;
    };
    
    extern "C" {
        DWORD FilenamePtr = 0;
        DWORD FilebufferPtr = 0;
        DWORD FilebufferSizePtr = 0;
        DWORD ret3;
        DWORD ret4;
        bool IsEncrypted = false;

        void lolol2();
        void storeDecryptedData();
    }
    
    void lolol2() {
        Stringbla* ptr = (Stringbla*)FilenamePtr;
        char* filebuffer = *(char**)FilebufferPtr;
    
        IsEncrypted = strncmp(filebuffer + 0x4, "rc00", 4) == 0;
    
        logger.debug() << "-- loading: " 
            << (IsEncrypted ? "encrypted" : "raw")
            << " | "
            << ptr->filename 
            << std::endl;

#if 0
        logger.info(" -------- new file -------- ");
        logger.info() << "EBX content: \n"
            << "filename: " << ptr->filename << "\n"
            << "string length: " << ptr->length << "\n"
            << "string buffer size: " << ptr->bufferSize << "\n"
            << "first file bytes: " << **(int**)FilebufferPtr << "\n"
            << "file buffer size: " << *(int*)FilebufferSizePtr << "\n"
            << "file encrypted: ";
    
        if (IsEncrypted) {
            logger.naked("YES");
        }
        else {
            logger.naked("NO");
        }
    
        logger.naked() << std::endl;
#endif
    }
    
    __attribute__((naked)) void nakedFileLoadTest() {
        asm(
            ".intel_syntax noprefix\n"
            "push eax\n"
            "mov eax, [esp + 0x28 + 0x4]\n"
            "mov [_FilenamePtr], eax\n"
            "mov eax, [esp + 0x28 + 0x4 + 0x4]\n"
            "mov [_FilebufferPtr], eax\n"
            "mov eax, [esp + 0x28 + 0x4 + 0x4 + 0x4]\n"
            "mov [_FilebufferSizePtr], eax\n"
            "pop eax\n"

            "push ebx\n"
            "push ebp\n"
            "push esi\n"
            "mov [esp + 0x2C], eax\n"

            "pushad\n"
            "call _lolol2\n"
            "popad\n"

            "cmp byte ptr [_IsEncrypted], 0\n"
            "je 1f\n"
            "jmp dword ptr [_ret3]\n"
            "1:\n"
            // cleanup and RET
            "pop esi\n"
            "pop ebp\n"
            "pop ebx\n"
            "add esp, 0x24\n"
            "ret\n"
            ".att_syntax prefix\n"
        );
    }
    
    void storeDecryptedData() {
        Stringbla* ptr = (Stringbla*)FilenamePtr;
        char* filebuffer = (char*)FilebufferPtr;
        int filebuffersize = (int)FilebufferSizePtr;
    
        const char suffix[9] = ".decrypt";
        int newStringSize = ptr->length + sizeof(suffix);
        
        char* newFilename = new char[newStringSize];
    
        strncpy_s(newFilename, newStringSize, ptr->filename, ptr->length);
        strncat_s(newFilename, newStringSize, suffix, sizeof(suffix));
    
        /*
        logger.debug() << "NEW FILENAME: " << newFilename << "\n"
            << "filebuffersize: " << filebuffersize
            << std::endl;
        */
    
        std::ofstream fileOutput;
        fileOutput.open(newFilename, std::ios::binary | std::ios::trunc);
        fileOutput.write(filebuffer, filebuffersize);
        fileOutput.close();
    
        delete[] newFilename;
    }
    
    __attribute__((naked)) void storeEncryptedData() {
        asm(
            ".intel_syntax noprefix\n"
            "push edx\n"
            "push ecx\n"
            "mov edx, [esp + 0x10 + 0x8]\n"
            "mov [_FilebufferSizePtr], edx\n"
            "mov ecx, [esp + 0x14 + 0x8]\n"
            "mov [_FilebufferPtr], ecx\n"
            "pop ecx\n"
            "pop edx\n"

            "pushad\n"
            "call _storeDecryptedData\n"
            "popad\n"

            "mov esi, [esp + 0x3C]\n"
            "mov eax, [esi]\n"
            "jmp dword ptr [_ret4]\n"
            ".att_syntax prefix\n"
        );
    }

    bool injectFileLoad(DWORD* fileloadFktAddr) {
        bool res = functionInjectorReturn(fileloadFktAddr, (void*)nakedFileLoadTest, ret3, 7);
    
        if (res) {
            logger.info("Data decrypt function inject");
        }
    
        return res;
    }
    
    bool injectFileStore(DWORD* fileloadEndFktAddr) {
        bool res = functionInjectorReturn(fileloadEndFktAddr, (void*)storeEncryptedData, ret4, 6);
    
        if (res) {
            logger.info("Data decrypt store function inject");
        }
    
        return res;
    }
}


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
