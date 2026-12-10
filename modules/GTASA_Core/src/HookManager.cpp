#include "HookManager.h"
#include <vector>

namespace {
std::vector<HookManager::EventCallback> g_InitCallbacks;
std::vector<HookManager::EventCallback> g_ProcessCallbacks;

bool g_GameInitialized = false;

using CGameInitialise_t = bool(__cdecl*)(const char* datFile);
CGameInitialise_t oCGameInitialise = nullptr;

using CGameProcess_t = void(__cdecl*)();
CGameProcess_t oCGameProcess = nullptr;

bool __cdecl hkCGameInitialise(const char* datFile) {
    bool res = oCGameInitialise(datFile);

    if (!g_GameInitialized) {
        g_GameInitialized = true;
        for (auto& cb : g_InitCallbacks) {
            if (cb) cb();
        }
        // Вызываем EnableAll автоматически после регистрации хуков внутри OnGameInit
        MH_EnableHook(MH_ALL_HOOKS);
    }

    return res;
}

void __cdecl hkCGameProcess() {
    oCGameProcess();

    for (auto& cb : g_ProcessCallbacks) {
        if (cb) cb();
    }
}
} // namespace

namespace HookManager {
bool Init() {
    if (MH_Initialize() != MH_OK) {
        return false;
    }

    // Регистрируем базовые системные хуки событий GTA SA 1.0
    Create(0x53BC80, &hkCGameInitialise, &oCGameInitialise);
    Create(0x53BEE0, &hkCGameProcess, &oCGameProcess);

    return MH_EnableHook(MH_ALL_HOOKS) == MH_OK;
}

void Shutdown() {
    g_InitCallbacks.clear();
    g_ProcessCallbacks.clear();
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
}

bool EnableAll() {
    return MH_EnableHook(MH_ALL_HOOKS) == MH_OK;
}

void OnGameInit(EventCallback callback) {
    g_InitCallbacks.push_back(std::move(callback));
}

void OnGameProcess(EventCallback callback) {
    g_ProcessCallbacks.push_back(std::move(callback));
}
} // namespace HookManager
