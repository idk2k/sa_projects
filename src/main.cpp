#include <Windows.h>
#include <cstdint>
#include <cstring>

// =========================================================================
// Memory utilities
// =========================================================================

void PatchMemory (uintptr_t address, const void* bytes, size_t size) {
    DWORD oldProtect;
    if (VirtualProtect (reinterpret_cast<LPVOID> (address), size,
        PAGE_EXECUTE_READWRITE, &oldProtect)) {
        std::memcpy (reinterpret_cast<void*> (address), bytes, size);
        VirtualProtect (reinterpret_cast<LPVOID> (address), size, oldProtect, &oldProtect);
    }
}

void FillNop (uintptr_t address, size_t size) {
    DWORD oldProtect;
    if (VirtualProtect (reinterpret_cast<LPVOID> (address), size,
        PAGE_EXECUTE_READWRITE, &oldProtect)) {
        std::memset (reinterpret_cast<void*> (address), 0x90, size);
        VirtualProtect (reinterpret_cast<LPVOID> (address), size, oldProtect, &oldProtect);
    }
}

bool CheckByte (uintptr_t address, uint8_t expected) {
    DWORD oldProtect;
    uint8_t val = 0;
    if (VirtualProtect (reinterpret_cast<LPVOID> (address), 1, PAGE_EXECUTE_READ, &oldProtect)) {
        val = *reinterpret_cast<uint8_t*> (address);
        VirtualProtect (reinterpret_cast<LPVOID> (address), 1, oldProtect, &oldProtect);
    }
    return val == expected;
}

// =========================================================================
// Global state variables
// =========================================================================

uintptr_t pStart_Func  = 0;
int iAlreadyPatched    = 2;
DWORD g_dwOrigPriority = NORMAL_PRIORITY_CLASS;

// =========================================================================
// Proxy thunks for fast menu skip
// =========================================================================

void __stdcall OnStartGame () {
    if (GetModuleHandleA ("samp.dll")) {
        iAlreadyPatched = 0;
        if (CheckByte (0x5745E3, 0x09)) {
            uint8_t val = 0x2A;
            PatchMemory (0x5745E3, &val, 1);
        }
        if (CheckByte (0x5737E0, 0x75)) {
            uint8_t val = 0x74;
            PatchMemory (0x5737E0, &val, 1);
        }
    } else {
        *reinterpret_cast<uint8_t*> (0xBA677B) = 1;
        *reinterpret_cast<uint8_t*> (0xBA6831) = 0;
        *reinterpret_cast<uint8_t*> (0xBA68A5) = 9;
    }
}

void __stdcall OnChangeMenu () {
    if (iAlreadyPatched) {
        iAlreadyPatched--;
        if (iAlreadyPatched == 1 && CheckByte (0x5745E3, 0x09)) {
            uint8_t val = 0x2A;
            PatchMemory (0x5745E3, &val, 1);
        }
        if (iAlreadyPatched == 0) {
            uint8_t b74 = 0x74, b75 = 0x75;
            if (CheckByte (0x5737E0, 0x75))
                PatchMemory (0x5737E0, &b74, 1);
            if (CheckByte (0x748E02, 0x74))
                PatchMemory (0x748E02, &b75, 1);
            if (CheckByte (0x748E52, 0x74))
                PatchMemory (0x748E52, &b75, 1);
        }
    }
}

void __declspec (naked) StartGame_Prox () {
    __asm {
        pushad
        pushfd
        call OnStartGame
        popfd
        popad
        jmp dword ptr [pStart_Func]
    }
}

void __declspec (naked) ChangeMenu_Prox () {
    __asm {
        pushad
        pushfd
        call OnChangeMenu
        popfd
        popad
        mov al, [esi + 0x15D]
        push 0x573689
        ret
    }
}

// =========================================================================
// Block loading screen, camera fade, and fast-start patches
// =========================================================================

void DisableSplashAndFade () {
    uint8_t retOpcode = 0xC3;
    PatchMemory (0x00590570, &retOpcode, 1); // CLoadingScreen::DisplayPCScreen
    PatchMemory (0x0058FF60, &retOpcode, 1); // CLoadingScreen::RenderSplash
    PatchMemory (0x0058E0D0, &retOpcode, 1); // LoadingScreen

    // Disable CCamera::Fade (0x50AC20) — ret 8
    uint8_t ret8[3] = { 0xC2, 0x08, 0x00 };
    PatchMemory (0x0050AC20, ret8, sizeof (ret8));

    *reinterpret_cast<float*> (0xB6F028)   = 0.0f;
    *reinterpret_cast<uint8_t*> (0xB6F038) = 0;
    *reinterpret_cast<uint8_t*> (0xC3EFA7) = 0;
}

void ApplyGameQuickLoadPatches () {
    DisableSplashAndFade ();

    // Disable loading of 64 NPC path node files (CPathFind::PreparePathData)
    if (CheckByte (0x005BA1D5, 0xE8)) {
        FillNop (0x005BA1D5, 5);
    }

    // Disable CReplay::Init and CShopping::Init
    if (CheckByte (0x005BA3E1, 0xE8) && CheckByte (0x005BA3E6, 0xE8)) {
        FillNop (0x005BA3E1, 10);
    }

    // Skip ads -> gGameState = 5
    uint32_t dwValue = 5;
    PatchMemory (0xC8D4C0, &dwValue, 4);

    // Legal info fade-in / fade-out
    if (CheckByte (0x748C2B, 0xE8))
        FillNop (0x748C2B, 5);
    else if (CheckByte (0x748C7B, 0xE8))
        FillNop (0x748C7B, 5);

    dwValue = 1;
    if (CheckByte (0x5909AA, 0xBE))
        PatchMemory (0x5909AB, &dwValue, 4);

    if (CheckByte (0x590A1D, 0xBE)) {
        uint8_t jmpOp = 0xE9;
        uint32_t rel  = 0x0000008D;
        PatchMemory (0x590A1D, &jmpOp, 1);
        PatchMemory (0x590A1E, &rel, 4);
    }

    // Skip confirm & Skip loading
    uint8_t b75 = 0x75;
    if (CheckByte (0x5737E0, 0x74))
        PatchMemory (0x5737E0, &b75, 1);

    if (CheckByte (0x590AF0, 0xA1)) {
        uint8_t jmpOp = 0xE9;
        uint32_t rel  = 0x00000140;
        PatchMemory (0x590AF0, &jmpOp, 1);
        PatchMemory (0x590AF1, &rel, 4);
    }

    // Load world
    if (CheckByte (0x748E52, 0x74)) {
        uint8_t patchBytes[2] = { 0x75, 0x12 };
        PatchMemory (0x748E52, patchBytes, 2);
    }

    // Start Game proxy
    if (CheckByte (0x748D1A, 0xE9)) {
        std::memcpy (&pStart_Func, reinterpret_cast<void*> (0x748D1B), 4);
        pStart_Func += 0x748D1F;
        uint32_t rel = reinterpret_cast<uintptr_t> (&StartGame_Prox) - 0x748D1F;
        PatchMemory (0x748D1B, &rel, 4);
    } else if (CheckByte (0x748D6A, 0xE9)) {
        std::memcpy (&pStart_Func, reinterpret_cast<void*> (0x748D6B), 4);
        pStart_Func += 0x748D6F;
        uint32_t rel = reinterpret_cast<uintptr_t> (&StartGame_Prox) - 0x748D6F;
        PatchMemory (0x748D6B, &rel, 4);
    }

    // Change Menu proxy
    if (CheckByte (0x573683, 0x8A)) {
        uint8_t jmpOp = 0xE9;
        uint32_t rel = reinterpret_cast<uintptr_t> (&ChangeMenu_Prox) - 0x573688;
        PatchMemory (0x573683, &jmpOp, 1);
        PatchMemory (0x573684, &rel, 4);
    }
}

// =========================================================================
// SA-MP initialization and CPU priority restoration thread
// =========================================================================
#include <shlobj.h> // For SHGetFolderPathA

void PreloadVideoModeFromSettings () {
    char docPath[MAX_PATH]{};
    if (SUCCEEDED (SHGetFolderPathA (nullptr, CSIDL_PERSONAL, nullptr, 0, docPath))) {
        char setPath[MAX_PATH]{};
        wsprintfA (setPath, "%s\\GTA San Andreas User Files\\gta_sa.set", docPath);

        HANDLE hFile = CreateFileA (setPath, GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) {
            // In gta_sa.set, the selected video mode index (m_nPrefsVideoMode) is located at offset 0x53C (4 bytes)
            DWORD bytesRead    = 0;
            int savedVideoMode = 0;
            SetFilePointer (hFile, 0x53C, nullptr, FILE_BEGIN);
            if (ReadFile (hFile, &savedVideoMode, sizeof (savedVideoMode), &bytesRead, nullptr) &&
            bytesRead == 4) {
                if (savedVideoMode > 0 && savedVideoMode < 512) {
                    // Set the target index right before _psSelectDevice to prevent an initial startup in 640x480!
                    *reinterpret_cast<int*> (0x008D6220) = savedVideoMode; // gCurrentVideoMode
                    *reinterpret_cast<int*> (0xBA6820) = savedVideoMode; // m_nPrefsVideoMode
                    *reinterpret_cast<int*> (0xBA6824) = savedVideoMode; // m_nDisplayVideoMode
                }
            }
            CloseHandle (hFile);
        }
    }
}

DWORD WINAPI PatchSampThread (LPVOID) {
    HMODULE hSamp = nullptr;
    while ((hSamp = GetModuleHandleA ("samp.dll")) == nullptr) {
        Sleep (10);
    }

    // Remove the 3000 ms connection delay for SA-MP 0.3.7-R5 (sampBase + 0x8953)
    uintptr_t connectDelayAddr = reinterpret_cast<uintptr_t> (hSamp) + 0x8953;
    DWORD oldProtect;
    if (VirtualProtect (reinterpret_cast<LPVOID> (connectDelayAddr), 4,
        PAGE_EXECUTE_READWRITE, &oldProtect)) {
        if (*reinterpret_cast<uint32_t*> (connectDelayAddr) == 3000) {
            *reinterpret_cast<uint32_t*> (connectDelayAddr) = 0;
        }
        VirtualProtect (
        reinterpret_cast<LPVOID> (connectDelayAddr), 4, oldProtect, &oldProtect);
    }

    // Apply engine patches strictly after samp.dll is loaded
    ApplyGameQuickLoadPatches ();

    // Wait until the player enters the game (gGameState == 9)
    volatile uint8_t& gGameState = *reinterpret_cast<volatile uint8_t*> (0xC8D4C0);
    while (gGameState != 9) {
        Sleep (10);
    }

    // Restore original CPU priority and reset residual fade alpha on spawn
    SetPriorityClass (GetCurrentProcess (), g_dwOrigPriority);
    *reinterpret_cast<float*> (0xB6F028)   = 0.0f;
    *reinterpret_cast<uint8_t*> (0xB6F038) = 0;
    *reinterpret_cast<uint8_t*> (0xC3EFA7) = 0;

    // Increase streaming memory limit to 512 MB
    *reinterpret_cast<uint32_t*> (0x8A5A80) = 512 * 1024 * 1024;

    return 0;
}

BOOL APIENTRY DllMain (HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls (hModule);

        // Save the original priority and set HIGH_PRIORITY_CLASS only during loading
        HANDLE hProc      = GetCurrentProcess ();
        DWORD currentPrio = GetPriorityClass (hProc);
        if (currentPrio != 0) {
            g_dwOrigPriority = currentPrio;
        }
        SetPriorityClass (hProc, HIGH_PRIORITY_CLASS);

        // Instantly disable the splash screen and camera fade from the very first millisecond of startup
        DisableSplashAndFade ();
        PreloadVideoModeFromSettings ();
        CreateThread (nullptr, 0, PatchSampThread, nullptr, 0, nullptr);
    }
    return TRUE;
}
