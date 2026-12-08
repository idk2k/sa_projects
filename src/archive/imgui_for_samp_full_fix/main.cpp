#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <d3d9.h>
#include <windows.h>

#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler (HWND hWnd,
UINT msg,
WPARAM wParam,
LPARAM lParam);

namespace {
bool g_ShowMenu  = false;
bool g_ImGuiInit = false;

HWND g_hWnd                         = nullptr;
IDirect3DDevice9* g_InitialDevice   = nullptr;
IDirect3DStateBlock9* g_pStateBlock = nullptr;
FILE* g_LogFile                     = nullptr;

uint64_t g_FrameId    = 0;
int g_TraceFramesLeft = 0;

using Present_t = HRESULT (
APIENTRY*) (IDirect3DDevice9*, CONST RECT*, CONST RECT*, HWND, CONST RGNDATA*);
Present_t oPresent = nullptr;

using Reset_t = HRESULT (APIENTRY*) (IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
Reset_t oReset = nullptr;

using MainWndProc_t        = LRESULT (CALLBACK*) (HWND, UINT, WPARAM, LPARAM);
MainWndProc_t oMainWndProc = nullptr;

using CGameInitialise_t            = bool (__cdecl*) (const char*);
CGameInitialise_t oCGameInitialise = nullptr;

void Log (const char* fmt, ...) {
    if (!g_LogFile) {
        fopen_s (&g_LogFile, "d3d9_debug.log", "w");
    }
    if (!g_LogFile)
        return;

    char msg[512];
    va_list args;
    va_start (args, fmt);
    vsnprintf (msg, sizeof (msg), fmt, args);
    va_end (args);

    char line[640];
    snprintf (line, sizeof (line), "[%08lu | F:%llu | TID:%lu] %s\n",
    GetTickCount (), g_FrameId, GetCurrentThreadId (), msg);

    fputs (line, g_LogFile);
    fflush (g_LogFile);
}

void TriggerTrace (int frames, const char* reason) {
    if (frames > g_TraceFramesLeft) {
        g_TraceFramesLeft = frames;
    }
    Log ("=== [TRACE START: %s] (следующие %d кадров) ===", reason, frames);
}

const char* GetModuleNameByAddress (void* addr, char* outBuf, size_t bufSize) {
    HMODULE hMod = nullptr;
    if (GetModuleHandleExA (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR> (addr), &hMod) &&
    hMod) {
        GetModuleFileNameA (hMod, outBuf, static_cast<DWORD> (bufSize));
        // Оставляем только имя файла без полного пути
        const char* fileName = strrchr (outBuf, '\\');
        return fileName ? (fileName + 1) : outBuf;
    }
    return "UNKNOWN";
}

const char* HrToStr (HRESULT hr) {
    switch (hr) {
    case D3D_OK: return "D3D_OK";
    case D3DERR_DEVICELOST: return "DEVICELOST";
    case D3DERR_DEVICENOTRESET: return "DEVICENOTRESET";
    case D3DERR_DRIVERINTERNALERROR: return "DRIVERINTERNALERROR";
    case D3DERR_INVALIDCALL: return "INVALIDCALL";
    default: return "OTHER";
    }
}

void DumpDeviceState (IDirect3DDevice9* pDevice, const char* stage) {
    if (g_TraceFramesLeft <= 0)
        return;

    IDirect3DSurface9* pBB = nullptr;
    IDirect3DSurface9* pRT = nullptr;
    pDevice->GetBackBuffer (0, 0, D3DBACKBUFFER_TYPE_MONO, &pBB);
    pDevice->GetRenderTarget (0, &pRT);

    D3DSURFACE_DESC bbDesc{};
    if (pBB)
        pBB->GetDesc (&bbDesc);

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport (&vp);

    DWORD colorWrite = 0, zEnable = 0, scissor = 0;
    pDevice->GetRenderState (D3DRS_COLORWRITEENABLE, &colorWrite);
    pDevice->GetRenderState (D3DRS_ZENABLE, &zEnable);
    pDevice->GetRenderState (D3DRS_SCISSORTESTENABLE, &scissor);

    IDirect3DVertexShader9* pVS = nullptr;
    IDirect3DPixelShader9* pPS  = nullptr;
    pDevice->GetVertexShader (&pVS);
    pDevice->GetPixelShader (&pPS);

    Log ("  [%s] Dev=0x%p (init=0x%p) | BB=0x%p (%ux%u fmt=%d) | RT=0x%p "
         "(match=%d) | VP=%lux%lu | CWE=0x%lX Z=%lu Scis=%lu | VS=0x%p PS=0x%p",
    stage, pDevice, g_InitialDevice, pBB, bbDesc.Width, bbDesc.Height,
    bbDesc.Format, pRT, (pBB == pRT) ? 1 : 0, vp.Width, vp.Height, colorWrite,
    zEnable, scissor, pVS, pPS);

    if (pVS)
        pVS->Release ();
    if (pPS)
        pPS->Release ();
    if (pRT)
        pRT->Release ();
    if (pBB)
        pBB->Release ();
}


HRESULT APIENTRY hkReset (IDirect3DDevice9* pDevice, D3DPRESENT_PARAMETERS* pPP) {
    TriggerTrace (15, "hkReset");
    Log (">>> hkReset ДО: Dev=0x%p, Windowed=%d, %ux%u, fmt=%d, SwapEffect=%d",
    pDevice, pPP ? pPP->Windowed : -1, pPP ? pPP->BackBufferWidth : 0,
    pPP ? pPP->BackBufferHeight : 0, pPP ? pPP->BackBufferFormat : 0,
    pPP ? pPP->SwapEffect : 0);

    if (g_pStateBlock) {
        g_pStateBlock->Release ();
        g_pStateBlock = nullptr;
        Log ("    StateBlock освобожден");
    }

    if (g_ImGuiInit) {
        ImGui_ImplDX9_InvalidateDeviceObjects ();
        Log ("    ImGui InvalidateDeviceObjects выполнен");
    }

    HRESULT hr = oReset (pDevice, pPP);
    Log ("<<< hkReset ПОСЛЕ: hr=0x%08X (%s) | Windowed=%d, %ux%u", (unsigned)hr,
    HrToStr (hr), pPP ? pPP->Windowed : -1, pPP ? pPP->BackBufferWidth : 0,
    pPP ? pPP->BackBufferHeight : 0);

    if (SUCCEEDED (hr) && g_ImGuiInit) {
        bool ok = ImGui_ImplDX9_CreateDeviceObjects ();
        Log ("    ImGui CreateDeviceObjects -> %d", ok ? 1 : 0);
    }

    return hr;
}


IDirect3DDevice9* g_HookedDevice = nullptr;
void* g_HookedResetAddr          = nullptr;
void* g_HookedPresentAddr        = nullptr;
WNDPROC oWndProc                 = nullptr;
void EnsureDeviceHooked ();


LRESULT CALLBACK hkWndProc (HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    EnsureDeviceHooked ();
    switch (msg) {
    case WM_ACTIVATE:
        Log ("WndProc: WM_ACTIVATE wParam=0x%X (minimized=%d)", LOWORD (wParam),
        HIWORD (wParam));
        TriggerTrace (12, "WM_ACTIVATE");
        break;
    case WM_ACTIVATEAPP:
        Log ("WndProc: WM_ACTIVATEAPP active=%d", (int)wParam);
        TriggerTrace (12, "WM_ACTIVATEAPP");
        break;
    case WM_SIZE:
        Log ("WndProc: WM_SIZE type=%u (%ux%u)", (unsigned)wParam,
        LOWORD (lParam), HIWORD (lParam));
        TriggerTrace (10, "WM_SIZE");
        break;
    case WM_DISPLAYCHANGE:
        Log ("WndProc: WM_DISPLAYCHANGE bpp=%u (%ux%u)", (unsigned)wParam,
        LOWORD (lParam), HIWORD (lParam));
        TriggerTrace (10, "WM_DISPLAYCHANGE");
        break;
    }
    bool isGameActive = (*reinterpret_cast<int*> (0x8D621C) != 0) && !IsIconic (hWnd);

    if (g_ShowMenu && isGameActive) {
        if (msg != WM_SYSKEYDOWN && msg != WM_SYSKEYUP && msg != WM_SYSCHAR &&
        msg != WM_SYSCOMMAND) {
            // Сначала отдаём событие в ImGui
            if (ImGui_ImplWin32_WndProcHandler (hWnd, msg, wParam, lParam)) {
                return TRUE;
            }

            // Если ImGui сам не поглотил сообщение (например, клик мимо окна
            // ImGui): Блокируем мышь, чтобы клик мимо окна не ушёл в SA-MP
            if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) {
                return DefWindowProcA (hWnd, msg, wParam, lParam);
            }

            // Блокируем все клавиши (включая T, F6, TAB, Esc), кроме F9
            if ((msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR) && wParam != VK_F9) {
                return TRUE;
            }
        }
    }

    return CallWindowProcA (oWndProc, hWnd, msg, wParam, lParam);
}

HRESULT APIENTRY hkPresent (IDirect3DDevice9* pDevice,
CONST RECT* pSrcRect,
CONST RECT* pDestRect,
HWND hDestWindow,
CONST RGNDATA* pDirtyRegion) {
    g_FrameId++;

    static HRESULT s_LastCoop = D3D_OK;
    HRESULT coop              = pDevice->TestCooperativeLevel ();
    if (coop != s_LastCoop) {
        Log ("CoopLevel изменился: 0x%08X (%s) -> 0x%08X (%s)", (unsigned)s_LastCoop,
        HrToStr (s_LastCoop), (unsigned)coop, HrToStr (coop));
        TriggerTrace (12, "CoopLevel Change");
        s_LastCoop = coop;
    }

    bool isGameLoaded = (*reinterpret_cast<int*> (0x8D621C) != 0);
    bool isIconic     = g_hWnd ? (IsIconic (g_hWnd) != 0) : true;
    bool isForeground = g_hWnd ? (GetForegroundWindow () == g_hWnd) : false;
    bool isGameActive = isGameLoaded && !isIconic && isForeground;

    if (g_TraceFramesLeft > 0) {
        Log ("--- Present Кадр: coop=%s | loaded=%d iconic=%d fg=%d "
             "showMenu=%d imguiInit=%d ---",
        HrToStr (coop), isGameLoaded, isIconic, isForeground, g_ShowMenu, g_ImGuiInit);
        DumpDeviceState (pDevice, "ДО ImGui");
    }

    if (isGameActive) {
        static bool keyDown = false;
        bool isPressed      = ((GetAsyncKeyState (VK_F9) & 0x8000) != 0);
        if (isPressed && !keyDown) {
            g_ShowMenu = !g_ShowMenu;
            TriggerTrace (5, g_ShowMenu ? "F9 -> OPEN" : "F9 -> CLOSE");
        }
        keyDown = isPressed;
    }

    if (!g_ShowMenu || !isGameActive || coop != D3D_OK) {
        if (g_ImGuiInit) {
            ImGui::GetIO ().MouseDrawCursor = false;
        }
        if (g_TraceFramesLeft > 0) {
            Log ("  [SKIP] ImGui пропущен (show=%d, active=%d, coop=%s)",
            g_ShowMenu, isGameActive, HrToStr (coop));
            g_TraceFramesLeft--;
        }
        return oPresent (pDevice, pSrcRect, pDestRect, hDestWindow, pDirtyRegion);
    }

    if (!g_ImGuiInit) {
        Log ("Инициализация ImGui (hWnd=0x%p, Dev=0x%p)...", g_hWnd, pDevice);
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
        Log ("ImGui инициализирован");
    }

    if (!g_pStateBlock) {
        HRESULT sbHr = pDevice->CreateStateBlock (D3DSBT_ALL, &g_pStateBlock);
        Log ("CreateStateBlock -> hr=0x%08X (ptr=0x%p)", (unsigned)sbHr, g_pStateBlock);
    }

    if (g_pStateBlock) {
        g_pStateBlock->Capture ();

        ImGui::GetIO ().MouseDrawCursor = true;
        ImGui_ImplDX9_NewFrame ();
        ImGui_ImplWin32_NewFrame ();
        ImGui::NewFrame ();

        ImGui::SetNextWindowSize (ImVec2 (360, 160), ImGuiCond_FirstUseEver);
        if (ImGui::Begin ("Present/Reset Test [F9]", &g_ShowMenu)) {
            ImGui::Text ("FPS: %.1f | Frame: %llu", ImGui::GetIO ().Framerate, g_FrameId);
            ImGui::Text ("Device: 0x%p", pDevice);
            ImGui::Text ("StateBlock: 0x%p", g_pStateBlock);
        }
        ImGui::End ();

        ImGui::Render ();

        HRESULT hrBegin = pDevice->BeginScene ();
        ImGui_ImplDX9_RenderDrawData (ImGui::GetDrawData ());
        HRESULT hrEnd = pDevice->EndScene ();

        g_pStateBlock->Apply ();

        if (g_TraceFramesLeft > 0) {
            Log ("  [DRAW] BeginScene=%s, EndScene=%s, Vtx=%d, Idx=%d",
            HrToStr (hrBegin), HrToStr (hrEnd), ImGui::GetDrawData ()->TotalVtxCount,
            ImGui::GetDrawData ()->TotalIdxCount);
            DumpDeviceState (pDevice, "ПОСЛЕ ImGui");
        }
    }

    if (g_TraceFramesLeft > 0) {
        g_TraceFramesLeft--;
    }

    return oPresent (pDevice, pSrcRect, pDestRect, hDestWindow, pDirtyRegion);
}

void EnsureDeviceHooked () {
    IDirect3DDevice9* curDev = *reinterpret_cast<IDirect3DDevice9**> (0xC97C28);
    if (!curDev || curDev == g_HookedDevice) {
        return;
    }

    if (g_HookedDevice != nullptr) {
        IDirect3DDevice9* innerDev = *reinterpret_cast<IDirect3DDevice9**> (
        reinterpret_cast<uintptr_t> (curDev) + 0x4);

        if (innerDev) {
            void** innerVTable = *reinterpret_cast<void***> (innerDev);
            char modInnerReset[MAX_PATH]{};
            const char* innerResetOwner = GetModuleNameByAddress (
            innerVTable[16], modInnerReset, sizeof (modInnerReset));

            Log ("Внутри SA-MP (innerDev=0x%p): Reset = %s (0x%p) | Старый хук "
                 "был на = 0x%p",
            innerDev, innerResetOwner, innerVTable[16], g_HookedResetAddr);
        }
    }


    // 1. Выгружаем ImGui со старого устройства
    if (g_ImGuiInit) {
        if (g_pStateBlock) {
            g_pStateBlock->Release ();
            g_pStateBlock = nullptr;
        }
        ImGui_ImplDX9_Shutdown ();
        ImGui_ImplWin32_Shutdown ();
        ImGui::DestroyContext ();
        g_ImGuiInit = false;
    }

    // 2. Снимаем старые хуки Reset/Present
    if (g_HookedResetAddr) {
        MH_DisableHook (g_HookedResetAddr);
        MH_RemoveHook (g_HookedResetAddr);
        g_HookedResetAddr = nullptr;
        oReset            = nullptr;
    }
    if (g_HookedPresentAddr) {
        MH_DisableHook (g_HookedPresentAddr);
        MH_RemoveHook (g_HookedPresentAddr);
        g_HookedPresentAddr = nullptr;
        oPresent            = nullptr;
    }

    // 3. Вешаем хуки на актуальное устройство (прокси SA-MP)
    void** vTable    = *reinterpret_cast<void***> (curDev);
    void* newReset   = vTable[16];
    void* newPresent = vTable[17];

    if (MH_CreateHook (newReset, &hkReset, reinterpret_cast<void**> (&oReset)) == MH_OK &&
    MH_CreateHook (newPresent, &hkPresent, reinterpret_cast<void**> (&oPresent)) == MH_OK) {
        MH_EnableHook (newReset);
        MH_EnableHook (newPresent);

        char modReset[MAX_PATH]{};
        char modPresent[MAX_PATH]{};
        const char* resetOwner =
        GetModuleNameByAddress (newReset, modReset, sizeof (modReset));
        const char* presentOwner =
        GetModuleNameByAddress (newPresent, modPresent, sizeof (modPresent));

        Log (
        "Переключили хуки на Device=0x%p [Reset=%s (0x%p), Present=%s (0x%p)]",
        curDev, resetOwner, newReset, presentOwner, newPresent);


        g_HookedDevice      = curDev;
        g_HookedResetAddr   = newReset;
        g_HookedPresentAddr = newPresent;
    }
}


using SetCursorPos_t         = BOOL (WINAPI*) (int X, int Y);
SetCursorPos_t oSetCursorPos = nullptr;

BOOL WINAPI hkSetCursorPos (int X, int Y) {
    // Пока меню открыто и игра в фокусе — запрещаем игре перемещать курсор в центр
    if (g_ShowMenu && g_hWnd && !IsIconic (g_hWnd) && (GetForegroundWindow () == g_hWnd)) {
        return TRUE;
    }
    return oSetCursorPos (X, Y);
}

// CPad::UpdatePads (0x541DD0) — строго __cdecl без аргументов!
using UpdatePads_t       = void (__cdecl*) ();
UpdatePads_t oUpdatePads = nullptr;

void __cdecl hkUpdatePads () {
    // ВСЕГДА вызываем оригинал, чтобы DirectInput8 вычитывал и очищал очередь движений мыши!
    oUpdatePads ();

    if (g_ShowMenu && g_hWnd && !IsIconic (g_hWnd) && (GetForegroundWindow () == g_hWnd)) {
        // Обнуляем уже считанные данные, чтобы камера и персонаж стояли на месте
        memset (reinterpret_cast<void*> (0xB73190), 0, 0x270); // CPad::NewKeyState
        memset (reinterpret_cast<void*> (0xB73418), 0, 0x14); // CPad::NewMouseControllerState
        memset (reinterpret_cast<void*> (0xB73458), 0, 0x48); // CPad::Pads[0].NewState
    }
}


using DispatchMessageA_t             = LRESULT (WINAPI*) (const MSG* lpMsg);
DispatchMessageA_t oDispatchMessageA = nullptr;

using DispatchMessageW_t             = LRESULT (WINAPI*) (const MSG* lpMsg);
DispatchMessageW_t oDispatchMessageW = nullptr;

bool HandleImGuiMessage (const MSG* lpMsg) {
    if (!lpMsg || !g_ShowMenu || !g_hWnd || lpMsg->hwnd != g_hWnd) {
        return false;
    }

    bool isGameActive = (*reinterpret_cast<int*> (0x8D621C) != 0) && !IsIconic (g_hWnd);
    if (!isGameActive) {
        return false;
    }

    UINT msg = lpMsg->message;

    // 1. Все мышиные сообщения: отдаём в ImGui и НЕ пускаем в игру/SA-MP
    if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) {
        ImGui_ImplWin32_WndProcHandler (lpMsg->hwnd, msg, lpMsg->wParam, lpMsg->lParam);
        return true;
    }

    // 2. Клавиатура (кроме F9 и системных Alt+Tab): отдаём в ImGui и НЕ пускаем в SA-MP/игру
    if ((msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR) && lpMsg->wParam != VK_F9) {
        ImGui_ImplWin32_WndProcHandler (lpMsg->hwnd, msg, lpMsg->wParam, lpMsg->lParam);
        return true;
    }

    return false;
}

LRESULT WINAPI hkDispatchMessageA (const MSG* lpMsg) {
    if (HandleImGuiMessage (lpMsg)) {
        return 0;
    }
    return oDispatchMessageA (lpMsg);
}

LRESULT WINAPI hkDispatchMessageW (const MSG* lpMsg) {
    if (HandleImGuiMessage (lpMsg)) {
        return 0;
    }
    return oDispatchMessageW (lpMsg);
}


WNDPROC oSampWndProc     = nullptr;
void* g_HookedWndProcPtr = nullptr;

// 1. Наш хук на оконную процедуру SA-MP (ставится автоматически в момент её регистрации)
LRESULT CALLBACK hkSampWndProc (HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    EnsureDeviceHooked ();

    switch (msg) {
    case WM_ACTIVATE:
        Log ("WndProc: WM_ACTIVATE wParam=0x%X (minimized=%d)", LOWORD (wParam),
        HIWORD (wParam));
        TriggerTrace (12, "WM_ACTIVATE");
        break;
    case WM_ACTIVATEAPP:
        Log ("WndProc: WM_ACTIVATEAPP active=%d", (int)wParam);
        TriggerTrace (12, "WM_ACTIVATEAPP");
        break;
    case WM_SIZE:
        Log ("WndProc: WM_SIZE type=%u (%ux%u)", (unsigned)wParam,
        LOWORD (lParam), HIWORD (lParam));
        TriggerTrace (10, "WM_SIZE");
        break;
    case WM_DISPLAYCHANGE:
        Log ("WndProc: WM_DISPLAYCHANGE bpp=%u (%ux%u)", (unsigned)wParam,
        LOWORD (lParam), HIWORD (lParam));
        TriggerTrace (10, "WM_DISPLAYCHANGE");
        break;
    }

    bool isGameActive = (*reinterpret_cast<int*> (0x8D621C) != 0) && !IsIconic (hWnd);

    if (g_ShowMenu && isGameActive) {
        if (msg != WM_SYSKEYDOWN && msg != WM_SYSKEYUP && msg != WM_SYSCHAR &&
        msg != WM_SYSCOMMAND) {
            ImGui_ImplWin32_WndProcHandler (hWnd, msg, wParam, lParam);

            // Блокируем мышь от попадания в SA-MP и GTA SA
            if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) {
                return TRUE;
            }

            // Блокируем клавиатуру (T, F6, TAB, Esc, символы) до того, как их увидит samp.dll
            if ((msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR) && wParam != VK_F9) {
                return TRUE;
            }
        }
    }

    return oSampWndProc (hWnd, msg, wParam, lParam);
}

// 2. Вспомогательная функция установки хука на переданный WndProc
void TryHookWndProc (HWND hWnd, int nIndex, LONG dwNewLong) {
    // GWL_WNDPROC == -4; проверяем, что окно принадлежит нашему процессу
    if (nIndex != GWL_WNDPROC || !dwNewLong || g_HookedWndProcPtr != nullptr) {
        return;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId (hWnd, &pid);
    if (pid != GetCurrentProcessId ()) {
        return;
    }

    void* target = reinterpret_cast<void*> (dwNewLong);
    if (MH_CreateHook (target, &hkSampWndProc,
        reinterpret_cast<void**> (&oSampWndProc)) == MH_OK) {
        MH_EnableHook (target);
        g_HookedWndProcPtr = target;
    }
}

// 3. Перехват SetWindowLongA и SetWindowLongW
using SetWindowLong_t           = LONG (WINAPI*) (HWND, int, LONG);
SetWindowLong_t oSetWindowLongA = nullptr;
SetWindowLong_t oSetWindowLongW = nullptr;

LONG WINAPI hkSetWindowLongA (HWND hWnd, int nIndex, LONG dwNewLong) {
    TryHookWndProc (hWnd, nIndex, dwNewLong);
    return oSetWindowLongA (hWnd, nIndex, dwNewLong);
}

LONG WINAPI hkSetWindowLongW (HWND hWnd, int nIndex, LONG dwNewLong) {
    TryHookWndProc (hWnd, nIndex, dwNewLong);
    return oSetWindowLongW (hWnd, nIndex, dwNewLong);
}


bool __cdecl hkCGameInitialise (const char* datFile) {
    bool res = oCGameInitialise (datFile);

    static bool s_InitDone = false;
    if (!s_InitDone) {
        s_InitDone = true;

        HWND* pHwnd = *reinterpret_cast<HWND**> (0xC17054);
        g_hWnd      = pHwnd ? *pHwnd : nullptr;

        MH_STATUS sSetPos = MH_CreateHookApi (L"user32.dll", "SetCursorPos",
        &hkSetCursorPos, reinterpret_cast<void**> (&oSetCursorPos));
        MH_STATUS sPads   = MH_CreateHook (reinterpret_cast<void*> (0x541DD0),
          &hkUpdatePads, reinterpret_cast<void**> (&oUpdatePads));
        MH_CreateHookApi (L"user32.dll", "SetWindowLongA", &hkSetWindowLongA,
        reinterpret_cast<void**> (&oSetWindowLongA));
        MH_CreateHookApi (L"user32.dll", "SetWindowLongW", &hkSetWindowLongW,
        reinterpret_cast<void**> (&oSetWindowLongW));
        MH_EnableHook (MH_ALL_HOOKS);


        MH_STATUS all = MH_EnableHook (MH_ALL_HOOKS);
        Log ("Хуки установлены: | SetCursorPos=%d | UpdatePads=%d "
             "| Enable=%d",
        sSetPos, sPads, all);


        EnsureDeviceHooked (); // <-- ставит первичные хуки на текущее устройство
    }

    return res;
}
} // namespace
BOOL APIENTRY DllMain (HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls (hModule);
        Log ("=== Старт теста Present/Reset ===");
        MH_STATUS initStatus = MH_Initialize ();
        if (initStatus == MH_OK) {
            void* target      = reinterpret_cast<void*> (0x53BC80);
            MH_STATUS createS = MH_CreateHook (target, &hkCGameInitialise,
            reinterpret_cast<void**> (&oCGameInitialise));
            MH_STATUS enableS = MH_EnableHook (target);
            Log ("Хук CGame::Initialise (0x53BC80): create=%d, enable=%d", createS, enableS);
        } else {
            Log ("!!! Ошибка MH_Initialize: %d", initStatus);
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        Log ("=== Выгрузка плагина (DLL_PROCESS_DETACH) ===");
        MH_DisableHook (MH_ALL_HOOKS);
        MH_Uninitialize ();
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
        if (g_LogFile) {
            fclose (g_LogFile);
            g_LogFile = nullptr;
        }
        if (oWndProc && g_hWnd) {
            SetWindowLongPtrA (g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR> (oWndProc));
            oWndProc = nullptr;
        }
    }
    return TRUE;
}