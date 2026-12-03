#pragma once
#include "windows.h"

namespace CursorManager {
    // Вызывается один раз в InitThread после MH_Initialize()
    void InitHooks();

    // Вызывается в hkEndScene перед ImGui::NewFrame()
    void Update(HWND hWnd, bool isMenuOpen);

    // Очистка при выгрузке DLL
    void Shutdown();
}
