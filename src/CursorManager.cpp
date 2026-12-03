#include "CursorManager.h"
#include "cstdint"
#include "MinHook.h"
#include "imgui.h"

#define CAST(T, expr)       ((T)(expr))
#define REF_MEM(T, addr)    (*((T*)(addr)))

namespace {
    constexpr uintptr_t FUNC_CPAD_UPDATE_MOUSE = 0x53F3C0;
    constexpr uintptr_t FUNC_RS_MOUSE_SET_POS  = 0x7453F0;
    constexpr uintptr_t ADDR_NEW_MOUSE_STATE   = 0xB73418;

    bool g_MenuOpen        = false;
    bool g_WasOpen         = false;
    int  g_ZeroMouseFrames = 0;

    typedef void(__thiscall* fnPadUpdateMouse)(void* self);
    fnPadUpdateMouse oPadUpdateMouse = nullptr;

    void __fastcall hkPadUpdateMouse(void* self, void* edx) {
        oPadUpdateMouse(self);

        if (g_MenuOpen) {
            g_ZeroMouseFrames = 3;
        }

        if (g_MenuOpen || g_ZeroMouseFrames > 0) {
            if (!g_MenuOpen && g_ZeroMouseFrames > 0) {
                g_ZeroMouseFrames--;
            }
            REF_MEM(float, ADDR_NEW_MOUSE_STATE + 0x0C)   = 0.0f; // X
            REF_MEM(float, ADDR_NEW_MOUSE_STATE + 0x10)   = 0.0f; // Y
            REF_MEM(float, ADDR_NEW_MOUSE_STATE + 0x08)   = 0.0f; // Wheel
            REF_MEM(uint8_t, ADDR_NEW_MOUSE_STATE + 0x00) = 0;    // LMB
            REF_MEM(uint8_t, ADDR_NEW_MOUSE_STATE + 0x01) = 0;    // RMB
        }
    }

    typedef void(__cdecl* fnRsMouseSetPos)(void* pos);
    fnRsMouseSetPos oRsMouseSetPos = nullptr;

    void __cdecl hkRsMouseSetPos(void* pos) {
        if (g_MenuOpen) return;
        oRsMouseSetPos(pos);
    }

    typedef BOOL(WINAPI* fnSetCursorPos)(int X, int Y);
    fnSetCursorPos oSetCursorPos = nullptr;

    BOOL WINAPI hkSetCursorPos(int X, int Y) {
        if (g_MenuOpen) return TRUE;
        return oSetCursorPos(X, Y);
    }

    typedef int(WINAPI* fnShowCursor)(BOOL bShow);
    fnShowCursor oShowCursor = nullptr;

    int WINAPI hkShowCursor(BOOL bShow) {
        if (g_MenuOpen) return oShowCursor(FALSE);
        return oShowCursor(bShow);
    }
}

namespace CursorManager {
    void InitHooks() {
        MH_CreateHook(CAST(void*, FUNC_CPAD_UPDATE_MOUSE), CAST(void*, &hkPadUpdateMouse), CAST(void**, &oPadUpdateMouse));
        MH_CreateHook(CAST(void*, FUNC_RS_MOUSE_SET_POS), CAST(void*, &hkRsMouseSetPos), CAST(void**, &oRsMouseSetPos));
        MH_CreateHook(CAST(void*, &SetCursorPos), CAST(void*, &hkSetCursorPos), CAST(void**, &oSetCursorPos));
        MH_CreateHook(CAST(void*, &ShowCursor), CAST(void*, &hkShowCursor), CAST(void**, &oShowCursor));
    }

    void Update(HWND hWnd, bool isMenuOpen) {
        g_MenuOpen = isMenuOpen;

        ImGuiIO& io = ImGui::GetIO();
        io.MouseDrawCursor = g_MenuOpen;

        if (g_MenuOpen != g_WasOpen) {
            if (oShowCursor) oShowCursor(FALSE);

            if (!g_MenuOpen && hWnd && oSetCursorPos) {
                RECT rc{};
                GetClientRect(hWnd, &rc);
                POINT center = { (rc.right - rc.left) / 2, (rc.bottom - rc.top) / 2 };
                ClientToScreen(hWnd, &center);
                oSetCursorPos(center.x, center.y);
            }
            g_WasOpen = g_MenuOpen;
        }

        if (g_MenuOpen) {
            POINT pt;
            if (GetCursorPos(&pt)) {
                if (hWnd) ScreenToClient(hWnd, &pt);
                io.MousePos = ImVec2(CAST(float, pt.x), CAST(float, pt.y));
            }
            io.MouseDown[0] = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            io.MouseDown[1] = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
        }
    }

    void Shutdown() {
        g_MenuOpen = false;
        g_ZeroMouseFrames = 0;
    }
}
