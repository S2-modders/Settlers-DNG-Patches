/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 *
 */

#include <algorithm>
#include <chrono>
#include <cstring>
#include <string>
#include <vector>

#include <windows.h>

#include <Logger.h>
#include <Helper.h>

#include "FileDecrypt.h"

namespace FileDecrypt_Logger {
    Logging::Logger logger("DECRYPT");
}
using FileDecrypt_Logger::logger;


/*
 * Game file encryption
 *
 * Every file the game loads goes through NBase::gDecryptData(name, &buffer, &size).
 * An encrypted file starts with a 20 byte header, followed by the encrypted and compressed data:
 *   +0x00 magic 0x06091812
 *   +0x04 FCC "rc00"
 *   +0x08 CRC-32 of the decrypted data
 *   +0x0C CRC-32 of the key
 *   +0x10 size of the decrypted data
 * The key is derived from the lowercase file name without the path (.sav / .s2m use a fixed key).
 * Unencrypted files fail the FCC check and the game crashes on purpose.
 *
 * The patch:
 * - gDecryptData returns unencrypted files untouched
 * - on the first call of gDecryptData (the game CRT is up by then), all encrypted files in data/
 *   are decrypted with the game's own functions and replaced on disk
 * - the multiplayer data checksum (data\scripts\*.lua, data\settings\*.xml) used the stored CRC
 *   for encrypted files but "file length ^ first 4 bytes" for others, so players with decrypted
 *   files were kicked with "CHECKSUM MISMATCH". It now uses the CRC-32 of the content for
 *   unencrypted files, which is exactly the stored CRC of the encrypted version.
 */

struct FileDecryptOffsets {
    DWORD decryptData;  // void __cdecl NBase::gDecryptData(const std::string& name, char** buffer, int* size)
    DWORD checksumRaw;  // data checksum, file is not encrypted: cmp eax, 4; jl ...; lea ecx, [esp+0x54]; call GetSize
};

const FileDecryptOffsets fileDecryptOffsets_Base_GOG   = { 0x193C20, 0x2F267B }; // checksum is in the SETTLERS section
const FileDecryptOffsets fileDecryptOffsets_Base_Gold  = { 0x193B70, 0x04B860 };
const FileDecryptOffsets fileDecryptOffsets_Addon_Gold = { 0x19D780, 0x04C2AF };

// calls inside gDecryptData, the same in all versions
const DWORD callKeyInit = 0x1A;
const DWORD callKeyFromName = 0x87;
const DWORD callDecrypt = 0x104;
const DWORD callFree = 0x1D0;

// from checksumRaw to the code after both checksum branches (close the file)
const DWORD checksumContinueOffset = 0x33;

const DWORD encryptedFCC = 0x30306372; // "rc00"
const int keySize = 16;

#pragma pack(push, 1)
struct EncryptedHeader {
    DWORD magic;
    DWORD fcc;
    DWORD dataCrc;
    DWORD keyCrc;
    DWORD dataSize;
};
#pragma pack(pop)
static_assert(sizeof(EncryptedHeader) == 0x14, "header size");

// MSVC 2005 std::string
struct GameString {
    void* proxy;
    union {
        char buf[16];
        char* ptr;
    };
    size_t size;
    size_t capacity;

    const char* c_str() const {
        return capacity >= 16 ? ptr : buf;
    }
};

namespace FileDecryptPatch {

    using KeyInitFn = void* (__attribute__((thiscall))*)(BYTE* key);
    using KeyFromNameFn = bool (__cdecl*)(const char* name, BYTE* key);
    using DecryptFn = bool (__cdecl*)(const BYTE* data, int size, const BYTE* key, BYTE** out, int* outSize);
    using FreeFn = void (__cdecl*)(void* ptr);

    KeyInitFn gameKeyInit = nullptr;
    KeyFromNameFn gameKeyFromName = nullptr;
    DecryptFn gameDecrypt = nullptr;
    FreeFn gameFree = nullptr;

    std::string dataDir;
    std::vector<std::string> encryptedFiles; // filled by the scan thread
    HANDLE scanThread = nullptr;
    volatile LONG decryptState = 0; // 0: not started, 1: running, 2: done

    const char* tmpSuffix = ".fdp-tmp";

    /* CRC-32 (zlib), the game uses the same */
    DWORD crcTable[256];

    void initCrc() {
        for (DWORD i = 0; i < 256; i++) {
            DWORD c = i;
            for (int k = 0; k < 8; k++)
                c = (c & 1) ? 0xEDB88320 ^ (c >> 1) : c >> 1;
            crcTable[i] = c;
        }
    }

    DWORD crc32(const BYTE* data, size_t len) {
        DWORD c = 0xFFFFFFFF;
        for (size_t i = 0; i < len; i++)
            c = crcTable[(c ^ data[i]) & 0xFF] ^ (c >> 8);
        return c ^ 0xFFFFFFFF;
    }

    bool isEncrypted(const BYTE* data, size_t size) {
        return data && size >= sizeof(EncryptedHeader) && ((const EncryptedHeader*)data)->fcc == encryptedFCC;
    }

    bool readFile(const std::string& path, std::vector<BYTE>& data) {
        HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;

        DWORD size = GetFileSize(h, nullptr);
        DWORD read = 0;
        bool ok = size != INVALID_FILE_SIZE;
        if (ok) {
            data.resize(size);
            ok = size == 0 || (ReadFile(h, data.data(), size, &read, nullptr) && read == size);
        }
        CloseHandle(h);
        return ok;
    }

    // writes a temporary file and swaps it in, so the file is never half written
    bool replaceFile(const std::string& path, const BYTE* data, DWORD size) {
        std::string tmp = path + tmpSuffix;

        HANDLE h = CreateFileA(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;

        DWORD written = 0;
        bool ok = size == 0 || (WriteFile(h, data, size, &written, nullptr) && written == size);
        CloseHandle(h);

        if (ok) {
            // files installed from CD can be read-only
            DWORD attr = GetFileAttributesA(path.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY))
                SetFileAttributesA(path.c_str(), attr & ~FILE_ATTRIBUTE_READONLY);

            ok = MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        }
        if (!ok)
            DeleteFileA(tmp.c_str());

        return ok;
    }

    bool decryptFile(const std::string& path) {
        std::vector<BYTE> data;
        if (!readFile(path, data)) {
            logger.error() << "can't read " << path << std::endl;
            return false;
        }
        if (!isEncrypted(data.data(), data.size()))
            return true; // changed since the scan

        EncryptedHeader header = *(EncryptedHeader*)data.data();

        BYTE key[keySize];
        gameKeyInit(key);
        gameKeyFromName(path.c_str(), key);

        if (crc32(key, sizeof(key)) != header.keyCrc) {
            logger.error() << "wrong key for " << path << std::endl;
            return false;
        }

        // decrypts in place, the result is allocated by the game
        BYTE* out = nullptr;
        int outSize = 0;
        bool ok = gameDecrypt(data.data() + sizeof(header), (int)(data.size() - sizeof(header)), key, &out, &outSize);

        if (!ok || outSize < 0 || (DWORD)outSize != header.dataSize || (outSize > 0 && !out)
            || crc32(out, outSize) != header.dataCrc) {
            logger.error() << "decryption failed for " << path << std::endl;
            ok = false;
        }
        else if (!replaceFile(path, out, outSize)) {
            logger.error() << "can't replace " << path << " (error " << GetLastError() << ")" << std::endl;
            ok = false;
        }

        if (out)
            gameFree(out);

        return ok;
    }

    /* Scan: only Win32, runs in its own thread from the start */

    bool hasEncryptedHeader(const std::string& path) {
        HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;

        EncryptedHeader header = {};
        DWORD read = 0;
        bool res = ReadFile(h, &header, sizeof(header), &read, nullptr)
            && isEncrypted((BYTE*)&header, read);
        CloseHandle(h);
        return res;
    }

    void scanDir(const std::string& dir) {
        WIN32_FIND_DATAA fd;
        HANDLE find = FindFirstFileA((dir + "\\*").c_str(), &fd);
        if (find == INVALID_HANDLE_VALUE)
            return;

        size_t tmpLen = strlen(tmpSuffix);
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0)
                continue;

            std::string path = dir + "\\" + fd.cFileName;

            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                    scanDir(path);
                continue;
            }

            // left over from an interrupted run
            if (path.size() > tmpLen && path.compare(path.size() - tmpLen, tmpLen, tmpSuffix) == 0) {
                DeleteFileA(path.c_str());
                continue;
            }

            if ((fd.nFileSizeHigh == 0 && fd.nFileSizeLow < sizeof(EncryptedHeader)))
                continue;

            if (hasEncryptedHeader(path))
                encryptedFiles.push_back(path);

        } while (FindNextFileA(find, &fd));

        FindClose(find);
    }

    DWORD WINAPI scanThreadProc(LPVOID) {
        auto start = std::chrono::steady_clock::now();
        scanDir(dataDir);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

        logger.info() << "found " << encryptedFiles.size() << " encrypted files in " << dataDir
            << " (" << ms << "ms)" << std::endl;
        return 0;
    }
}


/*
 * Splash screen with a progress bar, runs in its own thread
 */
namespace Splash {
    const char* className = "S2DNGPatchDecryptSplash";
    const int width = 460;
    const int height = 130;

    volatile LONG done = 0;
    volatile LONG total = 0;

    HWND hwnd = nullptr;
    HANDLE thread = nullptr;
    HANDLE readyEvent = nullptr;
    HFONT titleFont = nullptr;
    HFONT textFont = nullptr;

    void paint(HDC dc) {
        RECT rc = { 0, 0, width, height };

        HBRUSH bg = CreateSolidBrush(RGB(30, 26, 20));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);

        HBRUSH frame = CreateSolidBrush(RGB(150, 120, 60));
        FrameRect(dc, &rc, frame);

        SetBkMode(dc, TRANSPARENT);

        SelectObject(dc, titleFont);
        SetTextColor(dc, RGB(230, 200, 120));
        RECT title = { 20, 14, width - 20, 40 };
        DrawTextA(dc, "Settlers DNG Community Patch", -1, &title, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

        SelectObject(dc, textFont);
        SetTextColor(dc, RGB(220, 220, 220));
        RECT text = { 20, 44, width - 20, 64 };
        DrawTextA(dc, "Decrypting game files, this happens only once...", -1, &text, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

        LONG d = done, t = total;
        RECT bar = { 20, 74, width - 20, 94 };
        FrameRect(dc, &bar, frame);
        DeleteObject(frame);

        if (t > 0) {
            RECT fill = bar;
            InflateRect(&fill, -2, -2);
            fill.right = fill.left + (LONG)((long long)(fill.right - fill.left) * d / t);
            HBRUSH fg = CreateSolidBrush(RGB(200, 160, 60));
            FillRect(dc, &fill, fg);
            DeleteObject(fg);
        }

        char count[64];
        snprintf(count, sizeof(count), "%ld / %ld files", d, t);
        RECT counter = { 20, 98, width - 20, 118 };
        SetTextColor(dc, RGB(170, 170, 170));
        DrawTextA(dc, count, -1, &counter, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    }

    LRESULT CALLBACK wndProc(HWND wnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        switch (msg) {
        case WM_TIMER:
            InvalidateRect(wnd, nullptr, FALSE);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(wnd, &ps);

            // double buffered, no flicker
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, width, height);
            HGDIOBJ old = SelectObject(mem, bmp);
            paint(mem);
            BitBlt(dc, 0, 0, width, height, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);

            EndPaint(wnd, &ps);
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(wnd);
            return 0;
        case WM_DESTROY:
            KillTimer(wnd, 1);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcA(wnd, msg, wParam, lParam);
    }

    DWORD WINAPI threadProc(LPVOID) {
        HINSTANCE inst = GetModuleHandleA(nullptr);

        WNDCLASSA wc = {};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursor(nullptr, IDC_WAIT);
        wc.lpszClassName = className;
        RegisterClassA(&wc);

        titleFont = CreateFontA(-18, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Tahoma");
        textFont = CreateFontA(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Tahoma");

        int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
        int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;

        hwnd = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, className, "Settlers DNG Community Patch",
            WS_POPUP, x, y, width, height, nullptr, nullptr, inst, nullptr);

        if (hwnd) {
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            UpdateWindow(hwnd);
            SetTimer(hwnd, 1, 50, nullptr);
        }
        SetEvent(readyEvent);

        if (hwnd) {
            MSG msg;
            while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
        }

        DeleteObject(titleFont);
        DeleteObject(textFont);
        UnregisterClassA(className, inst);
        return 0;
    }

    void show(LONG fileCount) {
        total = fileCount;
        done = 0;
        readyEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        thread = CreateThread(nullptr, 0, threadProc, nullptr, 0, nullptr);
        if (thread)
            WaitForSingleObject(readyEvent, 2000);
    }

    void progress(LONG count) {
        InterlockedExchange(&done, count);
    }

    void close() {
        if (hwnd)
            PostMessageA(hwnd, WM_CLOSE, 0, 0);
        if (thread) {
            WaitForSingleObject(thread, 5000);
            CloseHandle(thread);
            thread = nullptr;
        }
        if (readyEvent) {
            CloseHandle(readyEvent);
            readyEvent = nullptr;
        }
        hwnd = nullptr;
    }
}


namespace FileDecryptPatch {

    void decryptDataFolder() {
        if (scanThread) {
            WaitForSingleObject(scanThread, INFINITE);
            CloseHandle(scanThread);
            scanThread = nullptr;
        }

        if (encryptedFiles.empty())
            return;

        logger.info() << "decrypting " << encryptedFiles.size() << " files..." << std::endl;
        auto start = std::chrono::steady_clock::now();

        Splash::show((LONG)encryptedFiles.size());

        int failed = 0;
        for (size_t i = 0; i < encryptedFiles.size(); i++) {
            if (!decryptFile(encryptedFiles[i]))
                failed++;
            Splash::progress((LONG)(i + 1));
        }

        Splash::close();

        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        logger.info() << "decrypted " << (encryptedFiles.size() - failed) << " files in " << ms << "ms";
        if (failed > 0)
            logger.naked() << ", " << failed << " failed (they stay encrypted, the game can still load them)";
        logger.naked() << std::endl;

        encryptedFiles.clear();
        encryptedFiles.shrink_to_fit();
    }

    void ensureDataDecrypted() {
        if (decryptState == 2)
            return;

        if (InterlockedCompareExchange(&decryptState, 1, 0) == 0) {
            decryptDataFolder();
            InterlockedExchange(&decryptState, 2);
        }
        else {
            // another thread is decrypting, the files are rewritten under our feet
            while (decryptState != 2)
                Sleep(10);
        }
    }
}

extern "C" {
    DWORD fileLoadCookie;  // address of the security cookie (original "mov eax, [cookie]")
    DWORD fileLoadReturn;  // gDecryptData + 8
    DWORD checksumReturn;  // checksumRaw + checksumContinueOffset

    bool __cdecl onFileLoad(const GameString* name, BYTE** buffer, int* size);
    void __cdecl checksumRawFile(const HANDLE* file, DWORD* checksum, int* totalSize);
}

// called at the start of gDecryptData, returns true if the game has to decrypt the buffer
bool onFileLoad(const GameString* name, BYTE** buffer, int* size) {
    FileDecryptPatch::ensureDataDecrypted();

    if (!buffer || !size || !FileDecryptPatch::isEncrypted(*buffer, (size_t)std::max(*size, 0)))
        return false;

    logger.debug() << "loading encrypted file: " << (name ? name->c_str() : "?") << std::endl;
    return true;
}

// replaces the checksum of a file without the encryption header
void checksumRawFile(const HANDLE* file, DWORD* checksum, int* totalSize) {
    HANDLE h = *file;
    if (h == INVALID_HANDLE_VALUE)
        return;

    DWORD size = GetFileSize(h, nullptr);
    if (size == INVALID_FILE_SIZE)
        return;

    std::vector<BYTE> data(size);
    DWORD read = 0;
    if (SetFilePointer(h, 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER
        || (size > 0 && (!ReadFile(h, data.data(), size, &read, nullptr) || read != size)))
        return;

    // same as an encrypted file: CRC of the decrypted data and its size
    *checksum ^= FileDecryptPatch::crc32(data.data(), size);
    *totalSize += (int)size;
}

// replaces the first 8 bytes of gDecryptData: sub esp, 0x24; mov eax, [cookie]
__attribute__((naked)) void fileLoadJumper() {
    asm(
        ".intel_syntax noprefix\n"
        "push dword ptr [esp + 0xC]\n" // size
        "push dword ptr [esp + 0xC]\n" // buffer
        "push dword ptr [esp + 0xC]\n" // name
        "call _onFileLoad\n"
        "add esp, 0xC\n"
        "test al, al\n"
        "jz fileLoadJumper_raw\n"
        "sub esp, 0x24\n"
        "mov eax, dword ptr [_fileLoadCookie]\n"
        "mov eax, dword ptr [eax]\n"
        "jmp dword ptr [_fileLoadReturn]\n"
        "fileLoadJumper_raw:\n"
        "ret\n"
        ".att_syntax prefix\n"
    );
}

// data checksum, file is not encrypted: [esp+0x54] file, [esp+0x8C] checksum, [esp+0x90] int* total size
__attribute__((naked)) void checksumRawJumper() {
    asm(
        ".intel_syntax noprefix\n"
        "lea eax, [esp + 0x54]\n"
        "lea edx, [esp + 0x8C]\n"
        "mov ecx, dword ptr [esp + 0x90]\n"
        "push ecx\n"
        "push edx\n"
        "push eax\n"
        "call _checksumRawFile\n"
        "add esp, 0xC\n"
        "jmp dword ptr [_checksumReturn]\n"
        ".att_syntax prefix\n"
    );
}

namespace FileDecryptPatch {

    bool matches(const BYTE* code, const BYTE* pattern, const BYTE* mask, size_t len) {
        for (size_t i = 0; i < len; i++) {
            if (mask[i] && code[i] != pattern[i])
                return false;
        }
        return true;
    }

    BYTE* callTarget(BYTE* call) {
        if (call[0] != 0xE8)
            return nullptr;
        return call + 5 + *(int*)(call + 1);
    }

    bool resolveGameFunctions(BYTE* decryptData) {
        // sub esp, 0x24; mov eax, [cookie]; push ebx; push ebp; push esi; mov [esp+0x2C], eax; ...
        const BYTE prologue[] = {
            0x83, 0xEC, 0x24, 0xA1, 0, 0, 0, 0, 0x53, 0x55, 0x56, 0x89, 0x44, 0x24, 0x2C,
            0x8B, 0x44, 0x24, 0x38, 0x8B, 0x30, 0x57, 0x8D, 0x4C, 0x24, 0x20, 0xE8,
        };
        const BYTE prologueMask[] = {
            1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1,
            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        };
        static_assert(sizeof(prologue) == callKeyInit + 1, "prologue must end at the key init call");
        if (!matches(decryptData, prologue, prologueMask, sizeof(prologue)))
            return false;

        BYTE* keyInit = callTarget(decryptData + callKeyInit);
        BYTE* keyFromName = callTarget(decryptData + callKeyFromName);
        BYTE* decrypt = callTarget(decryptData + callDecrypt);
        BYTE* freeFn = callTarget(decryptData + callFree);
        if (!keyInit || !keyFromName || !decrypt || !freeFn)
            return false;

        const BYTE keyInitStart[] = { 0x83, 0xEC, 0x14, 0xA1 };                 // sub esp, 0x14; mov eax, [cookie]
        const BYTE keyFromNameStart[] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 }; // push ebp; mov ebp, esp; SEH
        const BYTE decryptStart[] = { 0x6A, 0xFF, 0x68 };                       // SEH
        if (memcmp(keyInit, keyInitStart, sizeof(keyInitStart)) != 0
            || memcmp(keyFromName, keyFromNameStart, sizeof(keyFromNameStart)) != 0
            || memcmp(decrypt, decryptStart, sizeof(decryptStart)) != 0
            || freeFn[0] != 0xE9) // jmp to operator delete
            return false;

        gameKeyInit = (KeyInitFn)keyInit;
        gameKeyFromName = (KeyFromNameFn)keyFromName;
        gameDecrypt = (DecryptFn)decrypt;
        gameFree = (FreeFn)freeFn;
        fileLoadCookie = *(DWORD*)(decryptData + 4);
        return true;
    }

    bool isChecksumRaw(BYTE* code) {
        // cmp eax, 4; jl +0x2E; lea ecx, [esp+0x54]; call GetSize; mov edi, [esp+0x40]; mov esi, [esp+0x8C]
        const BYTE raw[] = {
            0x83, 0xF8, 0x04, 0x7C, 0x2E, 0x8D, 0x4C, 0x24, 0x54, 0xE8, 0, 0, 0, 0,
            0x8B, 0x7C, 0x24, 0x40, 0x8B, 0xB4, 0x24, 0x8C, 0x00, 0x00, 0x00,
        };
        const BYTE rawMask[] = {
            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0,
            1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        };
        // the encrypted branch ends with jmp short to the same place
        const BYTE encryptedEnd[] = { 0xEB, 0x33 };
        // lea ecx, [esp+0x54]; mov [esp+0x84], bl
        const BYTE cont[] = { 0x8D, 0x4C, 0x24, 0x54, 0x88, 0x9C, 0x24, 0x84, 0x00, 0x00, 0x00 };

        return matches(code, raw, rawMask, sizeof(raw))
            && memcmp(code - sizeof(encryptedEnd), encryptedEnd, sizeof(encryptedEnd)) == 0
            && memcmp(code + checksumContinueOffset, cont, sizeof(cont)) == 0;
    }

    void writeJump(BYTE* buf, BYTE* at, void* target) {
        buf[0] = 0xE9;
        DWORD rel = (DWORD)target - (DWORD)at - 5;
        memcpy(buf + 1, &rel, sizeof(rel));
    }

    bool install(GameVersion version) {
        const FileDecryptOffsets* offsets;
        switch (version) {
        case V_BASE_GOG:   offsets = &fileDecryptOffsets_Base_GOG; break;
        case V_BASE_GOLD:  offsets = &fileDecryptOffsets_Base_Gold; break;
        case V_ADDON_GOLD: offsets = &fileDecryptOffsets_Addon_Gold; break;
        default:
            logger.warn("file decrypt patch not available for this game version");
            return false;
        }

        BYTE* decryptData = (BYTE*)calcAddress(offsets->decryptData);
        BYTE* checksumRaw = (BYTE*)calcAddress(offsets->checksumRaw);
        if (!resolveGameFunctions(decryptData) || !isChecksumRaw(checksumRaw)) {
            logger.error("file decrypt patch: unexpected game code, skipping");
            return false;
        }

        initCrc();

        char dir[MAX_PATH];
        getGameDirectory(getBaseModule(), dir, MAX_PATH, "\\data", 1);
        dataDir = dir;
        scanThread = CreateThread(nullptr, 0, scanThreadProc, nullptr, 0, nullptr);

        // both branches of the unencrypted case jump to our checksum
        BYTE checksumPatch[10];
        writeJump(checksumPatch, checksumRaw, (void*)checksumRawJumper);
        writeJump(checksumPatch + 5, checksumRaw + 5, (void*)checksumRawJumper);
        checksumReturn = (DWORD)checksumRaw + checksumContinueOffset;
        writeBytes(checksumRaw, checksumPatch, sizeof(checksumPatch));

        // gDecryptData: 8 bytes, single write
        BYTE loadPatch[8];
        memset(loadPatch, 0x90, sizeof(loadPatch));
        writeJump(loadPatch, decryptData, (void*)fileLoadJumper);
        fileLoadReturn = (DWORD)decryptData + sizeof(loadPatch);
        writeBytes(decryptData, loadPatch, sizeof(loadPatch));

        logger.info("file decrypt patch installed");
        return true;
    }
}
