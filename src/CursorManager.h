#pragma once
#include "windows.h"

namespace CursorManager {
void InitHooks ();

// Вызывается в hkEndScene перед ImGui::NewFrame()
void Update (HWND hWnd, bool isMenuOpen);

void Shutdown ();
} // namespace CursorManager
