
# RIGHT HOOK CHAIN

# Исправление черного экрана при Alt+Tab в GTA SA / SA-MP (DirectX 9 + Dear ImGui)

## 1. Суть проблемы и архитектура слоев DirectX 9

При запуске **GTA San Andreas** с мультиплеером **SA-MP** в современных версиях Windows (10/11) в процессе формируется трехуровневая цепочка вызовов DirectX 9:

1. **Скрытый шим совместимости Windows (`apphelp.dll`):**
   Даже если в свойствах `gta_sa.exe` не включен режим совместимости, Windows автоматически применяет профиль из встроенной базы (`sysmain.sdb`). При старте игры (`CGame::Initialise`) системный шим `apphelp.dll` подменяет указатель `Reset` (`vTable[16]`) у стартового `IDirect3DDevice9` на собственную обертку, оставляя `Present` (`vTable[17]`) указывать на системный `d3d9.dll`.
2. **Прокси-объект мультиплеера (`samp.dll`):**
   Чуть позже инициализируется `samp.dll`. Он создает новый чистый экземпляр `IDirect3DDevice9` в обход `apphelp.dll`, оборачивает его в собственный класс **`CD3D9Device`** и перезаписывает глобальный указатель игры **`0xC97C28`** (`RwD3D9Device`).
3. **Общий машинный код `d3d9.dll`:**
   В COM-объектах DirectX 9 код методов `d3d9.dll` единый на весь процесс. Вызов `Present()` у нового внутреннего девайса `samp.dll` попадает в ту же функцию `d3d9.dll::CD3DBaseDevice::Present`, что и у стартового устройства.

---

## 2. Цепочка сбоя при сворачивании и разворачивании (`Alt+Tab`)

```text
Старт игры:   vTable[16] (Reset)   ──► apphelp.dll  [тут стоял старый hkReset]
              vTable[17] (Present) ──► d3d9.dll     [тут стоял старый hkPresent]

После SA-MP:  samp.dll::CD3D9Device::Reset() ──► d3d9.dll::Reset() (в обход apphelp.dll!)
```

1. **До `Alt+Tab` (`Present` работает):** `samp.dll` вызывает `innerDev->Present()`, который попадает в общий код `d3d9.dll::Present`. Меню ImGui рисуется и создает ресурсы в видеопамяти (`IDirect3DStateBlock9` и текстуры в `D3DPOOL_DEFAULT`).
2. **Момент `Alt+Tab` (`Reset` идет мимо хука):** При разворачивании окна `samp.dll` вызывает `CD3D9Device::Reset()`, который обращается напрямую к `d3d9.dll::Reset()`, минуя `apphelp.dll`. Хук `hkReset`, установленный на старте, **не вызывается ни разу**.
3. **Отказ драйвера (`D3DERR_INVALIDCALL`):** По правилам DirectX 9 перед вызовом `Reset()` все ресурсы в `D3DPOOL_DEFAULT` должны быть освобождены. Из-за того что `hkReset` не сработал, `StateBlock` и объекты ImGui остаются в видеопамяти. Системный `Reset()` возвращает ошибку.
4. **Остановка рендера (`Present` перестает вызываться):** Пока устройство не прошло успешный `Reset()`, игровой цикл RenderWare и `samp.dll` крутятся в ветке восстановления (`TestCooperativeLevel` -> `Reset`) и не доходят до вызова `Present()`. На экране остается черный фон.

---

## 3. Метод обхода и исправления

### 3.1. Динамическая перепривязка хуков D3D9 (`EnsureDeviceHooked`)
Вместо однократной установки хуков на старте игры плагин отслеживает глобальный указатель **`*reinterpret_cast<IDirect3DDevice9**>(0xC97C28)`**. Как только `samp.dll` подменяет стартовое устройство на свой прокси `CD3D9Device`, старые хуки снимаются и перевешиваются на `vTable[16]` и `vTable[17]` прокси-объекта `samp.dll`.
* В результате `hkReset` срабатывает **самым первым** на входе в `samp.dll`, освобождает `StateBlock` и ресурсы ImGui (`ImGui_ImplDX9_InvalidateDeviceObjects()`), и в `d3d9.dll` передается полностью очищенное устройство.

### 3.2. Универсальный перехват оконной процедуры (`SetWindowLongA/W`)
Чтобы блокировать клавиши чата и диалогов SA-MP (`T`, `F6`, `TAB`, `Esc`) без привязки к RVA-смещениям конкретной версии `samp.dll` (R1/R3/R4/R5):
* Перехватываются WinAPI-функции `SetWindowLongA` и `SetWindowLongW`.
* При каждом назначении новой `GWL_WNDPROC` для окна игры хук MinHook автоматически переносится на актуальную функцию `SubclassedWndProc` внутри `samp.dll`.

### 3.3. Блокировка ввода GTA SA без рывка камеры (`UpdatePads` + `SetCursorPos`)
* **`SetCursorPos`:** при открытом меню возвращает `TRUE` без вызова оригинала, запрещая игре центрировать курсор.
* **`CPad::UpdatePads` (`0x541DD0`):** оригинальная функция вызывается каждый кадр, чтобы драйвер `DirectInput8` вычитывал и очищал очередь относительных смещений мыши (иначе после закрытия меню камера резко дернется), но сразу после вызова обнуляются буферы `CPad::NewKeyState` (`0xB73190`), `CPad::NewMouseControllerState` (`0xB73418`) и `CPad::Pads[0].NewState` (`0xB73458`).

---

## 4. Минимальный рабочий код плагина (C++ / MinHook / ImGui)

```cpp
#include <windows.h>
#include <d3d9.h>
#include <cstdint>

#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx9.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
bool g_ShowMenu  = false;
bool g_ImGuiInit = false;

HWND g_hWnd                         = nullptr;
IDirect3DDevice9* g_HookedDevice    = nullptr;
IDirect3DStateBlock9* g_pStateBlock = nullptr;
void* g_HookedResetAddr             = nullptr;
void* g_HookedPresentAddr           = nullptr;
void* g_HookedWndProcPtr            = nullptr;

using Present_t         = HRESULT(APIENTRY*)(IDirect3DDevice9*, CONST RECT*, CONST RECT*, HWND, CONST RGNDATA*);
using Reset_t           = HRESULT(APIENTRY*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using CGameInitialise_t = bool(__cdecl*)(const char*);
using UpdatePads_t      = void(__cdecl*)();
using SetCursorPos_t    = BOOL(WINAPI*)(int, int);
using SetWindowLong_t   = LONG(WINAPI*)(HWND, int, LONG);

Present_t oPresent                 = nullptr;
Reset_t oReset                     = nullptr;
CGameInitialise_t oCGameInitialise = nullptr;
UpdatePads_t oUpdatePads           = nullptr;
SetCursorPos_t oSetCursorPos       = nullptr;
SetWindowLong_t oSetWindowLongA    = nullptr;
SetWindowLong_t oSetWindowLongW    = nullptr;
WNDPROC oSampWndProc               = nullptr;

bool IsMenuInputBlocked() {
    return g_ShowMenu && g_hWnd && (*reinterpret_cast<int*>(0x8D621C) != 0) &&
           !IsIconic(g_hWnd) && (GetForegroundWindow() == g_hWnd);
}

// 1. Очистка ресурсов ImGui перед сбросом устройства
HRESULT APIENTRY hkReset(IDirect3DDevice9* pDevice, D3DPRESENT_PARAMETERS* pPP) {
    if (g_pStateBlock) { g_pStateBlock->Release(); g_pStateBlock = nullptr; }
    if (g_ImGuiInit)   { ImGui_ImplDX9_InvalidateDeviceObjects(); }

    HRESULT hr = oReset(pDevice, pPP);

    if (SUCCEEDED(hr) && g_ImGuiInit) { ImGui_ImplDX9_CreateDeviceObjects(); }
    return hr;
}

// 2. Рендер ImGui в актуальном Present (GTA SA / SA-MP)
HRESULT APIENTRY hkPresent(IDirect3DDevice9* pDevice, CONST RECT* pSrc, CONST RECT* pDest, HWND hWnd, CONST RGNDATA* pDirty) {
    if (!pDevice || pDevice->TestCooperativeLevel() != D3D_OK)
        return oPresent(pDevice, pSrc, pDest, hWnd, pDirty);

    bool isLoaded  = (*reinterpret_cast<int*>(0x8D621C) != 0);
    bool isFocused = g_hWnd && !IsIconic(g_hWnd) && (GetForegroundWindow() == g_hWnd);

    if (isLoaded && isFocused) {
        static bool keyDown = false;
        bool pressed = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        if (pressed && !keyDown) g_ShowMenu = !g_ShowMenu;
        keyDown = pressed;
    }

    if (!g_ShowMenu || !isLoaded || !isFocused) {
        if (g_ImGuiInit) ImGui::GetIO().MouseDrawCursor = false;
        return oPresent(pDevice, pSrc, pDest, hWnd, pDirty);
    }

    if (!g_ImGuiInit) {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        io.Fonts->AddFontFromFileTTF("C:\Windows\Fonts\arial.ttf", 15.0f, nullptr, io.Fonts->GetGlyphRangesCyrillic());
        ImGui::StyleColorsDark();
        ImGui_ImplWin32_Init(g_hWnd);
        ImGui_ImplDX9_Init(pDevice);
        g_ImGuiInit = true;
    }

    if (!g_pStateBlock && FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &g_pStateBlock)))
        return oPresent(pDevice, pSrc, pDest, hWnd, pDirty);

    g_pStateBlock->Capture();
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0000000F);
    pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    pDevice->SetVertexShader(nullptr);
    pDevice->SetPixelShader(nullptr);

    ImGui::GetIO().MouseDrawCursor = true;
    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    ImGui::SetNextWindowSize(ImVec2(320, 140), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Menu [F9]", &g_ShowMenu)) {
        ImGui::Text("FPS: %.1f", ImGui::GetIO().Framerate);
    }
    ImGui::End();
    ImGui::Render();

    if (SUCCEEDED(pDevice->BeginScene())) {
        ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
        pDevice->EndScene();
    }

    g_pStateBlock->Apply();
    return oPresent(pDevice, pSrc, pDest, hWnd, pDirty);
}

// 3. Переключение хуков при подмене 0xC97C28 со стороны SA-MP
void EnsureDeviceHooked() {
    IDirect3DDevice9* curDev = *reinterpret_cast<IDirect3DDevice9**>(0xC97C28);
    if (!curDev || curDev == g_HookedDevice) return;

    if (g_ImGuiInit) {
        if (g_pStateBlock) { g_pStateBlock->Release(); g_pStateBlock = nullptr; }
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        g_ImGuiInit = false;
    }

    if (g_HookedResetAddr)   { MH_DisableHook(g_HookedResetAddr);   MH_RemoveHook(g_HookedResetAddr); }
    if (g_HookedPresentAddr) { MH_DisableHook(g_HookedPresentAddr); MH_RemoveHook(g_HookedPresentAddr); }

    void** vTable = *reinterpret_cast<void***>(curDev);
    if (MH_CreateHook(vTable[16], &hkReset,   reinterpret_cast<void**>(&oReset))   == MH_OK &&
        MH_CreateHook(vTable[17], &hkPresent, reinterpret_cast<void**>(&oPresent)) == MH_OK) {
        MH_EnableHook(vTable[16]);
        MH_EnableHook(vTable[17]);
        g_HookedDevice      = curDev;
        g_HookedResetAddr   = vTable[16];
        g_HookedPresentAddr = vTable[17];
    }
}

// 4. Перехват WndProc поверх SA-MP и блокировка ввода
LRESULT CALLBACK hkSampWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    EnsureDeviceHooked();

    if (IsMenuInputBlocked() && msg != WM_SYSKEYDOWN && msg != WM_SYSKEYUP && msg != WM_SYSCHAR && msg != WM_SYSCOMMAND) {
        ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam);
        if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) return TRUE;
        if ((msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR) && wParam != VK_F9) return TRUE;
    }
    return oSampWndProc(hWnd, msg, wParam, lParam);
}

void TryHookWndProc(HWND hWnd, int nIndex, LONG dwNewLong) {
    if (nIndex != GWL_WNDPROC || !dwNewLong) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    if (pid != GetCurrentProcessId()) return;

    void* target = reinterpret_cast<void*>(dwNewLong);
    if (target == g_HookedWndProcPtr || target == &hkSampWndProc) return;

    if (g_HookedWndProcPtr) {
        MH_DisableHook(g_HookedWndProcPtr);
        MH_RemoveHook(g_HookedWndProcPtr);
        g_HookedWndProcPtr = nullptr;
        oSampWndProc = nullptr;
    }

    if (MH_CreateHook(target, &hkSampWndProc, reinterpret_cast<void**>(&oSampWndProc)) == MH_OK) {
        MH_EnableHook(target);
        g_HookedWndProcPtr = target;
    }
}

LONG WINAPI hkSetWindowLongA(HWND hWnd, int idx, LONG val) { TryHookWndProc(hWnd, idx, val); return oSetWindowLongA(hWnd, idx, val); }
LONG WINAPI hkSetWindowLongW(HWND hWnd, int idx, LONG val) { TryHookWndProc(hWnd, idx, val); return oSetWindowLongW(hWnd, idx, val); }

// 5. Блокировка центрирования мыши и DirectInput в GTA SA
BOOL WINAPI hkSetCursorPos(int X, int Y) {
    return IsMenuInputBlocked() ? TRUE : oSetCursorPos(X, Y);
}

void __cdecl hkUpdatePads() {
    oUpdatePads();
    if (IsMenuInputBlocked()) {
        memset(reinterpret_cast<void*>(0xB73190), 0, 0x270);
        memset(reinterpret_cast<void*>(0xB73418), 0, 0x14);
        memset(reinterpret_cast<void*>(0xB73458), 0, 0x48);
    }
}

bool __cdecl hkCGameInitialise(const char* datFile) {
    bool res = oCGameInitialise(datFile);
    static bool s_Init = false;
    if (!s_Init) {
        s_Init = true;
        HWND* pHwnd = *reinterpret_cast<HWND**>(0xC17054);
        g_hWnd = pHwnd ? *pHwnd : nullptr;
        if (g_hWnd) {
            TryHookWndProc(g_hWnd, GWL_WNDPROC, GetWindowLongA(g_hWnd, GWL_WNDPROC));
        }
        EnsureDeviceHooked();
    }
    return res;
}
} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        if (MH_Initialize() == MH_OK) {
            MH_CreateHook(reinterpret_cast<void*>(0x53BC80), &hkCGameInitialise, reinterpret_cast<void**>(&oCGameInitialise));
            MH_CreateHook(reinterpret_cast<void*>(0x541DD0), &hkUpdatePads,      reinterpret_cast<void**>(&oUpdatePads));
            MH_CreateHookApi(L"user32.dll", "SetCursorPos",   &hkSetCursorPos,   reinterpret_cast<void**>(&oSetCursorPos));
            MH_CreateHookApi(L"user32.dll", "SetWindowLongA", &hkSetWindowLongA, reinterpret_cast<void**>(&oSetWindowLongA));
            MH_CreateHookApi(L"user32.dll", "SetWindowLongW", &hkSetWindowLongW, reinterpret_cast<void**>(&oSetWindowLongW));
            MH_EnableHook(MH_ALL_HOOKS);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        if (g_pStateBlock) { g_pStateBlock->Release(); }
        if (g_ImGuiInit)   { ImGui_ImplDX9_Shutdown(); ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext(); }
    }
    return TRUE;
}
```

---

## 5. Шпаргалка по отладке D3D9 в GTA SA / SA-MP

1. **Проверка владельца `vTable` в коде и Visual Studio:**
   * Через WinAPI: `GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, ...)` показывает, какому модулю (`apphelp.dll`, `d3d9.dll`, `samp.dll`) принадлежит адрес в `vTable[16]` и `vTable[17]`.
   * В окне **Watch** Visual Studio: выражение `(*(void***)(*(void**)0xC97C28))[16]` отображает актуальный адрес `Reset` и имя загруженного модуля рядом с ним.
2. **Tracepoints в Visual Studio (для полноэкранного режима):**
   * Чтобы не замораживать эксклюзивный полноэкранный режим обычным брейкпоинтом, используйте **Actions -> Log a message to Output Window** (с галочкой *Continue code execution*), например: `SA-MP Reset target = {(void*)*(int*)($ecx+0x40)}`, и смотрите вывод в `Output -> Debug`.
3. **PIX for Windows (DirectX SDK June 2010):**
   * Для запуска SA-MP указывайте `samp.exe` с аргументами (`127.0.0.1:7777`) и параметром **`Skip 1 processes before gathering`**.
   * Вкладка **Objects** (фильтр `Pool = Default` и `Status = Live` перед вызовом `Reset`) позволяет выявить неочищенные ресурсы, вызывающие `D3DERR_INVALIDCALL`.
   * *Примечание:* сам PIX оборачивает `d3d9.dll` своим прокси, из-за чего шим `apphelp.dll` при запуске под PIX не активируется.