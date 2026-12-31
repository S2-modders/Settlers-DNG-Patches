/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */
#pragma once

#include "Config.h"

namespace FileDecryptPatch {
    /*
     * Gets rid of the game file encryption:
     * - the game loads unencrypted files
     * - all encrypted files in data/ are decrypted once with the game's own functions,
     *   right before the game loads its first file (with a splash screen)
     * - the multiplayer data checksum gives the same result for encrypted and decrypted files
     *
     * Must be installed before the game runs (see GameEntry).
     */
    bool install(GameVersion version);
}
