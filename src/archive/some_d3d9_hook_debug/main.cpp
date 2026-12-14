#define _CRT_SECURE_NO_WARNINGS
#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <d3d9.h>
#include <psapi.h>
#include <windows.h>

#pragma comment(lib, "psapi.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler (HWND hWnd,
UINT msg,
WPARAM wParam,
LPARAM lParam);

namespace {
bool g_ShowMenu                     = false;
bool g_ImGuiInit                    = false;
HWND g_hWnd                         = nullptr;
WNDPROC oWndProc                    = nullptr;
IDirect3DStateBlock9* g_pStateBlock = nullptr;

using Present_t = HRESULT (
APIENTRY*) (IDirect3DDevice9*, CONST RECT*, CONST RECT*, HWND, CONST RGNDATA*);
Present_t oPresent = nullptr;

using Reset_t = HRESULT (APIENTRY*) (IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
Reset_t oReset = nullptr;

using CGameInitialise_t            = bool (__cdecl*) (const char*);
CGameInitialise_t oCGameInitialise = nullptr;

using SampGraphicsInit_t             = int (__cdecl*) ();
SampGraphicsInit_t oSampGraphicsInit = nullptr;

// Удобный логгер в файл d3d9_debug.log и Output Visual Studio
void Log (const char* fmt, ...) {
    char msg[512];
    va_list args;
    va_start (args, fmt);
    vsnprintf (msg, sizeof (msg), fmt, args);
    va_end (args);

    char line[600];
    snprintf (line, sizeof (line), "[%lu] %s\n", GetTickCount (), msg);
    OutputDebugStringA (line);

    static FILE* f = nullptr;
    if (!f) {
        fopen_s (&f, "d3d9_debug.log", "w");
    }
    if (f) {
        fputs (line, f);
        fflush (f);
    }
}

// Получает имя DLL, которой принадлежит адрес
void GetModName (void* addr, char* outName, size_t maxLen) {
    HMODULE hMod = nullptr;
    if (GetModuleHandleExA (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR> (addr), &hMod) &&
    hMod) {
        GetModuleBaseNameA (
        GetCurrentProcess (), hMod, outName, static_cast<DWORD> (maxLen));
    } else {
        snprintf (outName, maxLen, "UNKNOWN");
    }
}

// 1. Оконная процедура (вешается через SetWindowLongPtrA поверх цепочки)
LRESULT CALLBACK hkWndProc (HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ACTIVATEAPP || msg == WM_ACTIVATE || msg == WM_SIZE) {
        Log (
        "WndProc: msg=0x%04X wParam=0x%X lParam=0x%X | ShowMenu=%d | 8D621C=%d",
        msg, static_cast<unsigned int> (wParam), static_cast<unsigned int> (lParam),
        g_ShowMenu ? 1 : 0, *reinterpret_cast<int*> (0x8D621C));
    }

    bool isGameActive = (*reinterpret_cast<int*> (0x8D621C) != 0) && !IsIconic (hWnd);
    if (g_ShowMenu && isGameActive) {
        if (ImGui_ImplWin32_WndProcHandler (hWnd, msg, wParam, lParam)) {
            // Пропускаем системные комбинации (Alt+Tab, Alt+F4) дальше в Windows
            if (msg != WM_SYSKEYDOWN && msg != WM_SYSKEYUP && msg != WM_SYSCHAR) {
                return TRUE;
            }
        }
    }

    return CallWindowProcA (oWndProc, hWnd, msg, wParam, lParam);
}

// 2. Перехват IDirect3DDevice9::Reset (vTable[16])
HRESULT APIENTRY hkReset (IDirect3DDevice9* pDevice,
D3DPRESENT_PARAMETERS* pPresentationParameters) {
    Log (">>> hkReset ВЫЗВАН (pDevice=0x%p, Windowed=%d, %ux%u)", pDevice,
    pPresentationParameters ? pPresentationParameters->Windowed : -1,
    pPresentationParameters ? pPresentationParameters->BackBufferWidth : 0,
    pPresentationParameters ? pPresentationParameters->BackBufferHeight : 0);

    // Обязательно освобождаем все ресурсы D3DPOOL_DEFAULT ДО оригинального Reset
    if (g_pStateBlock) {
        g_pStateBlock->Release ();
        g_pStateBlock = nullptr;
        Log ("  StateBlock освобожден");
    }
    if (g_ImGuiInit) {
        ImGui_ImplDX9_InvalidateDeviceObjects ();
        Log ("  ImGui_ImplDX9_InvalidateDeviceObjects выполнен");
    }

    HRESULT hr = oReset (pDevice, pPresentationParameters);
    if (FAILED (hr)) {
        // Если здесь 0x8876086C (D3DERR_INVALIDCALL) — значит в видеопамяти остался неосвобождённый ресурс
        Log ("!!! ОШИБКА oReset: hr = 0x%08X", static_cast<unsigned int> (hr));
    } else {
        Log ("<<< hkReset УСПЕШНО (D3D_OK)");
    }
    return hr;
}

// 3. Перехват IDirect3DDevice9::Present (vTable[17])
HRESULT APIENTRY hkPresent (IDirect3DDevice9* pDevice,
CONST RECT* pSrcRect,
CONST RECT* pDestRect,
HWND hDestWindow,
CONST RGNDATA* pDirtyRegion) {
    // Логируем смену состояния устройства (D3D_OK / DEVICELOST / DEVICENOTRESET)
    static HRESULT s_LastCoop = D3D_OK;
    HRESULT coop              = pDevice->TestCooperativeLevel ();
    if (coop != s_LastCoop) {
        Log ("TestCooperativeLevel изменился: 0x%08X -> 0x%08X",
        static_cast<unsigned int> (s_LastCoop), static_cast<unsigned int> (coop));
        s_LastCoop = coop;
    }

    bool isGameActive =
    g_hWnd && (*reinterpret_cast<int*> (0x8D621C) != 0) && !IsIconic (g_hWnd);

    // Переключение меню по F9
    if (isGameActive) {
        static bool keyDown = false;
        bool isPressed      = ((GetAsyncKeyState (VK_F9) & 0x8000) != 0);
        if (isPressed && !keyDown) {
            g_ShowMenu = !g_ShowMenu;
            Log ("F9 нажата -> g_ShowMenu = %d", g_ShowMenu ? 1 : 0);
        }
        keyDown = isPressed;
    }

    // Не рисуем и не держим курсор, если игра свернута или устройство потеряно
    if (!g_ShowMenu || !isGameActive || coop != D3D_OK) {
        if (g_ImGuiInit) {
            ImGui::GetIO ().MouseDrawCursor = false;
        }
        return oPresent (pDevice, pSrcRect, pDestRect, hDestWindow, pDirtyRegion);
    }

    // Инициализация ImGui при первом открытии
    if (!g_ImGuiInit) {
        Log ("Инициализация ImGui (hWnd=0x%p, pDevice=0x%p)...", g_hWnd, pDevice);
        ImGui::CreateContext ();
        ImGuiIO& io    = ImGui::GetIO ();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        io.Fonts->AddFontFromFileTTF ("C:\\Windows\\Fonts\\arial.ttf", 15.0f,
        nullptr, io.Fonts->GetGlyphRangesCyrillic ());
        ImGui::StyleColorsDark ();

        ImGui_ImplWin32_Init (g_hWnd);
        ImGui_ImplDX9_Init (pDevice);
        g_ImGuiInit = true;
        Log ("ImGui успешно инициализирован");
    }

    if (!g_pStateBlock) {
        HRESULT sbHr = pDevice->CreateStateBlock (D3DSBT_ALL, &g_pStateBlock);
        if (FAILED (sbHr)) {
            Log ("!!! Ошибка CreateStateBlock: 0x%08X", static_cast<unsigned int> (sbHr));
        }
    }

    if (g_pStateBlock) {
        g_pStateBlock->Capture ();
        ImGui::GetIO ().MouseDrawCursor = true;

        ImGui_ImplDX9_NewFrame ();
        ImGui_ImplWin32_NewFrame ();
        ImGui::NewFrame ();

        // --- ТЕСТОВОЕ ОКНО ---
        ImGui::SetNextWindowSize (ImVec2 (360, 160), ImGuiCond_FirstUseEver);
        if (ImGui::Begin ("Present/Reset Test [F9]", &g_ShowMenu)) {
            ImGui::Text ("FPS: %.1f", ImGui::GetIO ().Framerate);
            ImGui::Text ("Device: 0x%p", pDevice);
            ImGui::Text ("StateBlock: 0x%p", g_pStateBlock);
        }
        ImGui::End ();
        // ---------------------

        ImGui::Render ();
        ImGui_ImplDX9_RenderDrawData (ImGui::GetDrawData ());
        g_pStateBlock->Apply ();
    }

    return oPresent (pDevice, pSrcRect, pDestRect, hDestWindow, pDirtyRegion);
}

// Пассивный логгер инициализации графики SA-MP (чтобы увидеть, когда перетирается vTable)
int __cdecl hkSampGraphicsInit () {
    static bool s_LoggedOnce = false;
    void* pDeviceBefore      = *reinterpret_cast<void**> (0xC97C28);

    if (!s_LoggedOnce && pDeviceBefore) {
        void** vtBefore = *reinterpret_cast<void***> (pDeviceBefore);
        char modResetBefore[64];
        GetModName (vtBefore[16], modResetBefore, sizeof (modResetBefore));
        Log ("[SAMP] ДО samp.dll + 0xC4790: 0xC97C28=0x%p | vTable[16] "
             "(Reset)=0x%p (%s)",
        pDeviceBefore, vtBefore[16], modResetBefore);
    }

    int res = oSampGraphicsInit ();

    if (!s_LoggedOnce && pDeviceBefore) {
        s_LoggedOnce       = true;
        void* pDeviceAfter = *reinterpret_cast<void**> (0xC97C28);
        void** vtOrigAfter = *reinterpret_cast<void***> (
        pDeviceBefore); // проверяем vTable оригинального девайса!
        char modResetAfter[64], modProxyDev[64];
        GetModName (vtOrigAfter[16], modResetAfter, sizeof (modResetAfter));
        GetModName (*reinterpret_cast<void***> (pDeviceAfter), modProxyDev,
        sizeof (modProxyDev));

        Log ("[SAMP] ПОСЛЕ samp.dll + 0xC4790: 0xC97C28 стал прокси=0x%p "
             "(vTable в %s) | В оригинальном девайсе (0x%p) vTable[16] (Reset) "
             "перезаписан на 0x%p (%s)!",
        pDeviceAfter, modProxyDev, pDeviceBefore, vtOrigAfter[16], modResetAfter);
    }

    return res;
}

// 4. Точка старта после инициализации игры (БЕЗ ФИКСА — ставит хуки сразу на текущую vTable)
bool __cdecl hkCGameInitialise (const char* datFile) {
    bool res               = oCGameInitialise (datFile);
    static bool s_InitDone = false;

    if (!s_InitDone) {
        s_InitDone  = true;
        HWND* pHwnd = *reinterpret_cast<HWND**> (0xC17054);
        g_hWnd      = pHwnd ? *pHwnd : nullptr;
        IDirect3DDevice9* pDevice = *reinterpret_cast<IDirect3DDevice9**> (0xC97C28);
        Log ("CGame::Initialise завершен: g_hWnd=0x%p, pDevice=0x%p", g_hWnd, pDevice);
        if (g_hWnd) {
            oWndProc = reinterpret_cast<WNDPROC> (SetWindowLongPtrA (
            g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR> (&hkWndProc)));
            Log ("WndProc установлен: oWndProc=0x%p", oWndProc);
        }
        if (pDevice) {
            void** vTable = *reinterpret_cast<void***> (pDevice);
            void* pResetFn = *(vTable + 16); // vTable[16] -> Reset (apphelp.dll)
            void* pPresentFn = *(vTable + 17); // vTable[17] -> Present (d3d9.dll)

            char modReset[64], modPresent[64];
            GetModName (pResetFn, modReset, sizeof (modReset));
            GetModName (pPresentFn, modPresent, sizeof (modPresent));

            MH_STATUS sReset =
            MH_CreateHook (pResetFn, &hkReset, reinterpret_cast<void**> (&oReset));
            MH_STATUS sPresent = MH_CreateHook (
            pPresentFn, &hkPresent, reinterpret_cast<void**> (&oPresent));
            MH_STATUS sEnable = MH_EnableHook (MH_ALL_HOOKS);

            Log ("D3D9 vTable хуки поставлены: Reset(0x%p [%s])=%d, "
                 "Present(0x%p [%s])=%d, Enable=%d",
            pResetFn, modReset, sReset, pPresentFn, modPresent, sPresent, sEnable);
        }
    }
    return res;
}
} // namespace
BOOL APIENTRY DllMain (HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls (hModule);
        Log ("=== Старт теста Present/Reset (БЕЗ ФИКСА) ===");
        if (MH_Initialize () == MH_OK) {
            // Хук на CGame::Initialise (0x53BC80 в GTA:SA 1.0 US)
            void* pCGameInit = reinterpret_cast<void*> (0x53BC80);
            if (MH_CreateHook (pCGameInit, &hkCGameInitialise,
                reinterpret_cast<void**> (&oCGameInitialise)) == MH_OK) {
                MH_EnableHook (pCGameInit);
            }
            // Пассивный хук на samp.dll + 0xC4790 (0.3.7-R1) только для логирования момента перезаписи
            HMODULE hSamp = GetModuleHandleA ("samp.dll");
            if (hSamp) {
                void* pSampGfx = reinterpret_cast<void*> (
                reinterpret_cast<uintptr_t> (hSamp) + 0xC4790);
                if (MH_CreateHook (pSampGfx, &hkSampGraphicsInit,
                    reinterpret_cast<void**> (&oSampGraphicsInit)) == MH_OK) {
                    MH_EnableHook (pSampGfx);
                }
            }
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        if (g_hWnd && oWndProc) {
            SetWindowLongPtrA (g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR> (oWndProc));
        }
        if (g_pStateBlock) {
            g_pStateBlock->Release ();
            g_pStateBlock = nullptr;
        }
        if (g_ImGuiInit) {
            ImGui_ImplDX9_Shutdown ();
            ImGui_ImplWin32_Shutdown ();
            ImGui::DestroyContext ();
        }
        MH_DisableHook (MH_ALL_HOOKS);
        MH_Uninitialize ();
    }
    return TRUE;
}