#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>
#include <cmath>
#include <vector>
#include <array>
#include <algorithm>
#include <unordered_map>
#include <d3d9.h>
#include "MinHook.h"

// Увеличенный радиус сканирования объектов вокруг игрока (в метрах)
constexpr float SCAN_RADIUS = 120.0f;
constexpr int MAX_LIST_ITEMS = 22;
// Флаг рентген-режима (переключение по клавише X)
bool g_XraySelected = true;

struct CVector
{
    float x, y, z;
};
struct CRGBA
{
    uint8_t r, g, b, a;
};

struct RpAtomic
{
    void *object;
    void *parentFrame;
    std::array<uint8_t, 52> pad;
    void *clump;
};

struct WorldObjectEntry
{
    void *entity;
    void *rwObject;
    uint16_t modelId;
    uint8_t type;
    float distance;
};

// --- Функции движка GTA SA 1.0 US ---
auto FindPlayerPed = reinterpret_cast<void *(__cdecl *)(int)>(0x56E210);
auto RwD3D9SetRenderState = reinterpret_cast<int(__cdecl *)(uint32_t, uint32_t)>(0x7FC2D0);
auto RwD3D9SetTextureStageState = reinterpret_cast<int(__cdecl *)(uint32_t, uint32_t, uint32_t)>(0x7FC340);
auto RwD3D9SetTexture = reinterpret_cast<int(__cdecl *)(void *, uint32_t)>(0x7FDE70);

// Функции шрифта CFont
auto CFont_SetScale = reinterpret_cast<void(__cdecl *)(float, float)>(0x719380);
auto CFont_SetColor = reinterpret_cast<void(__cdecl *)(CRGBA)>(0x719430);
auto CFont_SetFontStyle = reinterpret_cast<void(__cdecl *)(uint8_t)>(0x719490);
auto CFont_SetWrapx = reinterpret_cast<void(__cdecl *)(float)>(0x7194D0);
auto CFont_SetCentreSize = reinterpret_cast<void(__cdecl *)(float)>(0x7194E0);
auto CFont_SetRightJustifyWrap = reinterpret_cast<void(__cdecl *)(float)>(0x7194F0);
auto CFont_SetDropShadowPosition = reinterpret_cast<void(__cdecl *)(int16_t)>(0x719570);
auto CFont_SetProportional = reinterpret_cast<void(__cdecl *)(uint8_t)>(0x7195B0);
auto CFont_SetBackground = reinterpret_cast<void(__cdecl *)(uint8_t, uint8_t)>(0x7195C0);
auto CFont_SetJustify = reinterpret_cast<void(__cdecl *)(uint8_t)>(0x719600);
auto CFont_SetOrientation = reinterpret_cast<void(__cdecl *)(uint8_t)>(0x719610);
auto CFont_PrintString = reinterpret_cast<void(__cdecl *)(float, float, const char *)>(0x71A700);

bool g_HideSky = false;


// --- Хуки на CClouds для полного отключения неба и облаков (клавиша N) ---
using VoidFunc_t = void (__cdecl*)();
VoidFunc_t Orig_CloudsRender = nullptr;
VoidFunc_t Orig_RenderSkyPolys = nullptr;
VoidFunc_t Orig_VolumetricCloudsRender = nullptr;

void __cdecl Hook_CloudsRender() {
    if (!g_HideSky) Orig_CloudsRender();
}

void __cdecl Hook_RenderSkyPolys() {
    if (!g_HideSky) {
        Orig_RenderSkyPolys();
        return;
    }

    // Очищаем цветовой буфер (без трогания Z-буфера!) тёмно-серым цветом вместо рисования неба
    IDirect3DDevice9* pDevice = *reinterpret_cast<IDirect3DDevice9**>(0xC97C28);
    if (pDevice) {
        pDevice->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(25, 28, 32), 1.0f, 0);
    }
}

void __cdecl Hook_VolumetricCloudsRender() {
    if (!g_HideSky) Orig_VolumetricCloudsRender();
}

// Получение углов поворота (RX, RY, RZ в градусах) из матрицы объекта
CVector GetEntityRotation(void* entity) {
    uintptr_t base = reinterpret_cast<uintptr_t>(entity);
    uintptr_t matrix = *reinterpret_cast<uintptr_t*>(base + 0x14);
    if (!matrix) {
        // Если матрицы нет, берём угол поворота по Z из CSimpleTransform (+0x10)
        float heading = *reinterpret_cast<float*>(base + 0x10) * 57.2957795f;
        if (heading < 0.0f) heading += 360.0f;
        return { 0.0f, 0.0f, heading };
    }

    CVector right = *reinterpret_cast<CVector*>(matrix + 0x00);
    CVector up    = *reinterpret_cast<CVector*>(matrix + 0x10);
    CVector at    = *reinterpret_cast<CVector*>(matrix + 0x20);

    float sinX = up.z;
    if (sinX > 1.0f) sinX = 1.0f;
    if (sinX < -1.0f) sinX = -1.0f;

    float rx = asinf(sinX) * 57.2957795f;
    float ry = atan2f(-right.z, at.z) * 57.2957795f;
    float rz = atan2f(-up.x, up.y) * 57.2957795f;

    if (rx < 0.0f) rx += 360.0f;
    if (ry < 0.0f) ry += 360.0f;
    if (rz < 0.0f) rz += 360.0f;

    return { rx, ry, rz };
}

// Получение имени TXD и хеша модели из CModelInfo::ms_modelInfoPtrs (0xA9B0C8)
void GetModelInfoDetails(uint16_t modelId, uint32_t& outHash, int16_t& outTxdIndex) {
    outHash = 0;
    outTxdIndex = -1;

    if (modelId >= 20000) return;

    uintptr_t* modelInfoPtrs = reinterpret_cast<uintptr_t*>(0xA9B0C8);
    uintptr_t mi = *(modelInfoPtrs + modelId);
    if (!mi) return;

    // +0x04 = m_nKey (хеш имени .dff), +0x0A = m_nTxdIndex
    outHash = *reinterpret_cast<uint32_t*>(mi + 0x04);
    outTxdIndex = *reinterpret_cast<int16_t*>(mi + 0x0A);
}


CVector GetEntityPosition(void *entity)
{
    uintptr_t base = reinterpret_cast<uintptr_t>(entity);
    uintptr_t matrix = *reinterpret_cast<uintptr_t *>(base + 0x14);
    if (matrix)
        return *reinterpret_cast<CVector *>(matrix + 0x30);
    return *reinterpret_cast<CVector *>(base + 0x04);
}

// Генератор разных ярких цветов для невыделенных объектов (без чистого красного)
uint32_t GetDistinctColor(uintptr_t seed)
{
    uint32_t hash = static_cast<uint32_t>(seed ^ (seed >> 16));
    hash *= 0x85EBCA6B;
    hash ^= (hash >> 13);

    uint8_t r = static_cast<uint8_t>(hash & 0x9F);                 // Красный ограничен (0..159), чтобы не путать с выделенным
    uint8_t g = static_cast<uint8_t>(100 + ((hash >> 8) & 0x9B));  // Зелёный (100..255)
    uint8_t b = static_cast<uint8_t>(110 + ((hash >> 16) & 0x91)); // Синий (110..255)
    return 0xFF000000 | (r << 16) | (g << 8) | b;
}

std::vector<WorldObjectEntry> g_NearbyObjects;
std::unordered_map<void *, uint32_t> g_HighlightMap;

int g_SelectedIndex = 0;
bool g_ScannerEnabled = true;
void *g_SelectedRwObject = nullptr;
uint32_t g_CurrentHighlightColor = 0;
std::vector<std::string> g_SelectedTextures;

// --- Хук на _RwD3D9SetTexture (0x7FDE70) для захвата имён текстур выбранного объекта ---
using RwD3D9SetTexture_Hook_t = int (__cdecl*)(void* texture, uint32_t stage);
RwD3D9SetTexture_Hook_t Orig_RwD3D9SetTexture = nullptr;

int __cdecl Hook_RwD3D9SetTexture(void* texture, uint32_t stage) {
    if (g_CurrentHighlightColor == 0xFFFF0000 && stage == 0 && texture != nullptr) {
        const char* texName = reinterpret_cast<const char*>(reinterpret_cast<uintptr_t>(texture) + 0x10);
        if (texName && *texName != '\0') {
            bool exists = false;
            for (const auto& t : g_SelectedTextures) {
                if (t == texName) {
                    exists = true;
                    break;
                }
            }
            if (!exists && (int)g_SelectedTextures.size() <= 4) {
                g_SelectedTextures.emplace_back(texName);
            }
        }
    }
    return Orig_RwD3D9SetTexture(texture, stage);
}

void RegisterNearbyEntity(void *entity)
{
    uintptr_t base = reinterpret_cast<uintptr_t>(entity);
    void *rwObj = *reinterpret_cast<void **>(base + 0x18);
    if (!rwObj)
        return;

    uint8_t type = (*reinterpret_cast<uint8_t *>(base + 0x36)) & 0x07;
    if (type != 1 && type != 4 && type != 5)
        return;

    void *playerPed = FindPlayerPed(-1);
    if (!playerPed)
        return;

    CVector pPos = GetEntityPosition(playerPed);
    CVector ePos = GetEntityPosition(entity);
    float dx = ePos.x - pPos.x, dy = ePos.y - pPos.y, dz = ePos.z - pPos.z;
    float distSq = dx * dx + dy * dy + dz * dz;
    if (distSq > SCAN_RADIUS * SCAN_RADIUS)
        return;

    // Назначаем цвет: ярко-красный для выбранного объекта, уникальный цвет для остальных
    if (rwObj == g_SelectedRwObject)
    {
        g_HighlightMap[rwObj] = 0xFFFF0000;
    }
    else if (g_HighlightMap.find(rwObj) == g_HighlightMap.end())
    {
        g_HighlightMap[rwObj] = GetDistinctColor(base);
    }

    for (const auto &item : g_NearbyObjects)
    {
        if (item.entity == entity)
            return;
    }

    uint16_t modelId = *reinterpret_cast<uint16_t *>(base + 0x22);
    g_NearbyObjects.push_back({entity, rwObj, modelId, type, sqrtf(distSq)});
}

// --- 1. Хук на CEntity::Render (0x534310) ---
using EntityRender_t = void(__thiscall *)(void *_this);
EntityRender_t Orig_EntityRender = nullptr;

void __fastcall Hook_EntityRender(void *_this, void *)
{
    if (g_ScannerEnabled && _this)
        RegisterNearbyEntity(_this);
    Orig_EntityRender(_this);
}

// --- 2. Хук на AtomicDefaultRenderCallBack (0x7491C0) ---
using AtomicRenderCB_t = RpAtomic *(__cdecl *)(RpAtomic * atomic);
AtomicRenderCB_t Orig_AtomicDefaultRenderCallBack = nullptr;

RpAtomic *__cdecl Hook_AtomicDefaultRenderCallBack(RpAtomic *atomic)
{
    if (g_ScannerEnabled && atomic && !g_HighlightMap.empty())
    {
        uint32_t color = 0;

        auto itAtomic = g_HighlightMap.find(atomic);
        if (itAtomic != g_HighlightMap.end())
        {
            color = itAtomic->second;
        }
        else if (atomic->clump)
        {
            auto itClump = g_HighlightMap.find(atomic->clump);
            if (itClump != g_HighlightMap.end())
            {
                color = itClump->second;
            }
        }

        if (color != 0)
        {
            g_CurrentHighlightColor = color;
            RpAtomic *res = Orig_AtomicDefaultRenderCallBack(atomic);
            g_CurrentHighlightColor = 0;
            return res;
        }
    }
    return Orig_AtomicDefaultRenderCallBack(atomic);
}

// --- 3. Хук на _rwD3D9DrawIndexedPrimitive (0x7FA320) ---
using DrawIndexedPrimitive_t = HRESULT(__cdecl *)(uint32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t);
DrawIndexedPrimitive_t Orig_DrawIndexedPrimitive = nullptr;

HRESULT __cdecl Hook_DrawIndexedPrimitive(uint32_t pt, int32_t bv, uint32_t mi, uint32_t nv, uint32_t si, uint32_t pc)
{
    HRESULT res = Orig_DrawIndexedPrimitive(pt, bv, mi, nv, si, pc);

    if (g_CurrentHighlightColor != 0) {
        // 0xC97C28 = RwD3D9Device (IDirect3DDevice9*)
        IDirect3DDevice9* pDevice = *reinterpret_cast<IDirect3DDevice9**>(0xC97C28);
        bool useXray = (g_XraySelected && g_CurrentHighlightColor == 0xFFFF0000 && pDevice != nullptr);

        if (useXray) {
            pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE); // Просвечиваем сквозь стены
        }


        Orig_RwD3D9SetTexture(nullptr, 0);
        Orig_RwD3D9SetTexture(nullptr, 1);

        RwD3D9SetRenderState(60, g_CurrentHighlightColor);
        RwD3D9SetTextureStageState(0, 1, 3);
        RwD3D9SetTextureStageState(0, 3, 3);
        RwD3D9SetTextureStageState(0, 4, 3);
        RwD3D9SetTextureStageState(0, 6, 3);
        RwD3D9SetTextureStageState(1, 1, 1);

        RwD3D9SetRenderState(8, 2);
        RwD3D9SetRenderState(195, 0xB8D1B717);

        Orig_DrawIndexedPrimitive(pt, bv, mi, nv, si, pc);

        RwD3D9SetRenderState(195, 0);
        RwD3D9SetRenderState(8, 3);
        RwD3D9SetTextureStageState(0, 1, 4);
        RwD3D9SetTextureStageState(0, 3, 0);
        RwD3D9SetTextureStageState(0, 4, 4);
        RwD3D9SetTextureStageState(0, 6, 0);

        if (useXray) {
            pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE); // Возвращаем Z-буфер на место
        }
    }

    return res;
}

// --- 4. Отрисовка списка и управление (CHud::Draw - 0x58FAE0) ---
using HudDraw_t = void(__cdecl *)();
HudDraw_t Orig_HudDraw = nullptr;

void DrawScannerUI()
{
    if (!g_ScannerEnabled)
    {
        g_SelectedRwObject = nullptr;
        return;
    }

    std::sort(g_NearbyObjects.begin(), g_NearbyObjects.end(), [](const auto &a, const auto &b)
              {
        if (fabsf(a.distance - b.distance) > 0.05f) return !(a.distance >= b.distance);
        return !(a.entity >= b.entity); });

    if ((int)g_NearbyObjects.size() >= MAX_LIST_ITEMS + 1)
    {
        g_NearbyObjects.resize(MAX_LIST_ITEMS);
    }

    CFont_SetOrientation(1);
    CFont_SetJustify(0);
    CFont_SetFontStyle(1);
    CFont_SetProportional(1);
    CFont_SetBackground(0, 0);
    CFont_SetDropShadowPosition(1);
    CFont_SetWrapx(1920.0f);
    CFont_SetCentreSize(1920.0f);
    CFont_SetRightJustifyWrap(0.0f);

    float startX = 40.0f, startY = 260.0f, lineHeight = 19.0f;
    CFont_SetScale(0.45f, 0.95f);
    CFont_SetColor({255, 220, 50, 255});
    CFont_PrintString(startX, startY - 26.0f, "WORLD OBJECT SCANNER (UP / DOWN, F9)");

    if (g_NearbyObjects.empty())
    {
        g_SelectedRwObject = nullptr;
        CFont_SetScale(0.42f, 0.88f);
        CFont_SetColor({220, 220, 220, 255});
        CFont_PrintString(startX, startY, "No objects within radius...");
        return;
    }

    int totalCount = (int)g_NearbyObjects.size();
    if (g_SelectedIndex >= totalCount)
        g_SelectedIndex = totalCount - 1;
    if (g_SelectedIndex < 0)
        g_SelectedIndex = 0;

    g_SelectedRwObject = g_NearbyObjects.at(g_SelectedIndex).rwObject;

    for (int i = 0; i < totalCount; ++i)
    {
        const auto &entry = g_NearbyObjects.at(i);
        bool isSelected = (i == g_SelectedIndex);
        const char *tag = (entry.type == 4) ? "OBJ" : ((entry.type == 1) ? "BLD" : "DMY");

        std::array<char, 128> buf{};
        snprintf(buf.data(), buf.size(), "%s (%s) ID: %u  (%.1fm)", isSelected ? ">" : " ", tag, entry.modelId, entry.distance);

        CFont_SetScale(0.42f, 0.88f);
        if (isSelected)
            CFont_SetColor({255, 70, 70, 255});
        else if (entry.type == 4)
            CFont_SetColor({120, 220, 255, 255});
        else
            CFont_SetColor({230, 230, 230, 230});

        CFont_PrintString(startX, startY + i * lineHeight, buf.data());
    }
    // Вывод подробной информации о выбранном объекте под списком
    const auto& sel = g_NearbyObjects.at(g_SelectedIndex);
    CVector pos = GetEntityPosition(sel.entity);
    CVector rot = GetEntityRotation(sel.entity);
    uint32_t modelHash = 0;
    int16_t txdIndex = -1;
    GetModelInfoDetails(sel.modelId, modelHash, txdIndex);

    // Формируем строку со всеми текстурами выбранного объекта
    std::string texListStr = "none";
    if (!g_SelectedTextures.empty()) {
        texListStr.clear();
        for (int i = 0; i < (int)g_SelectedTextures.size(); ++i) {
            if (i > 0) texListStr += ", ";
            texListStr += g_SelectedTextures.at(i);
        }
    }

    float infoY = startY + totalCount * lineHeight + 12.0f;
    CFont_SetScale(0.42f, 0.88f);
    CFont_SetColor({ 255, 220, 50, 255 });

    std::array<char, 256> infoBuf{};
    snprintf(infoBuf.data(), infoBuf.size(), "TxdID: %d  |  Hash: 0x%08X  |  X-Ray (X): %s",
        txdIndex, modelHash, g_XraySelected ? "ON" : "OFF");
    CFont_PrintString(startX, infoY, infoBuf.data());

    CFont_SetColor({ 120, 220, 255, 255 });
    snprintf(infoBuf.data(), infoBuf.size(), "Textures: %s", texListStr.c_str());
    CFont_PrintString(startX, infoY + lineHeight, infoBuf.data());

    CFont_SetColor({ 150, 255, 150, 255 });
    snprintf(infoBuf.data(), infoBuf.size(), "Pos: %.2f, %.2f, %.2f  |  Rot: %.1f, %.1f, %.1f",
        pos.x, pos.y, pos.z, rot.x, rot.y, rot.z);
    CFont_PrintString(startX, infoY + lineHeight * 2.0f, infoBuf.data());

    CFont_SetColor({ 180, 210, 255, 255 });
    snprintf(infoBuf.data(), infoBuf.size(), "X-Ray (X): %s  |  NoSky (N): %s",
        g_XraySelected ? "ON" : "OFF", g_HideSky ? "ON" : "OFF");
    CFont_PrintString(startX, infoY + lineHeight * 3.0f, infoBuf.data());

}

void __cdecl Hook_HudDraw()
{
    static bool f9WasDown = false, upWasDown = false, downWasDown = false;
    bool f9Down = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    bool upDown = (GetAsyncKeyState(VK_UP) & 0x8000) != 0;
    bool downDown = (GetAsyncKeyState(VK_DOWN) & 0x8000) != 0;

    static bool nWasDown = false;
    bool nDown = (GetAsyncKeyState('N') & 0x8000) != 0;
    if (nDown && !nWasDown) g_HideSky = !g_HideSky;
    nWasDown = nDown;

    static bool xWasDown = false;
    bool xDown = (GetAsyncKeyState('X') & 0x8000) != 0;
    if (xDown && !xWasDown) g_XraySelected = !g_XraySelected;
    xWasDown = xDown;

    if (f9Down && !f9WasDown)
        g_ScannerEnabled = !g_ScannerEnabled;

    if (g_ScannerEnabled && !g_NearbyObjects.empty())
    {
        int totalCount = (int)g_NearbyObjects.size();
        if (upDown && !upWasDown)
            g_SelectedIndex = (g_SelectedIndex - 1 + totalCount) % totalCount;
        if (downDown && !downWasDown)
            g_SelectedIndex = (g_SelectedIndex + 1) % totalCount;
    }

    f9WasDown = f9Down;
    upWasDown = upDown;
    downWasDown = downDown;
    Orig_HudDraw();
    DrawScannerUI();
    g_NearbyObjects.clear();
    g_HighlightMap.clear();
    g_SelectedTextures.clear();
}
DWORD WINAPI InitThread(LPVOID)
{
    if (MH_Initialize() != MH_OK)
        return 1;
    MH_CreateHook((void *)0x534310, &Hook_EntityRender, (LPVOID *)&Orig_EntityRender);
    MH_CreateHook((void *)0x7491C0, &Hook_AtomicDefaultRenderCallBack, (LPVOID *)&Orig_AtomicDefaultRenderCallBack);
    MH_CreateHook((void *)0x7FA320, &Hook_DrawIndexedPrimitive, (LPVOID *)&Orig_DrawIndexedPrimitive);
    MH_CreateHook((void *)0x58FAE0, &Hook_HudDraw, (LPVOID *)&Orig_HudDraw);
    MH_CreateHook((void*)0x7FDE70, &Hook_RwD3D9SetTexture, (LPVOID*)&Orig_RwD3D9SetTexture);
    MH_CreateHook((void*)0x713950, &Hook_CloudsRender, (LPVOID*)&Orig_CloudsRender);
    MH_CreateHook((void*)0x714650, &Hook_RenderSkyPolys, (LPVOID*)&Orig_RenderSkyPolys);
    MH_CreateHook((void*)0x716380, &Hook_VolumetricCloudsRender, (LPVOID*)&Orig_VolumetricCloudsRender);

    MH_EnableHook(MH_ALL_HOOKS);
    return 0;
}
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
    }
    return TRUE;
}