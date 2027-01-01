/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */
#pragma once

#include "Config.h"

namespace VersionBanner {
    /*
     * Shows "Community Patch <patchlevel> by zocker_160" in the version label of the
     * multiplayer menu (LAN / Internet / Direct IP), the patchlevel is the one the lobby
     * patch writes into network.ini (PATCHLEVEL).
     *
     * Must be installed before the game builds its menus (see GameEntry).
     */
    bool install(GameVersion version);
}
