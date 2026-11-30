#pragma once
#include "RocketPhysics.h"

namespace RocketRenderer {
    void Render(const RocketPhysics& rocket, const RocketControls& controls);
    void RenderLandingPad(const Vec3& center, float groundZ, float padRadius = 14.0f);
    void RenderTrajectory(const RocketPhysics& rocket, const Vec3& padCenter, float groundZ);
}
