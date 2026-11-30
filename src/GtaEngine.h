#pragma once
#include <cstdint>
#include "Math3D.h"

struct RwRGBA
{
    uint8_t r, g, b, a;
};

namespace GtaEngine
{
    bool IsGameReady();
    bool IsPaused();
    float GetDeltaTime();

    Vec3 GetPlayerPosition();
    float GetGroundZ(float x, float y);

    void *SpawnRocketClump(int modelId);
    void DestroyRocketClump(void *handle);
    void UpdateClumpTransform(void *handle, const Vec3 &pos, const Quat &orient, float visualScale = 3.5f);
    void RenderRocketModel(void *handle);

    void TriggerExplosion(const Vec3 &pos);
    void DrawGroundMarker(const Vec3 &pos, float radius, RwRGBA color);
    void SetCameraOrbit(const Vec3 &targetPos, float yaw, float pitch, float dist);
    void DrawHudText(float x, float y, const char *text, RwRGBA color);

    void SetCameraLookFromGround(const Vec3 &groundCamPos, const Vec3 &targetPos);

    Vec3 GetCameraPosition();

}
