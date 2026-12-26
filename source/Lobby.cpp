/*
 * Lobby patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */ 

// this is here correctly, DO NOT TOUCH
#include <httplib.h>

#include <sstream>
#include <string>

#include <Helper.h>
#include <Logger.h>
#include <SimpleIni.h>

#include "Config.h"
#include "Lobby.h"


namespace Lobby_Logger {
    Logging::Logger logger("LOBBY");
}
using Lobby_Logger::logger;

DWORD LoggerAddr1 = 0x7538;
DWORD LoggerAddr2 = 0x751E;

DWORD CreateGamePayloadPortHook = 0x60FA;

const int retryCount = 10;
const int retryTimeout = 1000;

LobbySettings* lobbySettings;

LPSTARTUPINFOA si;
PROCESS_INFORMATION bridgeProcessInfo;


HMODULE getMatchmakingAddress() {
    return getModuleAddress("matchmaking.dll");
}

bool checkPortForward(std::string& hostIP, const char* serverIP, int apiPort) {
    std::stringstream url;
    url << "http://" << serverIP << ":" << apiPort;
    logger.debug() << "Connecting to: " << url.str() << std::endl;

    httplib::Client client(url.str());

    logger.info() << "Port forward check: ";
    if (auto res = client.Get("/port/check")) {
        switch (res->status) {
        case 200:
            logger.naked("ok");
            hostIP = std::string(res->body);
            return true;
            break;
        case 900:
            logger.naked("no forward");
            hostIP = std::string(serverIP);
            return false;
            break;
        default:
            logger.naked() << "failed with: " << res->status << std::endl;
            return false;
        }
    }
    else {
        logger.error("Failed to connect to Controller server");
        return false;
    }
}

bool requestControllerPort(unsigned int& port, const char* serverIP, int apiPort) {
    std::stringstream url;
    url << "http://" << serverIP << ":" << apiPort;

    httplib::Client httpClient(url.str());
    if (auto res = httpClient.Get("/port/controller")) {
        if (res->status == 200) {
            port = std::atoi(res->body.c_str());
            logger.debug() << "Using controller port: " << port << std::endl;
            return true;
        }
    }

    logger.error("Failed to request controller port");
    return false;
}

bool requestNetworkBridge(unsigned int& hostPort, const char* serverIP, int apiPort, int localPort) {
    std::stringstream url;
    url << "http://" << serverIP << ":" << apiPort;

    httplib::Client httpClient(url.str());

    // TODO bridge port request should be done against bridge server, not lobby server
    // move port request into bridge.dll

    logger.info() << "Requesting host port - ";
    if (auto res = httpClient.Get("/port/request")) {
        switch (res->status) {
        case 200:
            hostPort = std::atoi(res->body.c_str());
            logger.naked() << "ok (" << hostPort << ")" << std::endl;
            break;
        case 500:
            logger.naked() << "failed with: " << res->body << std::endl;
            return false;
            break;
        default:
            logger.naked() << "failed with: " << res->status << std::endl;
            return false;
        }
    }
    else {
        logger.naked() << "Failed to connect to Controller server";
        return false;
    }

    char exePath[MAX_PATH];
    GetCurrentDirectoryA(MAX_PATH, exePath);
    strcat_s(exePath, "\\bin\\tincat3bridge.dll");
    logger.debug() << "bridge DLL: " << exePath << std::endl;

    HMODULE h = LoadLibraryA(exePath);
    if (!h) {
        logger.error() << "failed to load " << exePath << std::endl;
        return false;
    }

    auto CreateBridge = (int (*)(const char*,int,int,int)) GetProcAddress(h, "CreateBridge");
    if (!CreateBridge) {
        logger.error("failed to load symbol CreateBridge");
        return false;
    }

    int ret = CreateBridge(serverIP, apiPort, hostPort, localPort);
    if (ret > 0) {
        logger.error() << "failed to create bridge connector (" << ret << ")" << std::endl;
        return false;
    }

    return true;
}


std::string hostIP; // public IP of this client

extern "C" {
    unsigned int hostPort = 0;
    DWORD jmpBackAddr;
    DWORD portStrAddr = (DWORD)getMatchmakingAddress() + 0xA7EC;

    void createNetBridge();
}

void createNetBridge() {
    logger.debug("CreateGameServerPayload triggered");

    auto serverIP = lobbySettings->serverAddr.IP;
    auto apiPort = lobbySettings->apiPort;
    auto localPort = lobbySettings->gamePort;

    bool isDirectConnect = checkPortForward(hostIP, serverIP.c_str(), apiPort);
    if (isDirectConnect) {
        logger.debug("direct connect possible");
        hostPort = localPort;
        return;
    }
    else if (lobbySettings->bCreateBridge) {
        if (!requestNetworkBridge(hostPort, serverIP.c_str(), apiPort, localPort)) {
            hostPort = 501; // magic number error code for lobby server
        }
    }
    else {
        logger.error("direct connect not possible and bridge setting disabled");
        logger.error("hosting is not going to work!");
        hostPort = 502; // magic number error code for lobby server
        return;
    }

#if 0
    if (createBridge && !requestNetworkBridge(hostPort, serverIP.c_str(), apiPort)) {
        hostPort = 9999; // misused as error code for the lobby server
    }
#endif
}
__attribute__((naked)) void jumperFunction() {
    asm(
        ".intel_syntax noprefix\n"
        "pushad\n"
        "call _createNetBridge\n"
        "popad\n"
        //"mov edx, [eax + 0x2C]\n"
        "mov edx, [_hostPort]\n"
        "push edx\n"
        "push dword ptr [_portStrAddr]\n"
        "jmp dword ptr [_jmpBackAddr]\n"
        ".att_syntax prefix\n"
    );
}

LobbyPatch::LobbyPatch(PatchSettings* settings) {
    this->settings = settings;
    lobbySettings = this->settings->lobbySettings;
}

int LobbyPatch::run() {
    logger.info("LobbyPatch started");

#if 0
    if (settings->lobbySettings->bTincatDebug) {
        setTincatDebugMode();
    }

    patchLobbyFilter();
#endif

    hookCreateGameServerPayload();
    return 0;
}

void LobbyPatch::setTincatDebugMode() {
    logger.debug("Patching Lobby Debug mode");
    short lobbyDebug = 0x11EB;

    short* lobby1 = (short*)((DWORD)getMatchmakingAddress() + LoggerAddr1);
    short* lobby2 = (short*)((DWORD)getMatchmakingAddress() + LoggerAddr2);

    writeBytes(lobby1, &lobbyDebug, 2);
    writeBytes(lobby2, &lobbyDebug, 2);
}

void LobbyPatch::hookCreateGameServerPayload() {
    logger.debug("Installing hook for ServerPayload");

    DWORD* hookAddr = calcModuleAddress(getMatchmakingAddress(), CreateGamePayloadPortHook);
    functionInjectorReturn(hookAddr, (void*)jumperFunction, jmpBackAddr, 9);
}


int prepareLobby(PatchSettings* settings) {
    Sleep(startupDelay+500);

    while (settings->gameVersion == V_UNKNOWN) {
        logger.info("Version check retrying...");
        Sleep(retryTimeout);
    }

    switch (settings->gameVersion) {
    case V_BASE_GOG:
    case V_BASE_GOLD:
    case V_ADDON_GOLD:
        return LobbyPatch(settings).run();
        break;

    default:
        logger.info("Lobby patch not supported for this version");
        break;
    }

    return 0;
}

DWORD WINAPI LobbyPatchThread(LPVOID param) {
    return prepareLobby(reinterpret_cast<PatchSettings*>(param));
}
