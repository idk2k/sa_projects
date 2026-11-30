#pragma once
#include "Math3D.h"

namespace RocketAudio {
    void Init();
    void Shutdown();
    void Update(const Vec3& rocketPos, const Vec3& rocketVel, float throttle, float altitudeAGL, bool isActive);
    void TriggerSonicBoom(const Vec3& pos);
    const char* GetDebugStatus();
}
