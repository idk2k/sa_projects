#include "RocketPhysics.h"

void RocketPhysics::Reset(const Vec3& startPos, const Vec3& startVel, float initialGroundZ) {
    pos         = startPos;
    vel         = startVel;
    orient      = Quat(1.0f, 0.0f, 0.0f, 0.0f);
    angVel      = Vec3(0.0f, 0.0f, 0.0f);
    fuelMass    = maxFuelMass;
    throttle    = 0.0f;
    groundZ     = initialGroundZ;
    altitudeAGL = pos.z - (height * 0.5f) - groundZ;
    tiltDeg     = 0.0f;
    state       = RocketState::Flying;
}

void RocketPhysics::Step(float dt, const RocketControls& ctrl, float currentGroundZ) {
    if (state != RocketState::Flying) return;

    groundZ = currentGroundZ;

    // Инерция турбонасоса
    float targetThrottle = std::clamp(ctrl.throttle, 0.0f, 1.0f);
    float spoolRate = (targetThrottle > throttle) ? 4.0f : 3.2f; // раскрутка и сброс тяги
    float maxDelta = spoolRate * dt;
    if (targetThrottle > throttle) {
        throttle = std::min(targetThrottle, throttle + maxDelta);
    } else {
        throttle = std::max(targetThrottle, throttle - maxDelta);
    }



    const int substeps = 4;
    const float h = dt / (float)substeps;

    for (int s = 0; s < substeps; ++s) {
        float totalMass = dryMass + fuelMass;

        float I_xy = (1.0f / 12.0f) * totalMass * (3.0f * radius * radius + height * height);
        float I_z  = 0.5f * totalMass * radius * radius;
        Vec3 invInertia(1.0f / I_xy, 1.0f / I_xy, 1.0f / I_z);

        float activeThrottle = (fuelMass > 0.0f) ? throttle : 0.0f;
        if (activeThrottle > 0.0f) {
            fuelMass -= fuelBurnRate * activeThrottle * h;
            if (fuelMass <= 0.0f) {
                fuelMass = 0.0f;
                activeThrottle = 0.0f;
            }
        }

        float thrustMag = maxThrust * activeThrottle;

        // 1. Вектор тяги в локальных координатах (TVC согласован с RCS)
        float maxGimbalRad = maxGimbalDeg * (3.14159265f / 180.0f);
        float gimbalX = std::clamp(ctrl.pitch, -1.0f, 1.0f) * maxGimbalRad;
        float gimbalY = std::clamp(ctrl.yaw,   -1.0f, 1.0f) * maxGimbalRad;

        Vec3 localThrustDir(
            -std::sin(gimbalY),
            std::sin(gimbalX),
            std::cos(gimbalX) * std::cos(gimbalY)
        );
        localThrustDir = localThrustDir.Normalized();
        Vec3 localThrustForce = localThrustDir * thrustMag;

        Vec3 rNozzle(0.0f, 0.0f, -height * 0.42f);
        Vec3 localTorque = Cross(rNozzle, localThrustForce);

        // 2. Газовые рули (RCS) и решетчатые рули (Grid Fins)
        localTorque.x += std::clamp(ctrl.pitch, -1.0f, 1.0f) * rcsTorque;
        localTorque.y += std::clamp(ctrl.yaw,   -1.0f, 1.0f) * rcsTorque;
        localTorque.z += std::clamp(ctrl.roll,  -1.0f, 1.0f) * (rcsTorque * 0.35f);

        // Сбалансированное аэродинамическое демпфирование вращения
        localTorque -= angVel * 18000.0f;

        Vec3 I_w(angVel.x * I_xy, angVel.y * I_xy, angVel.z * I_z);
        Vec3 gyroscopic = Cross(angVel, I_w);
        Vec3 angAccel(
            (localTorque.x - gyroscopic.x) * invInertia.x,
            (localTorque.y - gyroscopic.y) * invInertia.y,
            (localTorque.z - gyroscopic.z) * invInertia.z
        );

        angVel += angAccel * h;

        Quat omegaQuat(0.0f, angVel.x, angVel.y, angVel.z);
        Quat qDot = orient * omegaQuat;
        orient.w += 0.5f * qDot.w * h;
        orient.x += 0.5f * qDot.x * h;
        orient.y += 0.5f * qDot.y * h;
        orient.z += 0.5f * qDot.z * h;
        orient.Normalize();

        Vec3 worldThrust = orient.Rotate(localThrustForce);
        Vec3 worldGravity(0.0f, 0.0f, -totalMass * gravity);

        // 3. Реалистичное сопротивление воздуха (без торможения "в киселе" при горизонтальном полёте)
        Vec3 localVel = orient.Unrotate(vel);
        float rho = 1.225f;
        float areaCross = 3.14159f * radius * radius;
        float areaSide  = 2.0f * radius * height;

        // В горизонтальном падении (Belly Flop) корпус + закрылки создают высокий Cd (~2.4)
        Vec3 localDrag(
            -0.5f * rho * localVel.x * std::fabs(localVel.x) * 2.4f * areaSide,
            -0.5f * rho * localVel.y * std::fabs(localVel.y) * 2.4f * areaSide,
            -0.5f * rho * localVel.z * std::fabs(localVel.z) * 0.55f * areaCross
        );
        Vec3 worldDrag = orient.Rotate(localDrag);



        Vec3 totalForce = worldThrust + worldGravity + worldDrag;
        vel += (totalForce / totalMass) * h;
        pos += vel * h;

        Vec3 upAxis = orient.Rotate(Vec3(0, 0, 1));
        float cosTilt = std::clamp(upAxis.z, -1.0f, 1.0f);
        tiltDeg = std::acos(cosTilt) * (180.0f / 3.14159265f);

        float lowestZ = pos.z - (height * 0.5f) * std::fabs(upAxis.z)
                              - radius * std::sqrt(std::max(0.0f, 1.0f - upAxis.z * upAxis.z));
        altitudeAGL = lowestZ - groundZ;

        if (altitudeAGL <= 0.0f) {
            pos.z += -altitudeAGL;
            altitudeAGL = 0.0f;
            throttle = 0.0f;

            float vertSpeed  = std::fabs(vel.z);
            float horizSpeed = std::sqrt(vel.x * vel.x + vel.y * vel.y);

            if (vertSpeed <= 7.5f && horizSpeed <= 5.5f && tiltDeg <= 15.0f) {
                state = RocketState::Landed;
                // Посадочные опоры гасят остаточный наклон и ставят ступень ровно на площадку
                orient = Quat(1.0f, 0.0f, 0.0f, 0.0f);
                tiltDeg = 0.0f;
            } else {
                state = RocketState::Crashed;
            }

            vel    = Vec3(0, 0, 0);
            angVel = Vec3(0, 0, 0);
            break;
        }
    }
}
