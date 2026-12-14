#include <windows.h>

DWORD WINAPI PatchThread(LPVOID) {
    HMODULE hSamp = nullptr;
    while ((hSamp = GetModuleHandleA("samp.dll")) == nullptr) {
        YieldProcessor();
    }

    BYTE* targetAddr = reinterpret_cast<BYTE*>(hSamp) + 0x65A30;

    // Ждём окончания распаковки Themida (появления оригинальных байтов 56 8B F1)
    while (targetAddr[0] != 0x56 || targetAddr[1] != 0x8B || targetAddr[2] != 0xF1) {
        YieldProcessor();
    }

    DWORD oldProtect = 0;
    if (VirtualProtect(targetAddr, 8, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        // mov eax, 1; retn 8
        const BYTE patch[8] = { 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC2, 0x08, 0x00 };
        memcpy(targetAddr, patch, sizeof(patch));
        VirtualProtect(targetAddr, 8, oldProtect, &oldProtect);
    }

    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, PatchThread, nullptr, 0, nullptr);
    }
    return TRUE;
}
