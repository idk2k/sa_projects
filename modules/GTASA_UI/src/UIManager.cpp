#include "UIManager.h"
#include "CursorManager.h"
#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"
#include <HookManager.h>
#include <Game.h>
#include <Memory.h>
#include <d3d9.h>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler (HWND hWnd,
UINT msg,
WPARAM wParam,
LPARAM lParam);

namespace {
bool g_ImGuiInit = false;
bool g_ShowMenu  = false;
int g_ToggleKey  = VK_F9;

IDirect3DStateBlock9* g_pStateBlock = nullptr;
std::vector<UIManager::RenderCallback> g_Callbacks;

using Render2dStuff_t          = void (__cdecl*) ();
Render2dStuff_t oRender2dStuff = nullptr;

using RwD3D9DeviceReleaseVideoMemory_t       = void (__cdecl*) ();
RwD3D9DeviceReleaseVideoMemory_t oReleaseMem = nullptr;

using MainWndProc_t        = LRESULT (CALLBACK*) (HWND, UINT, WPARAM, LPARAM);
MainWndProc_t oMainWndProc = nullptr;

LRESULT CALLBACK hkMainWndProc (HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    bool isGameActive = Game::IsActive();


    if (g_ShowMenu && isGameActive) {
        if (ImGui_ImplWin32_WndProcHandler (hWnd, msg, wParam, lParam)) {
            if (msg != WM_SYSKEYDOWN && msg != WM_SYSKEYUP &&
            msg != WM_SYSCHAR && msg != WM_SYSCOMMAND) {
                return TRUE;
            }
        }
    }

    return oMainWndProc (hWnd, msg, wParam, lParam);
}

void __cdecl hkRender2dStuff () {
    oRender2dStuff ();

    HWND hWnd = Game::GetWindow();
    IDirect3DDevice9* pDevice = Game::GetD3DDevice();

    if (!hWnd || !pDevice)
        return;

    // Переключение видимости по заданной клавише
    if (g_ToggleKey != 0) {
        static bool keyDown = false;
        bool isPressed      = ((GetAsyncKeyState (g_ToggleKey) & 0x8000) != 0);
        if (isPressed && !keyDown) {
            g_ShowMenu = !g_ShowMenu;
        }
        keyDown = isPressed;
    }

    if (!g_ShowMenu || g_Callbacks.empty ()) {
        if (g_ImGuiInit) {
            CursorManager::Update (hWnd, false);
        }
        return;
    }

    if (!g_ImGuiInit) {
        ImGui::CreateContext ();
        ImGuiIO& io    = ImGui::GetIO ();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

        io.Fonts->AddFontFromFileTTF ("C:\\Windows\\Fonts\\arial.ttf", 15.0f,
        nullptr, io.Fonts->GetGlyphRangesCyrillic ());
        ImGui::StyleColorsDark ();
        ImGui_ImplWin32_Init (hWnd);
        ImGui_ImplDX9_Init (pDevice);
        g_ImGuiInit = true;
    }

    if (!g_pStateBlock) {
        pDevice->CreateStateBlock (D3DSBT_ALL, &g_pStateBlock);
    }

    if (g_pStateBlock) {
        g_pStateBlock->Capture ();

        ImGui_ImplDX9_NewFrame ();
        ImGui_ImplWin32_NewFrame ();
        CursorManager::Update (hWnd, true);

        ImGui::NewFrame ();

        // Вызываем все зарегистрированные пользовательские окна
        for (auto& cb : g_Callbacks) {
            if (cb) {
                cb (g_ShowMenu);
            }
        }

        ImGui::Render ();
        ImGui_ImplDX9_RenderDrawData (ImGui::GetDrawData ());

        g_pStateBlock->Apply ();
    }
}

void __cdecl hkReleaseVideoMemory () {
    if (g_pStateBlock) {
        g_pStateBlock->Release ();
        g_pStateBlock = nullptr;
    }
    if (g_ImGuiInit) {
        ImGui_ImplDX9_InvalidateDeviceObjects ();
    }
    oReleaseMem ();
}
} // namespace

namespace UIManager {
void InitHooks() {
    CursorManager::InitHooks();

    HookManager::Create(0x53E230, &hkRender2dStuff, &oRender2dStuff);
    HookManager::Create(0x7F7F70, &hkReleaseVideoMemory, &oReleaseMem);
    HookManager::Create(0x747EB0, &hkMainWndProc, &oMainWndProc);
}

void Shutdown () {
    g_Callbacks.clear ();
    if (g_pStateBlock) {
        g_pStateBlock->Release ();
        g_pStateBlock = nullptr;
    }
    if (g_ImGuiInit) {
        ImGui_ImplDX9_Shutdown ();
        ImGui_ImplWin32_Shutdown ();
        ImGui::DestroyContext ();
        g_ImGuiInit = false;
    }
    CursorManager::Shutdown ();
}

void RegisterRenderCallback (RenderCallback callback) {
    g_Callbacks.push_back (std::move (callback));
}

void SetToggleKey (int virtualKey) {
    g_ToggleKey = virtualKey;
}
void SetVisible (bool visible) {
    g_ShowMenu = visible;
}
bool IsVisible () {
    return g_ShowMenu;
}
} // namespace UIManager
