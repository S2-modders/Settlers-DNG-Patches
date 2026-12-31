/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */
#pragma once

#include "Config.h"

namespace GameEntry {
    using Callback = void (*)(PatchSettings* settings);

    /*
     * Runs onEntry once the game code is final, on the game's main thread right before
     * the entry point of the exe, so nothing of the game has run yet. Call from DllMain.
     *
     * The GOG exe is UPX packed: its code is unpacked after DllMain and the call targets
     * are rewritten after that, patching earlier crashes or gets undone. We hook the last
     * jump of the UPX stub (to the original entry point). Other versions run onEntry directly.
     */
    void install(PatchSettings* settings, Callback onEntry);

    // blocks until onEntry has run
    void wait();
}
