/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 * 
 * This source code is licensed under GPL-v3
 * 
 */
#pragma once

#include <Helper.h>

#include "Config.h"

const int version_maj = 3;
const int version_min = 0;


struct PatchData {
    memoryPTR worldObject;
    memoryPTR maxZoom;
    memoryPTR currZoom;
    DWORD zoomIncrAddr;
    DWORD zoomDecrAddr;
    DWORD fileLoadAddr;
    DWORD fileLoadEndAddr;
    DWORD lobbyVersionFilterAddr1;
    DWORD lobbyVersionFilterAddr2;
    // view distance patch, 0 = unknown for this game version
    DWORD cameraNearFarAddr;    // GameCamera::GetNearFar
    DWORD settingsGetterAddr;   // returns the global settings object (used by GetNearFar)
    DWORD fogStartStoreAddr;    // fog interpolation: fstp [esi+0x6C] (fog start)
    DWORD fogEndStoreAddr;      // fog interpolation: fstp [esi+0x70] (fog end)
    DWORD terrainLodFactorAddr; // MapRenderer ctor: mov [esi+0x3C], 1.0f (terrain cell culling radius factor)
    DWORD cameraZoomOffset;     // GameCamera: current zoom (read by our GetNearFar)
    DWORD settingsFarFlagOffset;// settings: flag that doubles the far plane (read by our GetNearFar)
};

DWORD WINAPI MainPatchThread(LPVOID param);

class MainPatch {
public:
    static void startupMessage();
    static int calcMaxFramerate(int maxFrameRate = 0, bool vSync = true);

    explicit MainPatch(PatchData& patchData, PatchSettings* settings);
    int run();

private:
    PatchData& patchData;
    PatchSettings* settings;

    float* worldObj;
    float* maxZoom;
    float* zoomStep_p;

    float newZoomValue = 4.0f; // 4 is the default zoom value

    void waitGameLoad();
    long long waitGameInit();

    void patchFileLoad();
    void patchFileStore();
    void patchViewDistance();

    void patchCamera();
    void patchZoomIncrement();

    // TODO: this should be in Lobby.h
    void patchLobbyFilter();

    bool isZoomOverride();
    bool calcZoomValue();

    void doDebug();
    void setCursor();
};
