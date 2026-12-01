#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <vector>
#include <array>
#include <d3d9.h>
#include "MinHook.h"

#pragma comment(lib, "d3d9.lib")

// Адреса GTA SA 1.0 US
constexpr uintptr_t ADDR_D3D9_DEVICE = 0xC97C28;
constexpr uintptr_t ADDR_SCENE_RWCAMERA = 0xC1703C;
constexpr uintptr_t ADDR_CHUD_DRAW = 0x58FAE0;
constexpr uintptr_t ADDR_MODEL_INFO_PTRS = 0xA9B0C8;
constexpr uintptr_t ADDR_PROCESS_LINE_OF_SIGHT = 0x56BA00;

constexpr uintptr_t ADDR_POOL_PEDS = 0xB74490;
constexpr uintptr_t ADDR_POOL_VEHICLES = 0xB74494;
constexpr uintptr_t ADDR_POOL_OBJECTS = 0xB7449C;
constexpr uintptr_t ADDR_POOL_DUMMIES = 0xB744A0;

struct CVector
{
    float x, y, z;

    CVector operator+(const CVector &o) const { return {x + o.x, y + o.y, z + o.z}; }
    CVector operator-(const CVector &o) const { return {x - o.x, y - o.y, z - o.z}; }
    CVector operator*(float s) const { return {x * s, y * s, z * s}; }

    float LengthSq() const { return x * x + y * y + z * z; }
};

struct RwMatrix
{
    CVector right;
    uint32_t flags;
    CVector up;
    uint32_t pad1;
    CVector at;
    uint32_t pad2;
    CVector pos;
    uint32_t pad3;
};

struct CBox
{
    CVector m_vecMin;
    CVector m_vecMax;
};

struct CSphere
{
    CVector m_vecCenter;
    float m_fRadius;
};

struct CColSphere
{
    CVector m_vecCenter;
    float m_fRadius;
    uint8_t m_nMaterial;
    uint8_t m_nFlags;
    uint8_t m_nLighting;
    uint8_t m_nLight;
};

struct CColBox
{
    CVector m_vecMin;
    CVector m_vecMax;
    uint8_t m_nMaterial;
    uint8_t m_nFlags;
    uint8_t m_nLighting;
    uint8_t m_nLight;
};

#pragma pack(push, 1)
struct CompressedVector
{
    int16_t x, y, z;
    CVector Unpack() const
    {
        constexpr float SCALE = 1.0f / 128.0f;
        return {x * SCALE, y * SCALE, z * SCALE};
    }
};
#pragma pack(pop)

struct CColTriangle
{
    uint16_t m_nVertA;
    uint16_t m_nVertB;
    uint16_t m_nVertC;
    uint8_t m_nMaterial;
    uint8_t m_nLight;
};

struct CCollisionData
{
    uint16_t m_nNumSpheres;
    uint16_t m_nNumBoxes;
    uint16_t m_nNumTriangles;
    uint8_t m_nNumLines;
    uint8_t m_nFlags;
    CColSphere *m_pSpheres;
    CColBox *m_pBoxes;
    void *m_pLines;
    CompressedVector *m_pVertices;
    CColTriangle *m_pTriangles;
    void *m_pTrianglePlanes;
    uint32_t m_nNumShadowTriangles;
    uint32_t m_nNumShadowVertices;
    void *m_pShadowVertices;
    void *m_pShadowTriangles;
};

struct CColModel
{
    CBox m_boundBox;
    CSphere m_boundSphere;
    uint8_t m_nColSlot;
    uint8_t m_nFlags;
    uint8_t pad;
    CCollisionData *m_pColData;
};

struct CBaseModelInfoRaw
{
    uint8_t pad00[0x14];
    CColModel *m_pColModel; // +0x14
};

struct CEntityRaw
{
    void **vtable;          // +0x00
    CVector m_posSimple;    // +0x04
    float m_heading;        // +0x10
    RwMatrix *m_matrix;     // +0x14
    void *m_pRwObject;      // +0x18
    uint32_t m_nFlags;      // +0x1C
    uint16_t m_nRandomSeed; // +0x20
    uint16_t m_nModelIndex; // +0x22
    uint8_t pad24[0x12];
    uint8_t m_nInfo; // +0x36

    uint8_t GetType() const { return m_nInfo & 0x7; }

    CVector GetPosition() const
    {
        if (m_matrix)
            return m_matrix->pos;
        return m_posSimple;
    }

    CVector TransformPoint(const CVector &local) const
    {
        if (m_matrix)
        {
            return {
                m_matrix->pos.x + m_matrix->right.x * local.x + m_matrix->up.x * local.y + m_matrix->at.x * local.z,
                m_matrix->pos.y + m_matrix->right.y * local.x + m_matrix->up.y * local.y + m_matrix->at.y * local.z,
                m_matrix->pos.z + m_matrix->right.z * local.x + m_matrix->up.z * local.y + m_matrix->at.z * local.z};
        }
        float c = std::cos(m_heading);
        float s = std::sin(m_heading);
        return {
            m_posSimple.x + (local.x * c - local.y * s),
            m_posSimple.y + (local.x * s + local.y * c),
            m_posSimple.z + local.z};
    }
};

struct CPoolRaw
{
    uint8_t *m_pObjects;
    uint8_t *m_byteMap;
    int32_t m_nSize;
    int32_t m_nFirstFree;
};

struct DebugVertex
{
    float x, y, z;
    D3DCOLOR color;
};

typedef bool(__cdecl *ProcessLineOfSight_t)(
    const CVector &origin, const CVector &target,
    uint8_t *outColPoint, CEntityRaw *&outEntity,
    bool buildings, bool vehicles, bool peds, bool objects,
    bool dummies, bool doSeeThroughCheck, bool doCameraIgnoreCheck, bool doShootThroughCheck);

typedef void(__cdecl *HudDraw_t)();
HudDraw_t oHudDraw = nullptr;

int g_nDebugMode = 1;
bool g_bXrayMode = false;
bool g_bPrevF9 = false;
bool g_bPrevF10 = false;

std::vector<DebugVertex> g_LineVertices;

template <typename T>
T ReadMem(uintptr_t addr)
{
    T val{};
    std::memcpy(&val, reinterpret_cast<const void *>(addr), sizeof(T));
    return val;
}

inline RwMatrix *GetActiveRwCameraMatrix()
{
    uintptr_t rwCam = ReadMem<uintptr_t>(ADDR_SCENE_RWCAMERA);
    if (!rwCam)
        return nullptr;
    uintptr_t rwFrame = ReadMem<uintptr_t>(rwCam + 0x04);
    if (!rwFrame)
        return nullptr;
    return reinterpret_cast<RwMatrix *>(rwFrame + 0x50);
}

inline void AddLine(const CVector &a, const CVector &b, D3DCOLOR color)
{
    g_LineVertices.push_back({a.x, a.y, a.z, color});
    g_LineVertices.push_back({b.x, b.y, b.z, color});
}

void AddTransformedBox(const CEntityRaw *ent, const CVector &minPt, const CVector &maxPt, D3DCOLOR color)
{
    CVector p000 = ent->TransformPoint({minPt.x, minPt.y, minPt.z});
    CVector p100 = ent->TransformPoint({maxPt.x, minPt.y, minPt.z});
    CVector p110 = ent->TransformPoint({maxPt.x, maxPt.y, minPt.z});
    CVector p010 = ent->TransformPoint({minPt.x, maxPt.y, minPt.z});

    CVector p001 = ent->TransformPoint({minPt.x, minPt.y, maxPt.z});
    CVector p101 = ent->TransformPoint({maxPt.x, minPt.y, maxPt.z});
    CVector p111 = ent->TransformPoint({maxPt.x, maxPt.y, maxPt.z});
    CVector p011 = ent->TransformPoint({minPt.x, maxPt.y, maxPt.z});

    AddLine(p000, p100, color);
    AddLine(p100, p110, color);
    AddLine(p110, p010, color);
    AddLine(p010, p000, color);

    AddLine(p001, p101, color);
    AddLine(p101, p111, color);
    AddLine(p111, p011, color);
    AddLine(p011, p001, color);

    AddLine(p000, p001, color);
    AddLine(p100, p101, color);
    AddLine(p110, p111, color);
    AddLine(p010, p011, color);
}

void AddTransformedSphere(const CEntityRaw *ent, const CVector &localCenter, float radius, D3DCOLOR color)
{
    constexpr int SEGMENTS = 8;
    constexpr float STEP = (2.0f * 3.14159265f) / SEGMENTS;

    CVector worldCenter = ent->TransformPoint(localCenter);

    for (int i = 0; i < SEGMENTS; ++i)
    {
        float a0 = i * STEP;
        float a1 = (i + 1) * STEP;
        float c0 = std::cos(a0) * radius, s0 = std::sin(a0) * radius;
        float c1 = std::cos(a1) * radius, s1 = std::sin(a1) * radius;

        AddLine({worldCenter.x + c0, worldCenter.y + s0, worldCenter.z},
                {worldCenter.x + c1, worldCenter.y + s1, worldCenter.z}, color);
        AddLine({worldCenter.x + c0, worldCenter.y, worldCenter.z + s0},
                {worldCenter.x + c1, worldCenter.y, worldCenter.z + s1}, color);
        AddLine({worldCenter.x, worldCenter.y + c0, worldCenter.z + s0},
                {worldCenter.x, worldCenter.y + c1, worldCenter.z + s1}, color);
    }
}

void CollectEntityCollision(CEntityRaw *ent, const CVector &camPos, float maxDistSq, bool drawTriangles)
{
    if (!ent)
        return;
    if (ent->m_nFlags & (1 << 11))
        return;
    if (g_LineVertices.size() >= 14000)
        return;

    CVector pos = ent->GetPosition();
    if ((pos - camPos).LengthSq() > maxDistSq)
        return;

    CBaseModelInfoRaw **modelPtrs = reinterpret_cast<CBaseModelInfoRaw **>(ADDR_MODEL_INFO_PTRS);
    if (!modelPtrs || ent->m_nModelIndex >= 20000)
        return;

    CBaseModelInfoRaw *modelInfo = modelPtrs[ent->m_nModelIndex];
    if (!modelInfo || !modelInfo->m_pColModel)
        return;

    CColModel *colModel = modelInfo->m_pColModel;
    uint8_t type = ent->GetType();

    // 1. Габаритный Bounding Box (зелёный) для машин, педов, объектов и пропов
    if (type != 1)
    {
        AddTransformedBox(ent, colModel->m_boundBox.m_vecMin, colModel->m_boundBox.m_vecMax, D3DCOLOR_ARGB(140, 60, 255, 110));
    }

    CCollisionData *colData = colModel->m_pColData;
    if (!colData)
        return;

    // 2. Сферы коллизий (жёлтый)
    if (colData->m_pSpheres && colData->m_nNumSpheres > 0 && colData->m_nNumSpheres < 64)
    {
        for (uint16_t i = 0; i < colData->m_nNumSpheres; ++i)
        {
            const CColSphere &sph = colData->m_pSpheres[i];
            AddTransformedSphere(ent, sph.m_vecCenter, sph.m_fRadius, D3DCOLOR_ARGB(110, 255, 220, 40));
        }
    }

    // 3. Боксы коллизий (голубой)
    if (colData->m_pBoxes && colData->m_nNumBoxes > 0 && colData->m_nNumBoxes < 64)
    {
        for (uint16_t i = 0; i < colData->m_nNumBoxes; ++i)
        {
            const CColBox &box = colData->m_pBoxes[i];
            AddTransformedBox(ent, box.m_vecMin, box.m_vecMax, D3DCOLOR_ARGB(210, 40, 200, 255));
        }
    }

    // 4. Треугольная сетка CColTriangle (для заборов, объектов, машин и здания под прицелом)
    bool showMesh = drawTriangles || (type == 4) || (type == 5);
    if (showMesh && colData->m_pTriangles && colData->m_pVertices && colData->m_nNumTriangles > 0 && colData->m_nNumTriangles < 1500)
    {
        D3DCOLOR triColor = (type == 1) ? D3DCOLOR_ARGB(110, 255, 110, 60) : D3DCOLOR_ARGB(160, 255, 80, 180);

        for (uint16_t i = 0; i < colData->m_nNumTriangles; ++i)
        {
            if (g_LineVertices.size() >= 14000)
                break;

            const CColTriangle &tri = colData->m_pTriangles[i];
            CVector locA = colData->m_pVertices[tri.m_nVertA].Unpack();
            CVector locB = colData->m_pVertices[tri.m_nVertB].Unpack();
            CVector locC = colData->m_pVertices[tri.m_nVertC].Unpack();
            if ((locA.x == 0.0f && locA.y == 0.0f && locA.z == 0.0f) ||
                (locB.x == 0.0f && locB.y == 0.0f && locB.z == 0.0f) ||
                (locC.x == 0.0f && locC.y == 0.0f && locC.z == 0.0f))
            {
                continue;
            }
            CVector vA = ent->TransformPoint(locA);
            CVector vB = ent->TransformPoint(locB);
            CVector vC = ent->TransformPoint(locC);
            AddLine(vA, vB, triColor);
            AddLine(vB, vC, triColor);
            AddLine(vC, vA, triColor);
        }
    }
}
void ScanPool(uintptr_t poolPtrAddr, size_t elemStride, const CVector &camPos, float maxDistSq, bool drawTriangles)
{
    CPoolRaw *pool = ReadMem<CPoolRaw *>(poolPtrAddr);
    if (!pool || !pool->m_pObjects || !pool->m_byteMap || pool->m_nSize <= 0)
        return;
    for (int32_t i = 0; i < pool->m_nSize; ++i)
    {
        if ((pool->m_byteMap[i] & 0x80) == 0)
        {
            CEntityRaw *ent = reinterpret_cast<CEntityRaw *>(pool->m_pObjects + i * elemStride);
            CollectEntityCollision(ent, camPos, maxDistSq, drawTriangles);
        }
    }
}
void RenderCollisionWireframe()
{
    bool f9 = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    bool f10 = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
    if (f9 && !g_bPrevF9)
    {
        g_nDebugMode = (g_nDebugMode + 1) % 3;
    }
    if (f10 && !g_bPrevF10)
    {
        g_bXrayMode = !g_bXrayMode;
    }
    g_bPrevF9 = f9;
    g_bPrevF10 = f10;
    if (g_nDebugMode == 0)
        return;
    IDirect3DDevice9 *device = ReadMem<IDirect3DDevice9 *>(ADDR_D3D9_DEVICE);
    RwMatrix *camMat = GetActiveRwCameraMatrix();
    if (!device || !camMat)
        return;
    g_LineVertices.clear();
    if (g_LineVertices.capacity() < 16384)
    {
        g_LineVertices.reserve(16384);
    }
    CVector camPos = camMat->pos;
    // Сканируем пулы машин (110 слотов), педов (140), динамических объектов (350) и уличных пропов (2500)
    ScanPool(ADDR_POOL_VEHICLES, 0xA18, camPos, 22.0f * 22.0f, g_nDebugMode == 2);
    ScanPool(ADDR_POOL_PEDS, 0x7C4, camPos, 16.0f * 16.0f, false);
    ScanPool(ADDR_POOL_OBJECTS, 0x19C, camPos, 22.0f * 22.0f, true);
    ScanPool(ADDR_POOL_DUMMIES, 0x38, camPos, 20.0f * 20.0f, true);
    // В Режиме 2 подсвечиваем сетку здания/забора/земли перед камерой
    if (g_nDebugMode == 2)
    {
        auto fnLOS = reinterpret_cast<ProcessLineOfSight_t>(ADDR_PROCESS_LINE_OF_SIGHT);
        uint8_t colPointBuf[0x34]{};
        CEntityRaw *lookEntity = nullptr;
        CVector rayStart = camPos + camMat->at * 1.5f;
        CVector rayEnd = camPos + camMat->at * 50.0f;
        if (fnLOS(rayStart, rayEnd, colPointBuf, lookEntity, true, false, false, true, true, false, true, false))
        {
            if (lookEntity)
            {
                CollectEntityCollision(lookEntity, camPos, 999999.0f, true);
            }
        }
    }
    if (g_LineVertices.empty())
        return;
    // Сохраняем матрицы D3D9 (чтобы не ломать 2D-чат SA-MP и эффекты нитро на ЛКМ)
    D3DMATRIX prevWorld{}, prevView{};
    device->GetTransform(D3DTS_WORLD, &prevWorld);
    device->GetTransform(D3DTS_VIEW, &prevView);
    CVector rx = {-camMat->right.x, -camMat->right.y, -camMat->right.z};
    CVector uy = camMat->up;
    CVector az = camMat->at;
    D3DMATRIX viewMat{};
    viewMat._11 = rx.x;
    viewMat._12 = uy.x;
    viewMat._13 = az.x;
    viewMat._14 = 0.0f;
    viewMat._21 = rx.y;
    viewMat._22 = uy.y;
    viewMat._23 = az.y;
    viewMat._24 = 0.0f;
    viewMat._31 = rx.z;
    viewMat._32 = uy.z;
    viewMat._33 = az.z;
    viewMat._34 = 0.0f;
    viewMat._41 = -(rx.x * camPos.x + rx.y * camPos.y + rx.z * camPos.z);
    viewMat._42 = -(uy.x * camPos.x + uy.y * camPos.y + uy.z * camPos.z);
    viewMat._43 = -(az.x * camPos.x + az.y * camPos.y + az.z * camPos.z);
    viewMat._44 = 1.0f;
    D3DMATRIX identityMat{};
    identityMat._11 = identityMat._22 = identityMat._33 = identityMat._44 = 1.0f;
    device->SetTransform(D3DTS_WORLD, &identityMat);
    device->SetTransform(D3DTS_VIEW, &viewMat);
    device->SetTexture(0, nullptr);
    device->SetVertexShader(nullptr);
    device->SetPixelShader(nullptr);
    device->SetRenderState(D3DRS_LIGHTING, FALSE);
    device->SetRenderState(D3DRS_FOGENABLE, FALSE);
    device->SetRenderState(D3DRS_ZENABLE, g_bXrayMode ? FALSE : TRUE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    device->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE);
    UINT lineCount = static_cast<UINT>(g_LineVertices.size() / 2);
    device->DrawPrimitiveUP(D3DPT_LINELIST, lineCount, g_LineVertices.data(), sizeof(DebugVertex));
    // Возвращаем исходные матрицы для рендера чата SA-MP и HUD
    device->SetTransform(D3DTS_WORLD, &prevWorld);
    device->SetTransform(D3DTS_VIEW, &prevView);
    device->SetRenderState(D3DRS_ZENABLE, TRUE);
}
void __cdecl hkHudDraw()
{
    RenderCollisionWireframe();
    oHudDraw();
}
DWORD WINAPI InitThread(LPVOID)
{
    while (ReadMem<uintptr_t>(ADDR_D3D9_DEVICE) == 0)
    {
        Sleep(100);
    }
    if (MH_Initialize() == MH_OK)
    {
        MH_CreateHook(reinterpret_cast<void *>(ADDR_CHUD_DRAW), reinterpret_cast<void *>(&hkHudDraw), reinterpret_cast<void **>(&oHudDraw));
        MH_EnableHook(MH_ALL_HOOKS);
    }
    return 0;
}
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH && lpReserved == nullptr)
    {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
    }
    return TRUE;
}