#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <array>
#include <d3d9.h>
#include "MinHook.h"

#pragma comment(lib, "d3d9.lib")

// Адреса функций и глобальных переменных GTA SA 1.0 US
constexpr uintptr_t ADDR_D3D9_DEVICE = 0xC97C28;
constexpr uintptr_t ADDR_WORLD_PROCESS = 0x5684A0;
constexpr uintptr_t ADDR_PROCESS_LINE_OF_SIGHT = 0x56BA00;
constexpr uintptr_t ADDR_FIND_PLAYER_PED = 0x56E210;
constexpr uintptr_t ADDR_REGISTER_CORONA = 0x6FC580;
constexpr uintptr_t ADDR_CHUD_DRAW = 0x58FAE0;
constexpr uintptr_t ADDR_SCENE_RWCAMERA = 0xC1703C;

struct CVector
{
    float x, y, z;

    CVector operator+(const CVector &o) const { return {x + o.x, y + o.y, z + o.z}; }
    CVector operator-(const CVector &o) const { return {x - o.x, y - o.y, z - o.z}; }
    CVector operator*(float s) const { return {x * s, y * s, z * s}; }

    float Length() const
    {
        return std::sqrt(x * x + y * y + z * z);
    }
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

struct CColPoint
{
    CVector m_vecPoint;
    float field_0C;
    CVector m_vecNormal;
    float field_1C;
    uint8_t pad[0x14];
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
    void *m_pReferences;    // +0x24
    void *m_pStreamLink;    // +0x28
    uint16_t m_nScanCode;   // +0x2C
    uint8_t m_nIplIndex;    // +0x2E
    int8_t m_nAreaCode;     // +0x2F
    void *m_pLod;           // +0x30
    uint8_t m_numLodChild;  // +0x34
    int8_t m_numLodRend;    // +0x35
    uint8_t m_nInfo;        // +0x36 (2 = Vehicle, 3 = Ped, 4 = Object)
    uint8_t m_pad37;        // +0x37

    // CPhysical (+0x38)
    float field_38;            // +0x38
    uint32_t m_nLastColTime;   // +0x3C
    uint32_t m_nPhysicalFlags; // +0x40
    CVector m_vecMoveSpeed;    // +0x44
    CVector m_vecTurnSpeed;    // +0x50

    uint8_t GetType() const { return m_nInfo & 0x7; }

    CVector GetPosition() const
    {
        if (m_matrix)
            return m_matrix->pos;
        return m_posSimple;
    }

    void CallSetIsStatic(bool isStatic)
    {
        using SetIsStatic_t = void(__thiscall *)(CEntityRaw *, bool);
        if (vtable)
        {
            uintptr_t vtableAddr = reinterpret_cast<uintptr_t>(vtable);
            uintptr_t fnAddr = *reinterpret_cast<uintptr_t *>(vtableAddr + 4 * sizeof(void *));
            if (fnAddr)
            {
                reinterpret_cast<SetIsStatic_t>(fnAddr)(this, isStatic);
            }
        }
    }

    void WakeUpPhysics()
    {
        CallSetIsStatic(false);
        m_nFlags &= ~(1 << 2); // Снимаем bIsStatic
        m_nFlags |= (1 << 0);  // Включаем bUsesCollision

        // Снимаем заморозку движения и бесконечную массу, включаем жёсткие коллизии
        m_nPhysicalFlags &= ~(0x20 | 0x40 | 0x2000);
        m_nPhysicalFlags |= (0x8 | 0x10000000); // PHYSICAL_COLLIDABLE | PHYSICAL_CANBECOLLIDEDWITH

        // Добавляем объект в список подвижных сущностей (m_pMovingList по +0xB4)
        void *pMovingList = *reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(this) + 0xB4);
        if (!pMovingList)
        {
            using AddToMovingList_t = void(__thiscall *)(CEntityRaw *);
            reinterpret_cast<AddToMovingList_t>(0x542800)(this);
        }
    }
};

// Прототипы игровых функций
typedef void(__cdecl *WorldProcess_t)();
typedef bool(__cdecl *ProcessLineOfSight_t)(
    const CVector &origin, const CVector &target,
    CColPoint &outColPoint, CEntityRaw *&outEntity,
    bool buildings, bool vehicles, bool peds, bool objects,
    bool dummies, bool doSeeThroughCheck, bool doCameraIgnoreCheck, bool doShootThroughCheck);
typedef CEntityRaw *(__cdecl *FindPlayerPed_t)(int playerId);
typedef void(__cdecl *RegisterCorona_t)(
    uint32_t id, CEntityRaw *attachTo, uint8_t r, uint8_t g, uint8_t b, uint8_t alpha,
    const CVector &pos, float radius, float farClip, uint8_t coronaType, uint8_t flareType,
    bool enableReflection, bool checkObstacles, int unused, float angle, bool longDistance,
    float nearClip, uint8_t fadeState, float fadeSpeed, bool onlyFromBelow, bool reflectionDelay);
typedef void(__cdecl *HudDraw_t)();

WorldProcess_t oWorldProcess = nullptr;
HudDraw_t oHudDraw = nullptr;

// Состояние гравитационной пушки
CEntityRaw *g_pTargetEntity = nullptr;
CEntityRaw *g_pGrabbedEntity = nullptr;
float g_fHoldDistance = 6.5f;
bool g_bPrevGrabKey = false;
bool g_bPrevFireKey = false;

inline RwMatrix *GetActiveRwCameraMatrix()
{
    uintptr_t rwCam = *reinterpret_cast<uintptr_t *>(ADDR_SCENE_RWCAMERA);
    if (!rwCam)
        return nullptr;
    uintptr_t rwFrame = *reinterpret_cast<uintptr_t *>(rwCam + 0x04);
    if (!rwFrame)
        return nullptr;
    return reinterpret_cast<RwMatrix *>(rwFrame + 0x50);
}

bool IsEntityValid(CEntityRaw *ent)
{
    if (!ent)
        return false;
    if (IsBadReadPtr(ent, sizeof(CEntityRaw)))
        return false;
    uint8_t type = ent->GetType();
    if (type != 2 && type != 4)
        return false; // Только машины (2) и физические объекты (4)
    if (ent->m_nFlags & (1 << 11))
        return false; // bRemoveFromWorld
    return true;
}

void DrawGravEffect(const CVector &pos, uint8_t r, uint8_t g, uint8_t b, float radius)
{
    auto fnRegisterCorona = reinterpret_cast<RegisterCorona_t>(ADDR_REGISTER_CORONA);
    fnRegisterCorona(
        0x777100, nullptr, r, g, b, 230,
        pos, radius, 150.0f, 1, 0,
        false, false, 0, 0.0f, false,
        0.5f, 0, 15.0f, false, false);
}

void ReleaseGrabbedEntity(const CVector &launchVelocity)
{
    if (!g_pGrabbedEntity)
        return;

    if (IsEntityValid(g_pGrabbedEntity))
    {
        // Возвращаем гравитацию и жёсткие коллизии, чтобы коробки и заборы не проваливались под землю
        g_pGrabbedEntity->m_nFlags |= (1 << 0);
        g_pGrabbedEntity->m_nPhysicalFlags |= (0x2 | 0x8 | 0x10000000);
        g_pGrabbedEntity->m_vecMoveSpeed = launchVelocity;
    }
    g_pGrabbedEntity = nullptr;
}

CEntityRaw *FindGravityTarget(const CVector &camPos, const CVector &camDir, const CVector &camRight, const CVector &camUp, CEntityRaw *player, CVector &outHitPos)
{
    auto fnLineOfSight = reinterpret_cast<ProcessLineOfSight_t>(ADDR_PROCESS_LINE_OF_SIGHT);

    const float spread = 0.055f;
    std::array<CVector, 5> dirs = {{camDir,
                                    camDir + camRight * spread,
                                    camDir - camRight * spread,
                                    camDir + camUp * spread,
                                    camDir - camUp * spread}};

    for (const auto &dir : dirs)
    {
        CVector rayStart = camPos + dir * 2.0f;
        CVector rayEnd = camPos + dir * 45.0f;

        CColPoint colPoint{};
        CEntityRaw *hitEntity = nullptr;

        bool hit = fnLineOfSight(
            rayStart, rayEnd, colPoint, hitEntity,
            true, true, false, true,
            false, false, true, false);

        if (hit && hitEntity && hitEntity != player && IsEntityValid(hitEntity))
        {
            outHitPos = colPoint.m_vecPoint;
            return hitEntity;
        }
    }

    return nullptr;
}

void UpdateGravityGun()
{
    DWORD fgPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
    if (fgPid != GetCurrentProcessId())
        return;

    auto fnFindPlayerPed = reinterpret_cast<FindPlayerPed_t>(ADDR_FIND_PLAYER_PED);
    CEntityRaw *player = fnFindPlayerPed(-1);
    RwMatrix *camMat = GetActiveRwCameraMatrix();
    if (!player || !camMat)
        return;

    CVector camPos = camMat->pos;
    CVector camDir = camMat->at;

    bool grabKey = ((GetAsyncKeyState('E') & 0x8000) != 0) || ((GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0);
    bool fireKey = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;

    bool grabPressed = grabKey && !g_bPrevGrabKey;
    bool firePressed = fireKey && !g_bPrevFireKey;
    g_bPrevGrabKey = grabKey;
    g_bPrevFireKey = fireKey;

    g_pTargetEntity = nullptr;

    // 1. Режим удержания объекта
    if (g_pGrabbedEntity)
    {
        if (!IsEntityValid(g_pGrabbedEntity))
        {
            g_pGrabbedEntity = nullptr;
            return;
        }

        // Отпустить по повторному нажатию E / СКМ
        if (grabPressed)
        {
            ReleaseGrabbedEntity({0.0f, 0.0f, 0.01f});
            return;
        }

        // Выстрел по ЛКМ
        if (firePressed)
        {
            ReleaseGrabbedEntity(camDir * 1.25f);
            return;
        }

        // Приблизить (F) / Отдалить (R)
        if (GetAsyncKeyState('R') & 0x8000)
            g_fHoldDistance += 0.22f;
        if (GetAsyncKeyState('F') & 0x8000)
            g_fHoldDistance -= 0.22f;
        if (g_fHoldDistance < 3.5f)
            g_fHoldDistance = 3.5f;
        if (g_fHoldDistance > 35.0f)
            g_fHoldDistance = 35.0f;

        CVector targetPos = camPos + camDir * g_fHoldDistance;
        CVector curPos = g_pGrabbedEntity->GetPosition();
        CVector diff = targetPos - curPos;

        g_pGrabbedEntity->WakeUpPhysics();
        g_pGrabbedEntity->m_nPhysicalFlags &= ~0x2; // Выключаем гравитацию пока держим

        CVector desiredVel = diff * 0.24f;
        float speed = desiredVel.Length();
        if (speed > 1.25f)
        {
            desiredVel = desiredVel * (1.25f / speed);
        }

        g_pGrabbedEntity->m_vecMoveSpeed = desiredVel;
        g_pGrabbedEntity->m_vecTurnSpeed = g_pGrabbedEntity->m_vecTurnSpeed * 0.85f;

        DrawGravEffect(curPos, 255, 130, 20, 1.5f);
        return;
    }

    // 2. Режим поиска цели перед камерой
    CVector hitPos{};
    CEntityRaw *target = FindGravityTarget(camPos, camDir, camMat->right, camMat->up, player, hitPos);
    if (target)
    {
        g_pTargetEntity = target;
        DrawGravEffect(hitPos, 40, 190, 255, 1.0f);
        if (grabPressed)
        {
            g_pGrabbedEntity = target;
            g_fHoldDistance = (target->GetPosition() - camPos).Length();
            if (g_fHoldDistance < 4.0f)
                g_fHoldDistance = 4.0f;
            if (g_fHoldDistance > 25.0f)
                g_fHoldDistance = 25.0f;
            g_pGrabbedEntity->WakeUpPhysics();
        }
    }
}
void DrawCrosshair(IDirect3DDevice9 *device)
{
    D3DVIEWPORT9 vp;
    if (FAILED(device->GetViewport(&vp)))
        return;
    LONG cx = (LONG)(vp.Width / 2);
    LONG cy = (LONG)(vp.Height / 2);
    auto drawRect = [&](LONG x1, LONG y1, LONG x2, LONG y2, D3DCOLOR color)
    {
        D3DRECT rect = {x1, y1, x2, y2};
        device->Clear(1, &rect, D3DCLEAR_TARGET, color, 0.0f, 0);
    };
    if (g_pGrabbedEntity)
    {
        D3DCOLOR col = D3DCOLOR_XRGB(255, 140, 20);
        drawRect(cx - 3, cy - 3, cx + 3, cy + 3, col);
        drawRect(cx - 16, cy - 8, cx - 14, cy + 8, col);
        drawRect(cx + 14, cy - 8, cx + 16, cy + 8, col);
        drawRect(cx - 16, cy - 8, cx - 10, cy - 6, col);
        drawRect(cx - 16, cy + 6, cx - 10, cy + 8, col);
        drawRect(cx + 10, cy - 8, cx + 16, cy - 6, col);
        drawRect(cx + 10, cy + 6, cx + 16, cy + 8, col);
    }
    else if (g_pTargetEntity)
    {
        D3DCOLOR col = D3DCOLOR_XRGB(40, 200, 255);
        drawRect(cx - 8, cy - 1, cx + 8, cy + 1, col);
        drawRect(cx - 1, cy - 8, cx + 1, cy + 8, col);
        drawRect(cx - 13, cy - 6, cx - 11, cy + 6, col);
        drawRect(cx + 11, cy - 6, cx + 13, cy + 6, col);
    }
    else
    {
        D3DCOLOR col = D3DCOLOR_XRGB(190, 200, 215);
        drawRect(cx - 2, cy - 2, cx + 2, cy + 2, col);
        drawRect(cx - 10, cy - 4, cx - 8, cy + 4, col);
        drawRect(cx + 8, cy - 4, cx + 10, cy + 4, col);
    }
}
void __cdecl hkWorldProcess()
{
    oWorldProcess();
    UpdateGravityGun();
}
void __cdecl hkHudDraw()
{
    oHudDraw();
    uintptr_t devPtr = (uintptr_t)ADDR_D3D9_DEVICE;
    IDirect3DDevice9 *device = *(IDirect3DDevice9 **)devPtr;
    if (device)
    {
        DrawCrosshair(device);
    }
}
DWORD WINAPI InitThread(LPVOID)
{
    while (*(uintptr_t*)ADDR_D3D9_DEVICE == 0)
    {
        Sleep(100);
    }
    if (MH_Initialize() == MH_OK)
    {
        MH_CreateHook((void *)ADDR_WORLD_PROCESS, (void *)&hkWorldProcess, (void **)&oWorldProcess);
        MH_CreateHook((void *)ADDR_CHUD_DRAW, (void *)&hkHudDraw, (void **)&oHudDraw);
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