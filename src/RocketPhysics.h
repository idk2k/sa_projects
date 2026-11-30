#pragma once
#include "Math3D.h"

enum class RocketState {
    Inactive,
    Flying,
    Landed,
    Crashed
};

struct RocketControls {
    float pitch    = 0.0f; // [-1 .. 1]
    float yaw      = 0.0f; // [-1 .. 1]
    float roll     = 0.0f; // [-1 .. 1]
    float throttle = 0.0f; // [ 0 .. 1]
};

class RocketPhysics {
public:
    RocketState state = RocketState::Inactive;

    // Параметры конструкции Falcon 9 (отточенная физика)
    float dryMass      = 20000.0f;   // 20 тонн сухая масса
    float maxFuelMass  = 10000.0f;   // 18 тонн топлива (~34 сек работы двигателя)
    float height       = 14.0f;      // 14 метров
    float radius       = 0.95f;      // 0.95 метра
    float maxThrust    = 950000.0f;  // 950 кН — мощный импульс для позднего Hover Slam у земли
    float fuelBurnRate = 520.0f;     // кг/с
    float maxGimbalDeg = 12.0f;       // град
    float rcsTorque    = 0.0f;  // Мощные газовые и решетчатые рули для чёткой перекладки
    float gravity      = 9.81f;      // м/с^2

    // Состояние 6-DOF
    Vec3  pos;
    Vec3  vel;
    Quat  orient;
    Vec3  angVel;
    float fuelMass = 0.0f;
    float throttle = 0.0f;

    // Телеметрия
    float groundZ     = 0.0f;
    float altitudeAGL = 0.0f;
    float tiltDeg     = 0.0f;

    void Reset(const Vec3& startPos, const Vec3& startVel, float initialGroundZ);
    void Step(float dt, const RocketControls& ctrl, float currentGroundZ);
};
