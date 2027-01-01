/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 */
#pragma once

#include <string>

#include <windows.h>

#include <SimpleIni.h>


const int STARTUP_DELAY = 4000; // in ms
const int DEFAULT_GAMEPORT = 5479;

const int VERSION_MAJ = 3;
const int VERSION_MIN = 0;
const int PATCHLEVEL = 11800;


enum GameVersion {
    V_BASE_GOG, // base game GOG (11757)

    V_BASE_NOCD, // base game Retail noCD (11757)
    V_ADDON_NOCD, // addon Retail noCD (11758)

    V_BASE_GOLD, // base game Gold Edition (11757)
    V_ADDON_GOLD, // addon Gold Edition (11758)

    V_UNSUPPORTED,
    V_UNKNOWN
};

struct ServerAddr {
    std::string IP;
    unsigned int Port;
};

struct GameSettings {
    bool bHardwareCursor;
    bool bVSync;
    bool bVulkan;
    bool bDebugMode;
    bool bDebugWindow;
    bool bFileDecryptPatch;
    int fpsLimit;
    int MSAA;
    int Anisotropy;

    GameSettings(CSimpleIniA& ini);
    void writeEngineConfig(char* path);
};

struct CameraData {
    bool bEnabled;
    bool bWideView;
    bool bAdaptiveFog;
    float fFogDistanceScale;
    float fZoomIncrement;
    int customZoom;

    CameraData(CSimpleIniA& ini);
};

struct LobbySettings {
    bool bEnabled;
    bool bTincatDebug;
    bool bCreateBridge;
    //bool bNetworkPatch;
    unsigned int gamePort;
    ServerAddr serverAddr;
    unsigned int apiPort;
    std::string cdKey;

    LobbySettings(CSimpleIniA& ini);
    void writeNetworkConfig(char* path);
};

struct PatchSettings {
    HCURSOR cursor;
    GameVersion gameVersion;
    GameSettings* gameSettings;
    CameraData* cameraData;
    LobbySettings* lobbySettings;

    PatchSettings(GameSettings* eg, CameraData* cd, LobbySettings* ld);
};

GameVersion getGameVersion(char* exePath);
