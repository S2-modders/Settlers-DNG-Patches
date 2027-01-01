/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */

#include <cstdio>
#include <cstring>

#include <windows.h>

#include <Logger.h>
#include <Helper.h>

#include "VersionBanner.h"

namespace VersionBanner_Logger {
    Logging::Logger logger("BANNER");
}
using VersionBanner_Logger::logger;


/*
 * Version label in the multiplayer menu
 *
 * The multiplayer menu (LAN / Internet / Direct IP) builds a label in its bottom right corner:
 *   x = 760 / screenWidth + origin            fild [screenWidth]; fdivr [760.0f]
 *   ...
 *   std::ostringstream s; s << "Version " << patchLevel;
 * (patchLevel is the build number of the exe, 11757 base game / 11758 addon).
 *
 * The patch replaces the "Version " string with our own prefix, so the label reads
 *   "Community Patch <patchlevel> by zocker_160 | Version 11757"
 * and moves the label to the lower left corner (above the LOGIN button), where the longer text fits.
 * The label uses the menu's 1024x768 layout, the original text starts at x = 760.
 *
 * The label's font is set by name: push 0xB; push "dark_system"; (std::string::assign)
 * Dark text without outline is hardly readable on the background picture, so the patch uses
 * "light_system_outlined" instead (light text with a dark outline, one of the game's fonts).
 */
struct BannerOffsets {
    DWORD versionText;  // mov eax, [patchLevel]; push eax; lea ecx, [esp+0xC8]; push "Version "; push ecx
};

const BannerOffsets bannerOffsets_Base_GOG   = { 0x0DC31A };
const BannerOffsets bannerOffsets_Base_Gold  = { 0x0DC65A };
const BannerOffsets bannerOffsets_Addon_Gold = { 0x0E69EA };

// from versionText to the "fdivr dword ptr [760.0f]" that computes the label's x position
const int labelXOffset = -0x2A;
const int versionStringOffset = 14;   // operand of push "Version "
// from versionText to "push 0xB; push "dark_system"", the label's font
const int labelFontOffset = 0x88;

const float originalLabelX = 760.0f;
const float newLabelX = 125.0f;   // left edge of the "User name" label and the LOGIN button

namespace VersionBanner {
    char text[128];
    float labelX = newLabelX;
    const char labelFont[] = "light_system_outlined";

    // A1 imm32; 50; 8D 8C 24 C8 00 00 00; 68 imm32; 51
    bool isVersionText(const BYTE* code) {
        const BYTE pattern[] = {
            0xA1, 0, 0, 0, 0, 0x50, 0x8D, 0x8C, 0x24, 0xC8, 0x00, 0x00, 0x00, 0x68, 0, 0, 0, 0, 0x51,
        };
        const BYTE mask[] = {
            1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1,
        };
        for (size_t i = 0; i < sizeof(pattern); i++) {
            if (mask[i] && code[i] != pattern[i])
                return false;
        }
        const char* versionString = *(const char**)(code + versionStringOffset);
        return !IsBadReadPtr(versionString, 9) && memcmp(versionString, "Version ", 9) == 0;
    }

    // fdivr dword ptr [imm32] with imm32 -> 760.0f
    bool isLabelX(const BYTE* code) {
        if (code[0] != 0xD8 || code[1] != 0x3D)
            return false;
        const float* x = *(const float**)(code + 2);
        return !IsBadReadPtr(x, sizeof(float)) && *x == originalLabelX;
    }

    // 6A 0B 68 imm32 with imm32 -> "dark_system"
    bool isLabelFont(const BYTE* code) {
        if (code[0] != 0x6A || code[1] != 0x0B || code[2] != 0x68)
            return false;
        const char* font = *(const char**)(code + 3);
        return !IsBadReadPtr(font, 12) && memcmp(font, "dark_system", 12) == 0;
    }
}

bool VersionBanner::install(GameVersion version) {
    const BannerOffsets* offsets;
    switch (version) {
    case V_BASE_GOG:   offsets = &bannerOffsets_Base_GOG; break;
    case V_BASE_GOLD:  offsets = &bannerOffsets_Base_Gold; break;
    case V_ADDON_GOLD: offsets = &bannerOffsets_Addon_Gold; break;
    default:
        logger.warn("version banner not available for this game version");
        return false;
    }

    BYTE* versionText = (BYTE*)calcAddress(offsets->versionText);
    BYTE* labelXCode = versionText + labelXOffset;
    BYTE* labelFontCode = versionText + labelFontOffset;
    if (!isVersionText(versionText) || !isLabelX(labelXCode) || !isLabelFont(labelFontCode)) {
        logger.error("version banner: unexpected code in the multiplayer menu, skipping");
        return false;
    }

    snprintf(
        text, sizeof(text),
        "Community Patch v%d.%d (%d) by zocker_160 | Gameversion ",
        VERSION_MAJ, VERSION_MIN, PATCHLEVEL
    );

    DWORD textAddr = (DWORD)text;
    DWORD labelXAddr = (DWORD)&labelX;
    writeBytes(versionText + versionStringOffset, &textAddr, sizeof(textAddr));
    writeBytes(labelXCode + 2, &labelXAddr, sizeof(labelXAddr));

    // push strlen(labelFont); push labelFont
    BYTE fontCode[7] = { 0x6A, (BYTE)(sizeof(labelFont) - 1), 0x68 };
    DWORD fontAddr = (DWORD)labelFont;
    memcpy(fontCode + 3, &fontAddr, sizeof(fontAddr));
    writeBytes(labelFontCode, fontCode, sizeof(fontCode));

    logger.info() << "version banner installed: " << text << std::endl;
    return true;
}
