#include "InspectorUI.h"
#include "StreamingCore.h"
#include <HookManager.h>
#include <Logger.h>
#include <UIManager.h>
#include <windows.h>

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        Logger::Init(hModule);
        Logger::Info("Запуск StreamingInspector");

        if (HookManager::Init()) {
            HookManager::OnGameInit([]() {
                UIManager::InitHooks();
                InspectorUI::Register();
                StreamingCore::InitHooks();
            });
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        UIManager::Shutdown();
        HookManager::Shutdown();
        Logger::Shutdown();
    }
    return TRUE;
}
