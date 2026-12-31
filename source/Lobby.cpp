/*
 * Lobby patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */ 

// this is here correctly, DO NOT TOUCH
#include <httplib.h>

#include <cctype>
#include <cstdio>
#include <cstring>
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


/*
 * CD key patch
 *
 * On login the game reads the CD key from HKLM\SOFTWARE\Ubisoft\Funatics\S2TNG "Key"
 * and MatchMaker::Login / CreateAccount check it locally with CheckCDKey before anything
 * is sent to the server. On a failed check the MatchMaker raises error 13 "!Unknown CD key".
 * A fresh install has no key in the registry, so login always failed.
 *
 * We replace the CheckCDKey call in both functions: a valid registry key is kept as is,
 * otherwise the key from the config is validated by the game and written into the MatchMaker.
 * If that is missing or invalid too, the text of error 13 is replaced with a hint to the config.
 */
struct CdKeyOffsets {
    DWORD checkCdKey;       // bool __cdecl CheckCDKey(const char* key, int product)
    DWORD loginCall;        // MatchMaker::Login: call CheckCDKey
    DWORD createAccountCall;// MatchMaker::CreateAccount: call CheckCDKey
    DWORD stringAssign;     // std::string::assign(const char*, size_t), __thiscall
    DWORD unknownKeyText;   // global std::string "!Unknown CD key", text of MatchMaker error 13
};

const CdKeyOffsets cdKeyOffsets_Base_GOG   = { 0x29D30, 0x14832, 0x14B02, 0x3850, 0x2B8C2C };
const CdKeyOffsets cdKeyOffsets_Base_Gold  = { 0x29DA0, 0x14802, 0x14AD2, 0x3840, 0x2B38F4 };
const CdKeyOffsets cdKeyOffsets_Addon_Gold = { 0x2A220, 0x14F42, 0x15212, 0x3860, 0x2C094C };

const DWORD matchMakerCdKeyOffset = 0xF8; // std::string in NComm::MatchMaker

const char* cdKeyMissingText = "No CD key found! Please put your CD key into d3d9.ini.";
const char* cdKeyInvalidText = "The CD key in d3d9.ini is not valid!";

namespace CdKeyPatch {
    using CheckCdKeyFn = bool (__cdecl*)(const char* key, int product);
    using StringAssignFn = void* (__attribute__((thiscall))*)(void* self, const char* str, size_t len);

    CheckCdKeyFn gameCheckCdKey = nullptr;
    StringAssignFn gameStringAssign = nullptr;
    void* unknownKeyText = nullptr;
    std::string configKey; // normalized

    // The game wants the 16 key characters without dashes, but the key is usually
    // written as "SE2-XXXX-XXXX-XXXX-XXXX": drop separators and the product prefix.
    std::string normalizeKey(const std::string& key) {
        std::string res;
        for (char c : key) {
            if (std::isalnum((unsigned char)c))
                res += (char)std::toupper((unsigned char)c);
        }
        if (res.size() > 16)
            res = res.substr(res.size() - 16);
        return res;
    }

    void setErrorText(const char* text) {
        gameStringAssign(unknownKeyText, text, strlen(text));
    }
}

extern "C" {
    bool __cdecl checkCdKey(const char* key, BYTE* matchMaker);
}

// replaces CheckCDKey(key, product) in MatchMaker::Login / CreateAccount
bool checkCdKey(const char* key, BYTE* matchMaker) {
    using namespace CdKeyPatch;

    if (key && key[0] != '\0' && gameCheckCdKey(key, 0)) {
        logger.debug("using the CD key from the registry");
        return true;
    }

    if (configKey.empty()) {
        logger.error("No CD key found! Put your CD key into d3d9.ini: [Lobby] CD-Key");
        setErrorText(cdKeyMissingText);
        return false;
    }
    if (!gameCheckCdKey(configKey.c_str(), 0)) {
        logger.error("The CD key in d3d9.ini ([Lobby] CD-Key) is not valid!");
        setErrorText(cdKeyInvalidText);
        return false;
    }

    // the callers read the key from the MatchMaker again after the check
    gameStringAssign(matchMaker + matchMakerCdKeyOffset, configKey.c_str(), configKey.size());
    logger.info("using the CD key from the config");
    return true;
}

// called instead of CheckCDKey, ESI is the MatchMaker in both callers
__attribute__((naked)) void checkCdKeyJumper() {
    asm(
        ".intel_syntax noprefix\n"
        "push esi\n"
        "push dword ptr [esp + 8]\n" // key
        "call _checkCdKey\n"
        "add esp, 8\n"
        "ret\n"
        ".att_syntax prefix\n"
    );
}

// expects "push ebx; push eax; call CheckCDKey; add esp, 8; test al, al"
static bool isCdKeyCall(BYTE* call, DWORD checkCdKey) {
    const BYTE before[] = { 0x53, 0x50 };
    const BYTE after[] = { 0x83, 0xC4, 0x08, 0x84, 0xC0 };
    DWORD target = (DWORD)call + 5 + *(int*)(call + 1);

    return memcmp(call - sizeof(before), before, sizeof(before)) == 0 && call[0] == 0xE8
        && target == checkCdKey && memcmp(call + 5, after, sizeof(after)) == 0;
}

// only the 4 byte call target changes
static void redirectCdKeyCall(BYTE* call) {
    DWORD rel = (DWORD)&checkCdKeyJumper - (DWORD)call - 5;
    writeBytes(call + 1, &rel, sizeof(rel));
}

void LobbyPatch::patchCdKey() {
    const CdKeyOffsets* offsets;
    switch (settings->gameVersion) {
    case V_BASE_GOG:   offsets = &cdKeyOffsets_Base_GOG; break;
    case V_BASE_GOLD:  offsets = &cdKeyOffsets_Base_Gold; break;
    case V_ADDON_GOLD: offsets = &cdKeyOffsets_Addon_Gold; break;
    default:
        logger.warn("CD key patch not available for this game version");
        return;
    }

    CdKeyPatch::configKey = CdKeyPatch::normalizeKey(lobbySettings->cdKey);
    CdKeyPatch::gameCheckCdKey = (CdKeyPatch::CheckCdKeyFn)calcAddress(offsets->checkCdKey);
    CdKeyPatch::gameStringAssign = (CdKeyPatch::StringAssignFn)calcAddress(offsets->stringAssign);
    CdKeyPatch::unknownKeyText = calcAddress(offsets->unknownKeyText);

    DWORD checkCdKey = (DWORD)CdKeyPatch::gameCheckCdKey;
    BYTE* loginCall = (BYTE*)calcAddress(offsets->loginCall);
    BYTE* createAccountCall = (BYTE*)calcAddress(offsets->createAccountCall);
    if (!isCdKeyCall(loginCall, checkCdKey) || !isCdKeyCall(createAccountCall, checkCdKey)) {
        logger.error("CD key patch: unexpected code in MatchMaker, skipping");
        return;
    }
    redirectCdKeyCall(loginCall);
    redirectCdKeyCall(createAccountCall);

    logger.info() << "CD key patch installed (config key: "
        << (CdKeyPatch::configKey.empty() ? "not set" : "set") << ")" << std::endl;
}


/*
 * Lobby version filter
 *
 * A created game carries its version in the map name: "<map>\v<lang>_<patchlevel>", the
 * patchlevel is a global in the exe (11757 base game, 11758 addon). The game list filter
 * ("Show/hide all other versions", active by default) only shows games whose version equals
 * a reference string in the filter panel, but the game never sets that string, it stays empty.
 * As every game has a version, all of them ended up under "other versions", no matter what
 * the lobby server sends.
 *
 * Both filter functions now compare against our own patchlevel instead of the empty string.
 */
struct VersionFilterOffsets {
    DWORD patchLevel;       // int, the version the game writes into the games it creates
    DWORD versionCompare1;  // game list filters: load the reference string (ptr to EAX, size to ECX)
    DWORD versionCompare2;
};

const VersionFilterOffsets versionFilterOffsets_Base_GOG   = { 0x2B3AC0, 0x10553C, 0x1057C2 };
const VersionFilterOffsets versionFilterOffsets_Base_Gold  = { 0x2B2E68, 0x10584C, 0x105AD2 };
const VersionFilterOffsets versionFilterOffsets_Addon_Gold = { 0x2BFEA8, 0x11017C, 0x110402 };

namespace VersionFilterPatch {
    char gameVersion[16];

    // cmp [ebp+cap], 0x10; mov ecx, [ebp+size]; jb +8; mov eax, [ebp+buf]; jmp +6; lea eax, [ebp+buf]
    const BYTE pattern[] = {
        0x83, 0xBD, 0x00, 0x00, 0x00, 0x00, 0x10,
        0x8B, 0x8D, 0x00, 0x00, 0x00, 0x00,
        0x72, 0x08,
        0x8B, 0x85, 0x00, 0x00, 0x00, 0x00,
        0xEB, 0x06,
        0x8D, 0x85, 0x00, 0x00, 0x00, 0x00,
    };
    // the member offsets differ between base game and addon
    const BYTE mask[] = {
        1, 1, 0, 0, 1, 1, 1,
        1, 1, 0, 0, 1, 1,
        1, 1,
        1, 1, 0, 0, 1, 1,
        1, 1,
        1, 1, 0, 0, 1, 1,
    };

    bool isVersionCompare(const BYTE* code) {
        for (size_t i = 0; i < sizeof(pattern); i++) {
            if (mask[i] && code[i] != pattern[i])
                return false;
        }
        return true;
    }

    // mov ecx, strlen(gameVersion); mov eax, gameVersion; jmp to the end of the block
    void redirect(BYTE* code) {
        BYTE buf[sizeof(pattern)];
        memset(buf, 0x90, sizeof(buf));

        DWORD len = (DWORD)strlen(gameVersion);
        DWORD str = (DWORD)gameVersion;
        buf[0] = 0xB9;
        memcpy(buf + 1, &len, sizeof(len));
        buf[5] = 0xB8;
        memcpy(buf + 6, &str, sizeof(str));
        buf[10] = 0xEB;
        buf[11] = (BYTE)(sizeof(buf) - 12);

        writeBytes(code, buf, sizeof(buf));
    }
}

void LobbyPatch::patchVersionFilter() {
    const VersionFilterOffsets* offsets;
    switch (settings->gameVersion) {
    case V_BASE_GOG:   offsets = &versionFilterOffsets_Base_GOG; break;
    case V_BASE_GOLD:  offsets = &versionFilterOffsets_Base_Gold; break;
    case V_ADDON_GOLD: offsets = &versionFilterOffsets_Addon_Gold; break;
    default:
        logger.warn("lobby version filter patch not available for this game version");
        return;
    }

    BYTE* compare1 = (BYTE*)calcAddress(offsets->versionCompare1);
    BYTE* compare2 = (BYTE*)calcAddress(offsets->versionCompare2);
    if (!VersionFilterPatch::isVersionCompare(compare1) || !VersionFilterPatch::isVersionCompare(compare2)) {
        logger.error("lobby version filter: unexpected code in game list filter, skipping");
        return;
    }

    int patchLevel = *(int*)calcAddress(offsets->patchLevel);
    snprintf(VersionFilterPatch::gameVersion, sizeof(VersionFilterPatch::gameVersion), "%d", patchLevel);

    VersionFilterPatch::redirect(compare1);
    VersionFilterPatch::redirect(compare2);

    logger.info() << "lobby version filter installed (version " << VersionFilterPatch::gameVersion << ")" << std::endl;
}


/*
 * Server messages in the lobby chat
 *
 * The lobby server sends its own messages as chat with sender id 0 (user ids start at 1).
 * The chat callback looks up the sender's name and, as there is no user 0, builds the line as
 * "Unknown (0) : <text>". For sender 0 we now drop that prefix and show only the text.
 */
struct ServerChatOffsets {
    DWORD unknownSender;    // OnChatMessage, sender not found: push ") : "; push edi (sender id); ...
};

const ServerChatOffsets serverChatOffsets_Base_GOG   = { 0xC8AF6 };
const ServerChatOffsets serverChatOffsets_Base_Gold  = { 0xC8E56 };
const ServerChatOffsets serverChatOffsets_Addon_Gold = { 0xD2C16 };

// from unknownSender to the "push eax" that appends the second string to the line
const DWORD serverChatAppendOffset = 0x1F;

extern "C" {
    DWORD serverChatSuffix;   // the game's ") : " string
    DWORD serverChatReturn;   // unknownSender + 5
    DWORD serverChatAppend;   // unknownSender + serverChatAppendOffset
    char serverChatPrefix[] = "[SERVER] ";
}

// EDI: sender id, [esp+0x34]: the ostringstream for the line, the text is already pushed
__attribute__((naked)) void serverChatJumper() {
    asm(
        ".intel_syntax noprefix\n"
        "test edi, edi\n"
        "jz serverChatJumper_server\n"
        "push dword ptr [_serverChatSuffix]\n" // original instruction
        "jmp dword ptr [_serverChatReturn]\n"
        "serverChatJumper_server:\n"
        "lea eax, [esp + 0x34]\n"              // EAX: the stream, as after "<< name"
        "push offset _serverChatPrefix\n"      // instead of " : "
        "jmp dword ptr [_serverChatAppend]\n"  // stream << prefix << text
        ".att_syntax prefix\n"
    );
}

// push imm32; push edi; lea eax, [esp+0x3c]; push imm32; push eax; call; add esp, 8; mov ecx, eax; call; push eax
static bool isUnknownSender(const BYTE* code) {
    const BYTE pattern[] = {
        0x68, 0, 0, 0, 0, 0x57, 0x8D, 0x44, 0x24, 0x3C, 0x68, 0, 0, 0, 0, 0x50,
        0xE8, 0, 0, 0, 0, 0x83, 0xC4, 0x08, 0x8B, 0xC8, 0xE8, 0, 0, 0, 0, 0x50,
    };
    const BYTE mask[] = {
        1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1,
        1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1,
    };
    static_assert(sizeof(pattern) == serverChatAppendOffset + 1, "pattern must end at the append");

    for (size_t i = 0; i < sizeof(pattern); i++) {
        if (mask[i] && code[i] != pattern[i])
            return false;
    }
    return true;
}

void LobbyPatch::patchServerChat() {
    const ServerChatOffsets* offsets;
    switch (settings->gameVersion) {
    case V_BASE_GOG:   offsets = &serverChatOffsets_Base_GOG; break;
    case V_BASE_GOLD:  offsets = &serverChatOffsets_Base_Gold; break;
    case V_ADDON_GOLD: offsets = &serverChatOffsets_Addon_Gold; break;
    default:
        logger.warn("server chat patch not available for this game version");
        return;
    }

    BYTE* unknownSender = (BYTE*)calcAddress(offsets->unknownSender);
    if (!isUnknownSender(unknownSender)) {
        logger.error("server chat patch: unexpected code in chat callback, skipping");
        return;
    }

    serverChatSuffix = *(DWORD*)(unknownSender + 1);
    serverChatReturn = (DWORD)unknownSender + 5;
    serverChatAppend = (DWORD)unknownSender + serverChatAppendOffset;

    // replaces the 5 byte "push ') : '"
    BYTE jmp[5] = { 0xE9 };
    DWORD rel = (DWORD)&serverChatJumper - (DWORD)unknownSender - 5;
    memcpy(jmp + 1, &rel, sizeof(rel));
    writeBytes(unknownSender, jmp, sizeof(jmp));

    logger.info("server chat patch installed");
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
#endif

    patchCdKey();
    patchVersionFilter();
    patchServerChat();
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
    Sleep(STARTUP_DELAY+500);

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
