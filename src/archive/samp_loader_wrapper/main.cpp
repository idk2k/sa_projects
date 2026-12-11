#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <cstring>

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);

        const char* cmdLine = GetCommandLineA();
        if (cmdLine && (strstr(cmdLine, "-c") != nullptr || strstr(cmdLine, "-d") != nullptr)) {
            if (!GetModuleHandleA("samp.dll")) {
                LoadLibraryA("samp.dll");
            }
        }
    }
    return TRUE;
}
