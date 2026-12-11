#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <vector>
#include <string>
#include <array>
#include <algorithm>
#include "MinHook.h"

struct RpAtomic
{
    void *object;                // +0x00
    void *parentFrame;           // +0x04
    std::array<uint8_t, 52> pad; // +0x08 .. 0x3B
    void *clump;                 // +0x3C (RpClump*)
};

struct CRGBA
{
    uint8_t r, g, b, a;
};

// --- Функции движка GTA SA 1.0 US ---
using RwD3D9SetRenderState_t = int(__cdecl *)(uint32_t state, uint32_t value);
auto RwD3D9SetRenderState = reinterpret_cast<RwD3D9SetRenderState_t>(0x7FC2D0);

using RwD3D9SetTextureStageState_t = int(__cdecl *)(uint32_t stage, uint32_t type, uint32_t value);
auto RwD3D9SetTextureStageState = reinterpret_cast<RwD3D9SetTextureStageState_t>(0x7FC340);

using RwD3D9SetTexture_t = int(__cdecl *)(void *texture, uint32_t stage);
auto RwD3D9SetTexture = reinterpret_cast<RwD3D9SetTexture_t>(0x7FDE70);

using FindPlayerVehicle_t = void *(__cdecl *)(int playerIndex, bool includeRemote);
auto FindPlayerVehicle = reinterpret_cast<FindPlayerVehicle_t>(0x56E0D0);

// Точные адреса CFont из вашей базы IDA
using CFontSetScale_t = void(__cdecl *)(float w, float h);
auto CFont_SetScale = reinterpret_cast<CFontSetScale_t>(0x719380);

using CFontSetColor_t = void(__cdecl *)(CRGBA color);
auto CFont_SetColor = reinterpret_cast<CFontSetColor_t>(0x719430);

using CFontSetFontStyle_t = void(__cdecl *)(uint8_t style);
auto CFont_SetFontStyle = reinterpret_cast<CFontSetFontStyle_t>(0x719490);

using CFontSetWrapx_t = void(__cdecl *)(float value);
auto CFont_SetWrapx = reinterpret_cast<CFontSetWrapx_t>(0x7194D0);

using CFontSetCentreSize_t = void(__cdecl *)(float value);
auto CFont_SetCentreSize = reinterpret_cast<CFontSetCentreSize_t>(0x7194E0);

using CFontSetRightJustifyWrap_t = void(__cdecl *)(float value);
auto CFont_SetRightJustifyWrap = reinterpret_cast<CFontSetRightJustifyWrap_t>(0x7194F0);

using CFontSetDropShadowPosition_t = void(__cdecl *)(int16_t pos);
auto CFont_SetDropShadowPosition = reinterpret_cast<CFontSetDropShadowPosition_t>(0x719570);

using CFontSetProportional_t = void(__cdecl *)(uint8_t on);
auto CFont_SetProportional = reinterpret_cast<CFontSetProportional_t>(0x7195B0);

using CFontSetBackground_t = void(__cdecl *)(uint8_t enable, uint8_t includeWrap);
auto CFont_SetBackground = reinterpret_cast<CFontSetBackground_t>(0x7195C0);

using CFontSetJustify_t = void(__cdecl *)(uint8_t on);
auto CFont_SetJustify = reinterpret_cast<CFontSetJustify_t>(0x719600);

using CFontSetOrientation_t = void(__cdecl *)(uint8_t align);
auto CFont_SetOrientation = reinterpret_cast<CFontSetOrientation_t>(0x719610);

using CFontPrintString_t = void(__cdecl *)(float x, float y, const char *text);
auto CFont_PrintString = reinterpret_cast<CFontPrintString_t>(0x71A700);

void *GetVehicleClump(void *vehicle)
{
    if (!vehicle)
        return nullptr;
    return *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(vehicle) + 0x18);
}

const char *GetFrameName(void *frame)
{
    if (!frame)
        return "unnamed";
    const char *name = reinterpret_cast<const char *>(reinterpret_cast<uintptr_t>(frame) + 0xAC);
    return (name && *name != '\0') ? name : "unnamed";
}

// --- Состояние инспектора ---
struct AtomicEntry
{
    RpAtomic *atomic;
    std::string name;
};

std::vector<AtomicEntry> g_CarAtomics;
int g_SelectedIndex = 0;
bool g_InspectorEnabled = true;

RpAtomic *g_TargetAtomic = nullptr;
bool g_HighlightCurrentAtomic = false;

void RegisterCarAtomic(RpAtomic *atomic)
{
    if (!atomic)
        return;
    for (const auto &entry : g_CarAtomics)
    {
        if (entry.atomic == atomic)
            return;
    }
    g_CarAtomics.push_back({atomic, GetFrameName(atomic->parentFrame)});
}

bool IsMyCarAtomic(RpAtomic *atomic)
{
    if (!g_InspectorEnabled || !atomic)
        return false;
    void *playerVeh = FindPlayerVehicle(-1, false);
    void *playerClump = GetVehicleClump(playerVeh);
    return (playerClump && atomic->clump == playerClump);
}

// --- 1. Хук на AtomicDefaultRenderCallBack (0x7491C0) ---
// Сюда попадают АБСОЛЮТНО ВСЕ детали машины: кузов, стёкла из очереди, колёса и т.д.
using AtomicRenderCB_t = RpAtomic *(__cdecl *)(RpAtomic * atomic);
AtomicRenderCB_t Orig_AtomicDefaultRenderCallBack = nullptr;

RpAtomic *__cdecl Hook_AtomicDefaultRenderCallBack(RpAtomic *atomic)
{
    if (IsMyCarAtomic(atomic))
    {
        RegisterCarAtomic(atomic);

        if (atomic == g_TargetAtomic)
        {
            g_HighlightCurrentAtomic = true;
            RpAtomic *res = Orig_AtomicDefaultRenderCallBack(atomic);
            g_HighlightCurrentAtomic = false;
            return res;
        }
    }
    return Orig_AtomicDefaultRenderCallBack(atomic);
}

// --- 2. Хук на _rwD3D9DrawIndexedPrimitive (0x7FA320) ---
// Самый низкий уровень рендера: рисуем геометрию штатно, а вторым проходом накладываем ярко-красную сетку
using DrawIndexedPrimitive_t = HRESULT(__cdecl *)(
    uint32_t primType, int32_t baseVertexIndex, uint32_t minIndex,
    uint32_t numVertices, uint32_t startIndex, uint32_t primCount);
DrawIndexedPrimitive_t Orig_DrawIndexedPrimitive = nullptr;

HRESULT __cdecl Hook_DrawIndexedPrimitive(
    uint32_t primType, int32_t baseVertexIndex, uint32_t minIndex,
    uint32_t numVertices, uint32_t startIndex, uint32_t primCount)
{
    // 1. Первый проход: деталь рисуется полностью как в оригинальной игре
    HRESULT res = Orig_DrawIndexedPrimitive(primType, baseVertexIndex, minIndex, numVertices, startIndex, primCount);

    // 2. Второй проход: поверх детали накладывается ярко-красная полигональная сетка
    if (g_HighlightCurrentAtomic)
    {
        // Отключаем текстуры на 0 и 1 стадиях, чтобы сетка не смешивалась с текстурой детали
        RwD3D9SetTexture(nullptr, 0);
        RwD3D9SetTexture(nullptr, 1);

        // Настраиваем вывод чистого ярко-красного цвета через D3DRS_TEXTUREFACTOR (60)
        RwD3D9SetRenderState(60, 0xFFFF0000); // D3DRS_TEXTUREFACTOR = Ярко-красный (ARGB)
        RwD3D9SetTextureStageState(0, 1, 3);  // D3DTSS_COLOROP = D3DTOP_SELECTARG2
        RwD3D9SetTextureStageState(0, 3, 3);  // D3DTSS_COLORARG2 = D3DTA_TFACTOR
        RwD3D9SetTextureStageState(0, 4, 3);  // D3DTSS_ALPHAOP = D3DTOP_SELECTARG2
        RwD3D9SetTextureStageState(0, 6, 3);  // D3DTSS_ALPHAARG2 = D3DTA_TFACTOR
        RwD3D9SetTextureStageState(1, 1, 1);  // D3DTSS_COLOROP (Stage 1) = D3DTOP_DISABLE

        // Включаем режим сетки (D3DRS_FILLMODE = 8, D3DFILL_WIREFRAME = 2) и микросдвиг глубины
        RwD3D9SetRenderState(8, 2);
        RwD3D9SetRenderState(195, 0xB8D1B717); // D3DRS_DEPTHBIAS = -0.0001f

        // Отрисовываем сетку
        Orig_DrawIndexedPrimitive(primType, baseVertexIndex, minIndex, numVertices, startIndex, primCount);

        // Восстанавливаем состояния DirectX
        RwD3D9SetRenderState(195, 0);
        RwD3D9SetRenderState(8, 3);          // D3DFILL_SOLID
        RwD3D9SetTextureStageState(0, 1, 4); // D3DTOP_MODULATE
        RwD3D9SetTextureStageState(0, 3, 0); // D3DTA_DIFFUSE
        RwD3D9SetTextureStageState(0, 4, 4); // D3DTOP_MODULATE
        RwD3D9SetTextureStageState(0, 6, 0); // D3DTA_DIFFUSE
    }

    return res;
}

// --- 3. Отрисовка списка на экране (CHud::Draw - 0x58FAE0) ---
using HudDraw_t = void(__cdecl *)();
HudDraw_t Orig_HudDraw = nullptr;

void DrawInspectorUI()
{
    if (!g_InspectorEnabled)
    {
        g_TargetAtomic = nullptr;
        return;
    }

    std::sort(g_CarAtomics.begin(), g_CarAtomics.end(), [](const AtomicEntry &a, const AtomicEntry &b)
              {
        if (a.name != b.name) return a.name < b.name;
        return a.atomic < b.atomic; });

    CFont_SetOrientation(1);         // 0x719610: ALIGN_LEFT
    CFont_SetJustify(0);             // 0x719600
    CFont_SetFontStyle(1);           // 0x719490: FONT_SUBTITLES
    CFont_SetProportional(1);        // 0x7195B0
    CFont_SetBackground(0, 0);       // 0x7195C0
    CFont_SetDropShadowPosition(1);  // 0x719570
    CFont_SetWrapx(1920.0f);         // 0x7194D0
    CFont_SetCentreSize(1920.0f);    // 0x7194E0
    CFont_SetRightJustifyWrap(0.0f); // 0x7194F0

    float startX = 40.0f;
    float startY = 260.0f;
    float lineHeight = 20.0f;

    CFont_SetScale(0.45f, 0.95f);
    CFont_SetColor({255, 220, 50, 255});
    CFont_PrintString(startX, startY - 26.0f, "ATOMIC INSPECTOR (UP / DOWN, F9)");

    if (g_CarAtomics.empty())
    {
        g_TargetAtomic = nullptr;
        CFont_SetScale(0.42f, 0.88f);
        CFont_SetColor({220, 220, 220, 255});
        CFont_PrintString(startX, startY, "Sit in a vehicle...");
        return;
    }

    if (g_SelectedIndex >= static_cast<int>(g_CarAtomics.size()))
    {
        g_SelectedIndex = static_cast<int>(g_CarAtomics.size()) - 1;
    }
    if (g_SelectedIndex < 0)
        g_SelectedIndex = 0;

    g_TargetAtomic = g_CarAtomics.at(g_SelectedIndex).atomic;

    for (int i = 0; i < static_cast<int>(g_CarAtomics.size()); ++i)
    {
        const auto &entry = g_CarAtomics.at(i);
        bool isSelected = (i == g_SelectedIndex);

        std::array<char, 128> buf{};
        snprintf(buf.data(), buf.size(), "%s %s (%p)",
                 isSelected ? ">" : " ",
                 entry.name.c_str(),
                 entry.atomic);

        CFont_SetScale(0.42f, 0.88f);
        if (isSelected)
        {
            CFont_SetColor({50, 255, 100, 255});
        }
        else
        {
            CFont_SetColor({240, 240, 240, 255});
        }

        CFont_PrintString(startX, startY + i * lineHeight, buf.data());
    }
}

void __cdecl Hook_HudDraw()
{
    static bool f9WasDown = false;
    static bool upWasDown = false;
    static bool downWasDown = false;

    bool f9Down = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    bool upDown = (GetAsyncKeyState(VK_UP) & 0x8000) != 0;
    bool downDown = (GetAsyncKeyState(VK_DOWN) & 0x8000) != 0;

    if (f9Down && !f9WasDown)
        g_InspectorEnabled = !g_InspectorEnabled;

        if (g_InspectorEnabled && !g_CarAtomics.empty()) {
        int totalCount = (int)g_CarAtomics.size();
        if (upDown && !upWasDown) {
            g_SelectedIndex--;
            if (g_SelectedIndex < 0) g_SelectedIndex = totalCount - 1;
        }
        if (downDown && !downWasDown) {
            g_SelectedIndex++;
            if (g_SelectedIndex >= totalCount) g_SelectedIndex = 0;
        }
    }
    f9WasDown = f9Down;
    upWasDown = upDown;
    downWasDown = downDown;
    Orig_HudDraw();
    DrawInspectorUI();
    g_CarAtomics.clear();
}

// --- Инициализация ---
DWORD WINAPI InitThread(LPVOID)
{
    if (MH_Initialize() != MH_OK)
        return 1;
    MH_CreateHook((void *)0x7491C0, &Hook_AtomicDefaultRenderCallBack, (LPVOID *)&Orig_AtomicDefaultRenderCallBack);
    MH_CreateHook((void *)0x7FA320, &Hook_DrawIndexedPrimitive, (LPVOID *)&Orig_DrawIndexedPrimitive);
    MH_CreateHook((void *)0x58FAE0, &Hook_HudDraw, (LPVOID *)&Orig_HudDraw);
    MH_EnableHook(MH_ALL_HOOKS);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
    if (ul_reason_for_call == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (ul_reason_for_call == DLL_PROCESS_DETACH)
    {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
    }
    return TRUE;
}