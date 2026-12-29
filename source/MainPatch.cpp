/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */

#include <algorithm>
#include <chrono>
#include <cstring>
#include <iostream>
#include <sstream>

#include <Logger.h>

#include "MainPatch.h"
#include "MainPatchASM.h"

namespace MainPatch_Logger {
    Logging::Logger logger("MAIN");
}
using MainPatch_Logger::logger;

const int retryCount = 4;
const int retryTimeout = 2000;


/* 
* memory values 
*/

/* DNG Base game (11757) GOG */
PatchData Base_GOG_offsets = {
    .worldObject = {
        0x002BD4E8,
        { 0x4C }
    },
    .maxZoom = {
        0x002BD4E8,
        { 0x4C, 0x1A8 }
    },
    .currZoom = {
        0x002BD4E8,
        { 0x4C, 0x1A4 }
    },
    .zoomIncrAddr = 0x20D00E + 0x2,
    .zoomDecrAddr = 0x20CFE4 + 0x2,
    .fileLoadAddr = 0x193C28,            // 5355568944242C8B442438
    .fileLoadEndAddr = 0x193DE5,         // 8B74243C8B0685C0740F
    .lobbyVersionFilterAddr1 = 0x105539, // 83BD4016000001754683BD5C160000108B8D581600007208
    .lobbyVersionFilterAddr2 = 0x1057BA, // BE010000003BC6754883BD5C160000108B8D5816000072088B8548160000EB06
    .cameraNearFarAddr = 0x20AE10,       // 8B41148B54240489028B4118
    .settingsGetterAddr = 0x76780,
    .fogStartStoreAddr = 0x13CECA,       // D95E6CD9C0
    .fogEndStoreAddr = 0x13CEDD,         // D95E70D84840
    .terrainLodFactorAddr = 0x1406E6,    // C7463C0000803F
    .cameraZoomOffset = 0x20,
    .settingsFarFlagOffset = 0x130,
};

/* DNG Base game (11757) Gold Edition */
PatchData Base_Gold_offsets = {
    .worldObject = {
        0x002B5B48,
        { 0x4C }
    },
    .maxZoom = {
        0x002B5B48,
        { 0x4C, 0x1A8 }
    },
    .currZoom = {
        0x002B5B48,
        { 0x4C, 0x1A4 }
    },
    .zoomIncrAddr = 0x20CCDE + 0x2,
    .zoomDecrAddr = 0x20CCB4 + 0x2,
    .fileLoadAddr = 0x193B78,
    .fileLoadEndAddr = 0x193D35,
    .lobbyVersionFilterAddr1 = 0x105849,
    .lobbyVersionFilterAddr2 = 0x105ACA,
    .cameraNearFarAddr = 0x20AAD0,
    .settingsGetterAddr = 0x76A10,
    .fogStartStoreAddr = 0x13CF2A,
    .fogEndStoreAddr = 0x13CF3D,
    .terrainLodFactorAddr = 0x140726,
    .cameraZoomOffset = 0x20,
    .settingsFarFlagOffset = 0x130,
};

/* DNG Wikinger Addon (11758) Gold Edition */
PatchData Addon_Gold_offsets = {
    .worldObject = {
        0x002C2BA8,
        { 0x4C }
    },
    .maxZoom = {
        0x002C2BA8,
        { 0x4C, 0x1BC }
    },
    .currZoom = {
        0x002C2BA8,
        { 0x4C, 0x1B8 }
    },
    .zoomIncrAddr = 0x2182C8 + 0x2,
    .zoomDecrAddr = 0x21829E + 0x2,
    .fileLoadAddr = 0x19D788,
    .fileLoadEndAddr = 0x19D945,
    .lobbyVersionFilterAddr1 = 0x110179,
    .lobbyVersionFilterAddr2 = 0x1103FA,
    .cameraNearFarAddr = 0x215F70,
    .settingsGetterAddr = 0x7C4E0,
    .fogStartStoreAddr = 0x149C8A,
    .fogEndStoreAddr = 0x149C9D,
    .terrainLodFactorAddr = 0x14C546,
    .cameraZoomOffset = 0x1C,         // addon GameCamera has one field less before the zoom
    .settingsFarFlagOffset = 0x138,
};

#ifdef RETAIL_ADDON
/* DNG Wikinger Addon (11758) */
namespace Addon {
    PatchData offsets = {
        .worldObject = {
            0x002CA528,
            { 0x4C }
        },
        .maxZoom = {
            0x002CA528,
            { 0x4C, 0x1BC }
        },
        .currZoom = {
            0x002CA528,
            { 0x4C, 0x1B8 }
        },
        .zoomIncrAddr = 0x218568 + 0x2,
        .zoomDecrAddr = 0x21853E + 0x2,
        .fileLoadAddr = 0,
        .fileLoadEndAddr = 0,
        .lobbyVersionFilterAddr = 0,
    };
}
#endif

/*###################################*/


/*
 * View distance patch
 *
 * The fog distance is tuned for the vanilla max zoom. Zoomed out further, the fog
 * blocks the view, and everything that depends on it ends too early as well:
 * the camera far plane and the terrain cell culling (fogEnd * x * 1.2).
 *
 * The camera distance is linear in the zoom level (zoom * 0.3 * base), so we scale
 * fog start / end and the far plane by zoom / vanilla max zoom. The fog values are
 * scaled at their source (see FogPatch), which also moves the terrain culling and
 * the distance haze; the far plane is scaled in our GameCamera::GetNearFar.
 */
namespace ViewDistancePatch {
    constexpr float VANILLA_MAX_ZOOM = 4.0f; // GameCamera ctor, [this+0x24]

    float userScale = 1.0f;

    using GetSettingsFn = BYTE* (__cdecl*)();
    GetSettingsFn getSettings = nullptr;
    DWORD zoomOffset = 0x20;     // per game version, set from PatchData
    DWORD farFlagOffset = 0x130; // per game version, set from PatchData

    float calcScale(float zoom) {
        float scale = zoom / VANILLA_MAX_ZOOM;
        if (!(scale > 1.0f)) // also catches NaN
            scale = 1.0f;
        return std::min(scale, 16.0f) * userScale;
    }

    // original: void __thiscall GameCamera::GetNearFar(float* pNear, float* pFar)
    // __fastcall: this in ECX, EDX unused, callee pops the stack args (ret 8)
    // called by the renderer every frame, so it also updates the fog scale
    void __fastcall getNearFar(BYTE* camera, void* /*edx*/, float* pNear, float* pFar) {
        const float zoom = *(float*)(camera + zoomOffset);
        const float scale = calcScale(zoom);
        FogPatch::fogScale = scale;

        *pNear = *(float*)(camera + 0x14);
        *pFar = *(float*)(camera + 0x18) * scale;

        // original behaviour: far plane is doubled if this settings flag is set
        if (getSettings()[farFlagOffset])
            *pFar *= 2.0f;

        static float lastScale = 0.0f;
        if (scale != lastScale) {
            lastScale = scale;
            logger.debug() << "view distance scale: " << scale << " (zoom " << zoom
                << ", far " << *pFar << ")" << std::endl;
        }
    }
}





MainPatch::MainPatch(PatchData& patchData, PatchSettings* settings) : patchData(patchData) {
    this->settings = settings;
    this->zoomStep_p = &settings->cameraData->fZoomIncrement;
}

void MainPatch::startupMessage() {
    std::cout << "Community Patch by zocker_160 - Version: v" << version_maj << "." << version_min << "\n"
        << std::endl;
}

int MainPatch::calcMaxFramerate(int maxFrameRate, bool vSync) {
    // game is limited to 200 fps and causes issues above
    // we need to calculate a forced fps limiter to prevent issues
    int rr = getDesktopRefreshRate();
    int newrr = std::min(maxFrameRate, 200);

    // detection failed if rr = 0
    if (rr == 0)
        return std::max(0, newrr);

    // if user specified fps limit, then we use that
    // unless it is higher than the refresh rate
    if (newrr > 0 && newrr < rr)
        return newrr;

    // anything under 200Hz will get limited to (Hz - 1) fps
    // anything over 200Hz will get limited to (Hz / 2) fps
    if (rr > 200)
        return rr / 2;
    else
        return std::max(vSync ? rr - 1 : rr, 60); // do not go lower than 60fps

}

int MainPatch::run() {
    logger.info("Waiting for application init...");
    waitGameLoad();

    logger.info("MainPatch started");

    if (settings->gameSettings->bFileLoadPatch) {
        patchFileLoad();
    }
    if (settings->gameSettings->bFileStorePatch) {
        patchFileStore();
    }

    // the patched code only runs once the renderer is up, which is much later
    if (settings->cameraData->bAdaptiveFog) {
        patchViewDistance();
    }

    auto time = waitGameInit();
    logger.info() << "Game init in " << time << "ms" << std::endl;

    patchLobbyFilter();

    for (;; Sleep(1000)) {
        worldObj = (float*)tracePointer(&patchData.worldObject);

        patchCamera();

        if (settings->gameSettings->bDebugMode)
            doDebug();

        //setCursor();
    }
}

void MainPatch::setCursor() {
    //auto handle = LoadImageA(hm, MAKEINTRESOURCEA(101), IMAGE_BITMAP, LR_DEFAULTSIZE, LR_DEFAULTSIZE, LR_DEFAULTCOLOR);
    //auto hlol = FindResource(hm, MAKEINTRESOURCE(101), "PNG");
    //auto handle = LoadResource(hm, hlol);
    //auto handle = LoadCursor(hm, MAKEINTRESOURCE(101));

    /*
    ICONINFO fuck;
    fuck.fIcon = false;
    fuck.xHotspot = 0;
    fuck.yHotspot = 0;
    fuck.hbmMask = settings->bitmap;
    fuck.hbmColor = settings->bitmap;

    HCURSOR cursor = CreateIconIndirect(&fuck);
    if (!cursor) {
        logger.debug(" FUCK IconIndirect failed!");
    }
    else {
        logger.debug("SetCursor()");
        SetCursor(cursor);
    }
    */

    logger.debug("SetCursor()");
    SetCursor(settings->cursor);
}

void MainPatch::waitGameLoad() {
    while (true) {
        DWORD wb = *calcAddress(patchData.worldObject.base_address);
        //std::cout << wb << std::endl;

        if (wb == 0) {
            return;
        }

        Sleep(1);
    }
}

long long MainPatch::waitGameInit() {
    auto t0 = std::chrono::steady_clock::now();

    while (true) {
        void* worldBase = (void*)*calcAddress(patchData.worldObject.base_address);
        //std::cout << "worldBase " << worldBase << std::endl;

        if (isMemoryReadable(worldBase)) {
            auto t1 = std::chrono::steady_clock::now();
            return std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
        } else {
            Sleep(1);
        }
    }
}

void MainPatch::patchCamera() {
    if (*worldObj == 0 || !settings->cameraData->bEnabled)
        return;

    maxZoom = (float*)tracePointer(&patchData.maxZoom);

    if (calcZoomValue() && *maxZoom != newZoomValue) {
        if (settings->cameraData->bWideView)
            logger.debug("WideView enabled");
        else
            logger.debug("WideView disabled");

        *maxZoom = newZoomValue;
        logger.debug() << "New MaxZoom: " << newZoomValue;
        if (isZoomOverride())
            logger.naked() << " (override)";
        logger.naked() << std::endl;

        patchZoomIncrement();
    }
}

void MainPatch::patchZoomIncrement() {
    float** incr = (float**)calcAddress(patchData.zoomIncrAddr);
    logger.debug() << "Incr: " << *zoomStep_p << " " << **incr << std::endl;

    writeBytes(calcAddress(patchData.zoomIncrAddr), &zoomStep_p, 4);
    writeBytes(calcAddress(patchData.zoomDecrAddr), &zoomStep_p, 4);

    logger.debug("Zoom increment set");
}

bool MainPatch::calcZoomValue() {
    if (isZoomOverride()) {
        newZoomValue = (float)settings->cameraData->customZoom;
        return true;
    }

    /* maxZoomValue will be set depending on the aspect ratio of the screen */
    float aspr = getAspectRatio();

    if (aspr <= 0.0f || aspr > 20.0f) {
        logger.error() << "ASPR is ridiculous (" << aspr << ")" << std::endl;
        return false;
    }

    if (settings->cameraData->bWideView) {
        if (aspr < 1.5f)
            newZoomValue = 5.0f;
        else if (aspr < 1.9f)
            newZoomValue = 6.0f;
        else if (aspr < 2.2f)
            newZoomValue = 7.0f;
        else if (aspr < 2.5f)
            newZoomValue = 8.0f;
        else if (aspr >= 2.5f)
            newZoomValue = 9.0f;
        else
            return false;

        return true;
    }

    if (aspr < 1.5f)
        newZoomValue = 4.0f;
    else if (aspr < 1.9f)
        newZoomValue = 5.0f;
    else if (aspr < 2.2f)
        newZoomValue = 6.0f;
    else if (aspr < 2.5f)
        newZoomValue = 7.0f;
    else if (aspr < 3.2f)
        newZoomValue = 8.0f;
    else if (aspr >= 3.2f)
        newZoomValue = 9.0f;
    else
        return false;

    return true;
}

void MainPatch::patchLobbyFilter() {
    if (patchData.lobbyVersionFilterAddr1 == 0)
        return;

    logger.debug("patching lobby version filter");

#if 0
    short jne = 0x1E75;
    short* filter = (short*)calcAddress(patchData.lobbyVersionFilterAddr);
    writeBytes(filter, &jne, 2);
#else
    char zero = 0x00;
    char* filter1 = (char*)calcAddress(patchData.lobbyVersionFilterAddr1);
    char* filter2 = (char*)calcAddress(patchData.lobbyVersionFilterAddr2);
    writeBytes(filter1, &zero, 1);
    writeBytes(filter2, &zero, 1);
#endif
}

void MainPatch::doDebug() {
    if (isKeyPressed(VK_F3)) {
        int t_hor, t_ver;
        getDesktopResolution2(t_hor, t_ver);
        std::stringstream ss;
        ss << "xRes: " << t_hor << " yRes: " << t_ver;
        ss << " ASPR: " << calcAspectRatio(t_hor, t_ver);
        ss << " MaxZoomValue: " << newZoomValue;
        logger.debug() << ss.str() << std::endl;
        //MessageBoxA(NULL, (LPCSTR)ss.str().c_str(), "ZoomPatch by zocker_160", MB_OK);
    }
    if (isKeyPressed(VK_F4)) {
        int h, v;
        getDesktopResolution(h, v);
        std::stringstream ss;
        ss << "xRes: " << h << " yRes: " << v;
        ss << " ASPR: " << calcAspectRatio(h, v);
        ss << " MaxZoomValue: " << newZoomValue;
        logger.debug() << ss.str() << std::endl;
    }
    if (isKeyPressed(VK_F6)) {
        if (*worldObj != 0) {
            //*(float*)(tracePointer(&CurrZoomPTR)) += 1.0f;
            logger.debug() << "maxZoom: " << *(float*)(tracePointer(&patchData.maxZoom)) << std::endl;
        }
    }
    if (isKeyPressed(VK_F7)) {
        logger.debug() << "currZoom: " << *(float*)(tracePointer(&patchData.currZoom)) << std::endl;
    }
    if (isKeyPressed(VK_F8)) {
        logger.debug() << "World address: " << worldObj << " World value: " << *worldObj << std::endl;
    }
}

bool MainPatch::isZoomOverride() {
    return settings->cameraData->customZoom > 0;
}

void MainPatch::patchFileLoad() {
    DWORD* fileloadFktAddr = calcAddress(patchData.fileLoadAddr);

#if 0
    int time = 0;
    while (*fileloadFktAddr == 0) {
        Sleep(1);
        time += 1;
    }
    logger.info() << "Function might be loaded; took:" << time << "ms" << std::endl;
#endif

    DecryptPatch::injectFileLoad(fileloadFktAddr);
}

void MainPatch::patchFileStore() {
    DWORD* fileloadFktEndAddr = calcAddress(patchData.fileLoadEndAddr);
    DecryptPatch::injectFileStore(fileloadFktEndAddr);
}

void MainPatch::patchViewDistance() {
    if (patchData.cameraNearFarAddr == 0 || patchData.settingsGetterAddr == 0
        || patchData.fogStartStoreAddr == 0 || patchData.fogEndStoreAddr == 0
        || patchData.cameraZoomOffset == 0 || patchData.settingsFarFlagOffset == 0) {
        logger.warn("adaptive fog is not available for this game version");
        return;
    }

    BYTE* nearFar = (BYTE*)calcAddress(patchData.cameraNearFarAddr);

    // make sure we are about to replace the function we expect
    const BYTE expected[] = { 0x8B, 0x41, 0x14, 0x8B, 0x54, 0x24, 0x04, 0x89, 0x02, 0x8B, 0x41, 0x18 };
    if (memcmp(nearFar, expected, sizeof(expected)) != 0) {
        logger.error("adaptive fog: unexpected code at GameCamera::GetNearFar, skipping");
        return;
    }

    ViewDistancePatch::userScale = std::clamp(settings->cameraData->fFogDistanceScale, 0.1f, 10.0f);
    ViewDistancePatch::getSettings = (ViewDistancePatch::GetSettingsFn)calcAddress(patchData.settingsGetterAddr);
    ViewDistancePatch::zoomOffset = patchData.cameraZoomOffset;
    ViewDistancePatch::farFlagOffset = patchData.settingsFarFlagOffset;

    // fog first: without it a larger far plane alone would be pointless
    if (!FogPatch::injectFogScale((BYTE*)calcAddress(patchData.fogStartStoreAddr),
                                  (BYTE*)calcAddress(patchData.fogEndStoreAddr))) {
        return;
    }

    // replace the whole function with a JMP to ours, written in a single call
    BYTE jmp[5] = { 0xE9 };
    DWORD rel = (DWORD)&ViewDistancePatch::getNearFar - (DWORD)nearFar - 5;
    memcpy(jmp + 1, &rel, sizeof(rel));
    writeBytes(nearFar, jmp, sizeof(jmp));

    logger.info() << "adaptive fog installed (scale x" << ViewDistancePatch::userScale << ")" << std::endl;

    // The terrain renderer additionally culls cells outside a radius of
    // lodDistance * factor. The factor is a 1.0f immediate in the MapRenderer ctor
    // and is only read on map load, so set it for the largest possible zoom.
    if (patchData.terrainLodFactorAddr == 0)
        return;

    BYTE* lodTarget = (BYTE*)calcAddress(patchData.terrainLodFactorAddr);
    const BYTE lodExpected[] = { 0xC7, 0x46, 0x3C, 0x00, 0x00, 0x80, 0x3F };
    if (memcmp(lodTarget, lodExpected, sizeof(lodExpected)) != 0) {
        logger.error("adaptive fog: unexpected code in MapRenderer ctor, skipping terrain radius");
        return;
    }

    float maxZoom = std::max(9.0f, (float)settings->cameraData->customZoom);
    float lodFactor = ViewDistancePatch::calcScale(maxZoom);
    writeBytes(lodTarget + 3, &lodFactor, sizeof(lodFactor));
    logger.debug() << "terrain radius factor: " << lodFactor << std::endl;
}

static int prepareMain(PatchSettings* settings) {
    /* check if gameVersion is supported */
    switch (settings->gameVersion) {
    case V_BASE_GOG:
        logger.info("Found DNG GOG version");
        return MainPatch(Base_GOG_offsets, settings).run();
        break;

    case V_BASE_GOLD:
        logger.info("Found DNG Gold Edition");
        return MainPatch(Base_Gold_offsets, settings).run();
        break;
    case V_ADDON_GOLD:
        logger.info("Found Wikinger Gold Edition");
        return MainPatch(Addon_Gold_offsets, settings).run();
        break;

#ifdef RETAIL_ADDON
    case V_ADDON_NOCD:
        logger.info("Found Wikinger Retail noCD version");
        return MainPatch(Addon::patchData, settings).run();
        break;
#endif

    default:
        logger.error() << "This game version is not supported! \n"
            << "Supported game versions are: \n"
            << "- GOG (11757) \n"
            << "- DNG Gold Edition (11757) \n"
            << "- Wikings Addon Gold Edition (11758)"
            << std::endl;
        //MessageBoxA(NULL, "This game version is not supported!", "Widescreen Fix ERROR", MB_OK);
        break;
    }

    return 0;
}

DWORD WINAPI MainPatchThread(LPVOID param) {
    return prepareMain(reinterpret_cast<PatchSettings*>(param));
}
