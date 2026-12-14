#include "CursorManager.h"
#include "imgui.h"
#include <HookManager.h>
#include <Memory.h>
#include <Game.h>
#include <cstdint>


namespace {
constexpr uintptr_t FUNC_CPAD_UPDATE_MOUSE = 0x53F3C0;
constexpr uintptr_t FUNC_RS_MOUSE_SET_POS  = 0x7453F0;
constexpr uintptr_t ADDR_NEW_MOUSE_STATE   = 0xB73418;

bool g_MenuOpen       = false;
bool g_WasOpen        = false;
int g_ZeroMouseFrames = 0;

typedef void (__thiscall* fnPadUpdateMouse) (void* self);
fnPadUpdateMouse oPadUpdateMouse = nullptr;

void __fastcall hkPadUpdateMouse (void* self, void* edx) {
    oPadUpdateMouse (self);

    if (g_MenuOpen) {
        g_ZeroMouseFrames = 3;
    }

    if (g_MenuOpen || g_ZeroMouseFrames > 0) {
        if (!g_MenuOpen && g_ZeroMouseFrames > 0) {
            g_ZeroMouseFrames--;
        }
        Mem::Write<float> (ADDR_NEW_MOUSE_STATE + 0x0C, 0.0f); // X
        Mem::Write<float> (ADDR_NEW_MOUSE_STATE + 0x10, 0.0f); // Y
        Mem::Write<float> (ADDR_NEW_MOUSE_STATE + 0x08, 0.0f); // Wheel
        Mem::Write<uint8_t> (ADDR_NEW_MOUSE_STATE + 0x00, 0);  // LMB
        Mem::Write<uint8_t> (ADDR_NEW_MOUSE_STATE + 0x01, 0);  // RMB
    }
}

typedef void (__cdecl* fnRsMouseSetPos) (void* pos);
fnRsMouseSetPos oRsMouseSetPos = nullptr;

void __cdecl hkRsMouseSetPos (void* pos) {
    bool isGameActive = Game::IsActive();

    if (g_MenuOpen && isGameActive) {
        return;
    }
    oRsMouseSetPos (pos);
}

} // namespace

namespace CursorManager {
void InitHooks () {
    HookManager::Create (FUNC_CPAD_UPDATE_MOUSE, &hkPadUpdateMouse, &oPadUpdateMouse);
    HookManager::Create (FUNC_RS_MOUSE_SET_POS, &hkRsMouseSetPos, &oRsMouseSetPos);
}


void Update (HWND hWnd, bool isMenuOpen) {
    g_MenuOpen = isMenuOpen;

    if (ImGui::GetCurrentContext ()) {
        ImGuiIO& io        = ImGui::GetIO ();
        io.MouseDrawCursor = g_MenuOpen;
    }

    if (g_MenuOpen != g_WasOpen) {
        bool isGameActive = Game::IsActive();

        // Центрируем курсор обычным Win32 API только при ручном закрытии меню в активной игре
        if (!g_MenuOpen && isGameActive && hWnd) {
            RECT rc{};
            GetClientRect (hWnd, &rc);
            POINT center = { (rc.right - rc.left) / 2, (rc.bottom - rc.top) / 2 };
            ClientToScreen (hWnd, &center);
            SetCursorPos (center.x, center.y);
        }
        g_WasOpen = g_MenuOpen;
    }
}

void Shutdown () {
    g_MenuOpen        = false;
    g_ZeroMouseFrames = 0;
}
} // namespace CursorManager
