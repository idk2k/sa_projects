#include "GtaEngine.h"
#include <cmath>

namespace
{
    struct RwV3d
    {
        float x, y, z;
    };
    struct RwMatrix
    {
        RwV3d right;
        uint32_t flags;
        RwV3d up;
        uint32_t pad1;
        RwV3d at;
        uint32_t pad2;
        RwV3d pos;
        uint32_t pad3;
    };

    float &CTimer_ms_fTimeStep = *(float *)0xB7CB5C;
    bool &CTimer_m_UserPause = *(bool *)0xB7CB49;
    bool &CTimer_m_CodePause = *(bool *)0xB7CB48;
    void **CModelInfo_ms_modelInfoPtrs = (void **)0xA9B0C8;
    void *&Scene_world = *(void **)0xC17038;
    uintptr_t TheCamera = 0xB6F028;

    struct RocketRenderHandle
    {
        void *rwObject = nullptr;       // RpAtomic* или RpClump*
        uint8_t *customFrame = nullptr; // Изолированный буфер RwFrame (0xB0 байт)
        bool isClump = false;
    };

    void InitRwMatrixIdentity(RwMatrix *m)
    {
        if (!m)
            return;
        m->right = {1.0f, 0.0f, 0.0f};
        m->flags = 0x00020003;
        m->up = {0.0f, 1.0f, 0.0f};
        m->pad1 = 0;
        m->at = {0.0f, 0.0f, 1.0f};
        m->pad2 = 0;
        m->pos = {0.0f, 0.0f, 0.0f};
        m->pad3 = 0;
    }

    uint8_t *CreateIsolatedRwFrame()
    {
        uint8_t *frame = new uint8_t[0xB0]();
        uintptr_t listAddr = (uintptr_t)frame + 0x90;
        *(uintptr_t *)(frame + 0x90) = listAddr;
        *(uintptr_t *)(frame + 0x94) = listAddr;
        *(void **)(frame + 0xA0) = frame;

        InitRwMatrixIdentity((RwMatrix *)(frame + 0x10));
        InitRwMatrixIdentity((RwMatrix *)(frame + 0x50));
        return frame;
    }

    using FindPlayerPed_t = void *(__cdecl *)(int playerId);
    using FindGroundZForCoord_t = float(__cdecl *)(float x, float y);
    using RequestModel_t = void(__cdecl *)(int modelId, int flags);
    using LoadAllRequestedModels_t = void(__cdecl *)(bool onlyPriority);
    using RpAtomicDestroy_t = int(__cdecl *)(void *atomic);
    using RpClumpDestroy_t = int(__cdecl *)(void *clump);
    using RwFrameCreate_t = void *(__cdecl *)();
    using RwFrameDestroy_t = int(__cdecl *)(void *frame);
    using RpAtomicSetFrame_t = void *(__cdecl *)(void *atomic, void *frame);

    using RwFrameUpdateObjects_t = void *(__cdecl *)(void *frame);
    using AtomicDefaultRenderCB_t = void *(__cdecl *)(void *atomic);
    using RpClumpRender_t = void *(__cdecl *)(void *clump);
    using AddExplosion_t = char(__cdecl *)(void *victim, void *creator, int type, float x, float y, float z, unsigned int time, char usesSound, float cameraShake, char isVisible);
    using RegisterCorona_t = void(__cdecl *)(unsigned int id, void *attachTo, unsigned char r, unsigned char g, unsigned char b, unsigned char a, RwV3d const &pos, float radius, float farClip, int coronaType, int flaretype, bool enableReflection, bool checkObstacles, int _param_not_used, float angle, bool longDistance, float nearClip, unsigned char fadeState, float fadeSpeed, bool onlyFromBelow, bool reflectionDelay);

    using CFont_SetScale_t = void(__cdecl *)(float w, float h);
    using CFont_SetColor_t = void(__cdecl *)(RwRGBA *color);
    using CFont_SetFontStyle_t = void(__cdecl *)(short style);
    using CFont_SetWrapx_t = void(__cdecl *)(float value);
    using CFont_SetDropShadow_t = void(__cdecl *)(short value);
    using CFont_SetProportional_t = void(__cdecl *)(bool on);
    using CFont_SetBackground_t = void(__cdecl *)(bool background, bool backgroundOnlyText);
    using CFont_SetOrientation_t = void(__cdecl *)(int alignment);
    using CFont_PrintString_t = void(__cdecl *)(float x, float y, const char *text);

    auto FindPlayerPed = (FindPlayerPed_t)0x56E210;
    auto FindGroundZForCoord = (FindGroundZForCoord_t)0x569660;
    auto RequestModel = (RequestModel_t)0x4087E0;
    auto LoadAllRequestedModels = (LoadAllRequestedModels_t)0x40EA10;
    auto RpAtomicDestroy = (RpAtomicDestroy_t)0x749DC0;
    auto RpClumpDestroy = (RpClumpDestroy_t)0x749F70;
    auto RwFrameCreate = (RwFrameCreate_t)0x7F0410;
    auto RwFrameDestroy = (RwFrameDestroy_t)0x7F05A0;
    auto RpAtomicSetFrame = (RpAtomicSetFrame_t)0x74BF20;
    auto RwFrameUpdateObjects = (RwFrameUpdateObjects_t)0x7F0910;
    auto AtomicDefaultRenderCB = (AtomicDefaultRenderCB_t)0x7491C0;
    auto RpClumpRender = (RpClumpRender_t)0x749B20;
    auto AddExplosion = (AddExplosion_t)0x736A50;
    auto RegisterCorona = (RegisterCorona_t)0x6FC580;

    auto CFont_SetScale = (CFont_SetScale_t)0x719380;
    auto CFont_SetColor = (CFont_SetColor_t)0x719430;
    auto CFont_SetFontStyle = (CFont_SetFontStyle_t)0x719490;
    auto CFont_SetWrapx = (CFont_SetWrapx_t)0x7194D0;
    auto CFont_SetDropShadow = (CFont_SetDropShadow_t)0x719570;
    auto CFont_SetProportional = (CFont_SetProportional_t)0x7195B0;
    auto CFont_SetBackground = (CFont_SetBackground_t)0x7195C0;
    auto CFont_SetOrientation = (CFont_SetOrientation_t)0x719610;
    auto CFont_PrintString = (CFont_PrintString_t)0x71A700;

}

namespace GtaEngine
{

    bool IsGameReady()
    {
        return (*(int *)0xC8D4C0 == 9) && (Scene_world != nullptr) && (FindPlayerPed(-1) != nullptr);
    }

    bool IsPaused()
    {
        return CTimer_m_UserPause || CTimer_m_CodePause;
    }

    float GetDeltaTime()
    {
        float dt = CTimer_ms_fTimeStep / 50.0f;
        if (dt <= 0.0f || dt > 0.1f)
            dt = 0.02f;
        return dt;
    }

    Vec3 GetPlayerPosition()
    {
        void *ped = FindPlayerPed(-1);
        if (!ped)
            return Vec3(0.0f, 0.0f, 10.0f);
        uintptr_t mat = *(uintptr_t *)((uintptr_t)ped + 0x14);
        if (!mat)
            return Vec3(0.0f, 0.0f, 10.0f);
        return Vec3(
            *(float *)(mat + 0x30),
            *(float *)(mat + 0x34),
            *(float *)(mat + 0x38));
    }

    float GetGroundZ(float x, float y)
    {
        return FindGroundZForCoord(x, y);
    }

    void *SpawnRocketClump(int modelId)
    {
        RequestModel(modelId, 2);
        LoadAllRequestedModels(false);

        void *modelInfo = CModelInfo_ms_modelInfoPtrs[modelId];
        if (!modelInfo)
            return nullptr;

        void **vtable = *(void ***)modelInfo;

        using GetModelType_t = uint8_t(__thiscall *)(void *self);
        using CreateInstance_t = void *(__thiscall *)(void *self);

        auto GetModelType = (GetModelType_t)(*(vtable + 4));
        auto CreateInstance = (CreateInstance_t)(*(vtable + 11));

        uint8_t modelType = GetModelType(modelInfo);
        void *rwObj = CreateInstance(modelInfo);
        if (!rwObj)
            return nullptr;

        // Правильное смещение RwObject::flags в RenderWare 3.6 = +0x02 (не +0x03!)
        uint8_t &objFlags = *(uint8_t *)((uintptr_t)rwObj + 0x02);
        objFlags |= 0x04; // rpATOMICRENDER

        auto *handle = new RocketRenderHandle();
        handle->rwObject = rwObj;

        if (modelType == 6)
        {
            handle->isClump = true;
            void *frame = *(void **)((uintptr_t)rwObj + 0x04);
            if (frame)
            {
                InitRwMatrixIdentity((RwMatrix *)((uintptr_t)frame + 0x10));
                InitRwMatrixIdentity((RwMatrix *)((uintptr_t)frame + 0x50));
            }
        }
        else
        {
            handle->isClump = false;
            handle->customFrame = CreateIsolatedRwFrame();
            *(void **)((uintptr_t)rwObj + 0x04) = handle->customFrame;
        }

        return handle;
    }

    void DestroyRocketClump(void *rawHandle)
    {
        if (!rawHandle)
            return;
        auto *handle = static_cast<RocketRenderHandle *>(rawHandle);
        // Освобождаем только наш изолированный буфер при выгрузке DLL, не трогая пулы RW
        delete[] handle->customFrame;
        delete handle;
    }

    void UpdateClumpTransform(void *rawHandle, const Vec3 &pos, const Quat &orient, float visualScale)
    {
        if (!rawHandle)
            return;
        auto *handle = static_cast<RocketRenderHandle *>(rawHandle);
        if (!handle->rwObject)
            return;

        void *frame = *(void **)((uintptr_t)handle->rwObject + 0x04);
        if (!frame)
            return;

        RwMatrix *modMat = (RwMatrix *)((uintptr_t)frame + 0x10);
        RwMatrix *ltmMat = (RwMatrix *)((uintptr_t)frame + 0x50);

        Vec3 locX = orient.Rotate(Vec3(1, 0, 0)) * visualScale;
        Vec3 locY = orient.Rotate(Vec3(0, 1, 0)) * visualScale;
        Vec3 locZ = orient.Rotate(Vec3(0, 0, 1)) * visualScale;

        modMat->right = {locX.x, locX.y, locX.z};
        modMat->up = {locZ.x, locZ.y, locZ.z};
        modMat->at = {-locY.x, -locY.y, -locY.z};
        modMat->pos = {pos.x, pos.y, pos.z};

        ltmMat->right = modMat->right;
        ltmMat->up = modMat->up;
        ltmMat->at = modMat->at;
        ltmMat->pos = modMat->pos;

        // Если это Clump, копируем мировую матрицу LTM и в первый дочерний фрейм (child по смещению +0x9C)
        if (handle->isClump)
        {
            void *childFrame = *(void **)((uintptr_t)frame + 0x9C);
            if (childFrame)
            {
                RwMatrix *childLtm = (RwMatrix *)((uintptr_t)childFrame + 0x50);
                *childLtm = *ltmMat;
            }
        }
        else
        {
            float *worldSphere = (float *)((uintptr_t)handle->rwObject + 0x2C);
            *(worldSphere + 0) = pos.x;
            *(worldSphere + 1) = pos.y;
            *(worldSphere + 2) = pos.z;
            *(worldSphere + 3) = 40.0f;
        }
    }

    void RenderRocketModel(void *rawHandle)
    {
        if (!rawHandle)
            return;
        auto *handle = static_cast<RocketRenderHandle *>(rawHandle);
        if (!handle->rwObject)
            return;

        // Включаем освещение мира для корректного рендера объекта вне очереди CWorld
        using SetLights_t = void(__cdecl *)(void *world);
        auto SetLightsWithTimeOfDayColour = (SetLights_t)0x7354E0;
        if (Scene_world)
        {
            SetLightsWithTimeOfDayColour(Scene_world);
        }

        if (handle->isClump)
        {
            RpClumpRender(handle->rwObject);
        }
        else
        {
            // Вызываем собственный renderCallBack атомика (смещение +0x10 в RpAtomic)
            auto renderCB = *(AtomicDefaultRenderCB_t *)((uintptr_t)handle->rwObject + 0x10);
            if (renderCB)
            {
                renderCB(handle->rwObject);
            }
            else
            {
                AtomicDefaultRenderCB(handle->rwObject);
            }
        }
    }

    void TriggerExplosion(const Vec3 &pos)
    {
        AddExplosion(nullptr, nullptr, 7, pos.x, pos.y, pos.z, 0, 1, 1.5f, 1);
    }

    void DrawGroundMarker(const Vec3 &pos, float radius, RwRGBA color)
    {
        RwV3d rwPos = {pos.x, pos.y, pos.z + 0.35f};
        RegisterCorona(
            0xFA1C09, nullptr,
            color.r, color.g, color.b, color.a,
            rwPos, radius, 450.0f,
            1, 0, false, false, 0, 0.0f, true, 0.5f, 0, 15.0f, false, false);
    }

    void SetCameraOrbit(const Vec3 &targetPos, float yaw, float pitch, float dist)
    {
        float cosP = std::cos(pitch);
        float sinP = std::sin(pitch);
        float cosY = std::cos(yaw);
        float sinY = std::sin(yaw);

        Vec3 camOffset(
            dist * cosP * sinY,
            -dist * cosP * cosY,
            dist * sinP);

        Vec3 camPos = targetPos + camOffset;
        Vec3 lookAt = targetPos + Vec3(0.0f, 0.0f, 1.5f);
        Vec3 forward = (lookAt - camPos).Normalized();
        Vec3 worldUp(0.0f, 0.0f, 1.0f);
        Vec3 right = Cross(forward, worldUp).Normalized();
        Vec3 up = Cross(right, forward).Normalized();

        // 1. Обновляем CSimpleTransform m_placement (+0x04)
        *(Vec3 *)(TheCamera + 0x04) = camPos;

        // 2. Разыменовываем УКАЗАТЕЛЬ CMatrixLink* m_matrix (+0x14), не затирая его!
        RwMatrix *camMat = *(RwMatrix **)(TheCamera + 0x14);
        if (camMat)
        {
            camMat->right = {right.x, right.y, right.z};
            camMat->up = {forward.x, forward.y, forward.z};
            camMat->at = {up.x, up.y, up.z};
            camMat->pos = {camPos.x, camPos.y, camPos.z};
        }

        // 3. Обновляем матрицу RwFrame у RwCamera (TheCamera + 0x954 -> parentFrame + 0x04)
        uintptr_t rwCamera = *(uintptr_t *)(TheCamera + 0x954);
        if (rwCamera)
        {
            uintptr_t rwFrame = *(uintptr_t *)(rwCamera + 0x04);
            if (rwFrame)
            {
                RwMatrix *mod = (RwMatrix *)(rwFrame + 0x10);
                RwMatrix *ltm = (RwMatrix *)(rwFrame + 0x50);

                mod->right = {-right.x, -right.y, -right.z};
                mod->up = {up.x, up.y, up.z};
                mod->at = {forward.x, forward.y, forward.z};
                mod->pos = {camPos.x, camPos.y, camPos.z};

                ltm->right = mod->right;
                ltm->up = mod->up;
                ltm->at = mod->at;
                ltm->pos = mod->pos;
            }
        }
    }

    void DrawHudText(float x, float y, const char *text, RwRGBA color)
    {
        CFont_SetOrientation(1);
        CFont_SetFontStyle(1);
        CFont_SetScale(0.42f, 0.95f);
        CFont_SetWrapx(1920.0f);
        CFont_SetProportional(true);
        CFont_SetDropShadow(1);
        CFont_SetBackground(false, false);
        CFont_SetColor(&color);
        CFont_PrintString(x, y, text);
    }

    void SetCameraLookFromGround(const Vec3 &groundCamPos, const Vec3 &targetPos)
    {
        Vec3 forward = (targetPos - groundCamPos).Normalized();
        Vec3 worldUp(0.0f, 0.0f, 1.0f);
        // Защита от вырождения, если ракета строго в зените над головой
        if (std::fabs(Dot(forward, worldUp)) > 0.995f)
        {
            worldUp = Vec3(0.0f, 1.0f, 0.0f);
        }
        Vec3 right = Cross(forward, worldUp).Normalized();
        Vec3 up = Cross(right, forward).Normalized();

        *(Vec3 *)(TheCamera + 0x04) = groundCamPos;

        RwMatrix *camMat = *(RwMatrix **)(TheCamera + 0x14);
        if (camMat)
        {
            camMat->right = {right.x, right.y, right.z};
            camMat->up = {forward.x, forward.y, forward.z};
            camMat->at = {up.x, up.y, up.z};
            camMat->pos = {groundCamPos.x, groundCamPos.y, groundCamPos.z};
        }

        uintptr_t rwCamera = *(uintptr_t *)(TheCamera + 0x954);
        if (rwCamera)
        {
            uintptr_t rwFrame = *(uintptr_t *)(rwCamera + 0x04);
            if (rwFrame)
            {
                RwMatrix *mod = (RwMatrix *)(rwFrame + 0x10);
                RwMatrix *ltm = (RwMatrix *)(rwFrame + 0x50);

                mod->right = {-right.x, -right.y, -right.z};
                mod->up = {up.x, up.y, up.z};
                mod->at = {forward.x, forward.y, forward.z};
                mod->pos = {groundCamPos.x, groundCamPos.y, groundCamPos.z};

                ltm->right = mod->right;
                ltm->up = mod->up;
                ltm->at = mod->at;
                ltm->pos = mod->pos;
            }
        }
    }

    Vec3 GetCameraPosition()
    {
        typedef Vec3 *(__thiscall * tGetGameCamPosition)(void *pThis);
        Vec3 *camPos = ((tGetGameCamPosition)0x50AE50)((void *)0xB6F028);
        if (camPos)
        {
            return *camPos;
        }
        return GetPlayerPosition();
    }

}