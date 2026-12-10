#pragma once
#include <MinHook.h>
#include <cstdint>
#include <functional>

namespace HookManager {
    using EventCallback = std::function<void()>;

    bool Init();
    void Shutdown();
    bool EnableAll();

    // Типобезопасное создание хука по адресу (поддерживает связку __fastcall -> __thiscall)
    template <typename DetourT, typename OriginalT>
    bool Create(uintptr_t address, DetourT detour, OriginalT* original) {
        return MH_CreateHook(
            reinterpret_cast<void*>(address),
            reinterpret_cast<void*>(detour),
            reinterpret_cast<void**>(original)
        ) == MH_OK;
    }

    // Типобезопасное создание хука на функцию WinAPI
    template <typename DetourT, typename OriginalT>
    bool CreateApi(const wchar_t* moduleName, const char* procName, DetourT detour, OriginalT* original) {
        return MH_CreateHookApi(
            moduleName,
            procName,
            reinterpret_cast<void*>(detour),
            reinterpret_cast<void**>(original)
        ) == MH_OK;
    }


    // Срабатывает один раз после полной загрузки игрового мира (CGame::Initialise 0x53BC80)
    void OnGameInit(EventCallback callback);

    // Срабатывает каждый кадр в главном игровом цикле (CGame::Process 0x53BEE0)
    void OnGameProcess(EventCallback callback);
}
