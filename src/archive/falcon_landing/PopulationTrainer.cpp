#include "PopulationTrainer.h"
#include <cmath>
#include <algorithm>

using FloatVec = std::vector<float>;
using IntVec = std::vector<int>;
using NetVec = std::vector<NeuralNet>;

PopulationTrainer::PopulationTrainer() : rng(1337) {}

void PopulationTrainer::InitPopulation(const Vec3 &centerPos, float groundZ)
{
    agents.clear();
    agents.resize(populationSize);

    NeuralNet baseThrust({5, 24, 1});
    baseThrust.Randomize(rng, 0.4f);

    NeuralNet baseSteer({6, 24, 2});
    baseSteer.Randomize(rng, 0.4f);

    bestThrustBrain = baseThrust;
    bestSteerBrain = baseSteer;
    hasTrainedBrains = false;

    generation = 1;
    bestLandedEver = 0;
    bestPadError = 999.0f;
    bestVertSpeed = 999.0f;

    if (LoadBestBrains())
    {
        stage = CurriculumStage::Stage4_SoloDemo;
        SpawnGeneration(centerPos, groundZ);
        active = true;
        return;
    }

    // Градиентное обучение Backpropagation (расширено до 320м высоты и -60 м/с для перехвата после Flip Maneuver)
    std::uniform_real_distribution<float> posDist(-110.0f, 110.0f);
    std::uniform_real_distribution<float> velDist(-25.0f, 25.0f);
    std::uniform_real_distribution<float> altDist(0.0f, 460.0f);
    std::uniform_real_distribution<float> vzDist(-60.0f, 0.0f);
    std::uniform_real_distribution<float> fuelDist(0.15f, 1.0f);

    for (int step = 0; step < 12000; ++step)
    {
        float lr = 0.015f * (1.0f - (float)step / 14000.0f);

        // --- А. Обучаем SteerNet (Наведение в центр + выравнивание ниже 12м) ---
        float dx = posDist(rng);
        float dy = posDist(rng);
        float vx = velDist(rng);
        float vy = velDist(rng);
        float alt = altDist(rng);
        float normAlt = std::clamp(alt / 260.0f, 0.0f, 1.5f);

        FloatVec sIn = {
            std::clamp(dx / 70.0f, -2.0f, 2.0f),
            std::clamp(vx / 15.0f, -2.0f, 2.0f),
            normAlt,
            std::clamp(dy / 70.0f, -2.0f, 2.0f),
            std::clamp(vy / 15.0f, -2.0f, 2.0f),
            normAlt};

        // Целевая горизонтальная скорость к центру площадки + удержание в 0.0м
        float desiredVx = std::clamp(dx * 0.30f, -18.0f, 18.0f);
        float desiredVy = std::clamp(dy * 0.30f, -18.0f, 18.0f);

        float targetUpX = std::clamp((desiredVx - vx) * 0.075f, -1.0f, 1.0f);
        float targetUpY = std::clamp((desiredVy - vy) * 0.075f, -1.0f, 1.0f);

        bestSteerBrain.TrainStep(sIn, {targetUpX, targetUpY}, lr);

        // --- Б. Обучаем ThrustNet (Перехват скорости после Flip Maneuver начиная с 145м!) ---
        float tAlt = altDist(rng);
        float tVz = vzDist(rng);
        float tFuel = fuelDist(rng);
        float fallSpeed = std::max(0.1f, -tVz);
        float tti = std::clamp((tAlt / fallSpeed) / 8.0f, 0.0f, 2.0f);

        float idealVz = -(1.2f + std::sqrt(std::max(0.0f, tAlt) * 11.5f));
        float vzErr = tVz - idealVz;

        FloatVec tIn = {
            std::clamp(tAlt / 260.0f, 0.0f, 1.5f),
            std::clamp(tVz / 30.0f, -2.0f, 2.0f),
            std::clamp(vzErr / 18.0f, -2.0f, 2.0f),
            tti,
            tFuel};

        float estMass = 20000.0f + tFuel * 10000.0f;
        float hoverThrottle = (estMass * 9.81f) / 950000.0f;

        float desiredThrottle = 0.0f;
        if (tAlt < 260.0f && vzErr < 4.0f)
        {
            desiredThrottle = std::clamp(hoverThrottle + (-vzErr) * 0.16f, 0.0f, 1.0f);
        }
        float targetOutTanh = desiredThrottle * 2.0f - 1.0f;

        bestThrustBrain.TrainStep(tIn, {targetOutTanh}, lr);
    }

    hasTrainedBrains = true;

    for (int i = 0; i < populationSize; ++i)
    {
        agents.at(i).thrustNet = bestThrustBrain;
        agents.at(i).steerNet = bestSteerBrain;
        if (i > 3)
        {
            agents.at(i).thrustNet.Mutate(rng, 0.35f, 0.04f);
            agents.at(i).steerNet.Mutate(rng, 0.35f, 0.04f);
        }
    }

    stage = CurriculumStage::Stage3_Combined;
    SpawnGeneration(centerPos, groundZ);
    active = true;
}

void PopulationTrainer::SetStage(CurriculumStage newStage)
{
    stage = newStage;
    generation = 1;
    bestLandedEver = 0;
    bestPadError = 999.0f;
    bestVertSpeed = 999.0f;
    SpawnGeneration(padCenter, padGroundZ);
}

void PopulationTrainer::SpawnGeneration(const Vec3 &centerPos, float groundZ)
{
    padCenter = centerPos;
    padCenter2 = Vec3(centerPos.x + 36.0f, centerPos.y, centerPos.z);
    padGroundZ = groundZ;

    const float twoPi = 6.2831853f;
    std::uniform_real_distribution<float> jitter(-1.5f, 1.5f);

    // В SpawnGeneration (блок Stage4_SoloDemo):
    if (stage == CurriculumStage::Stage4_SoloDemo)
    {
        // Сохраняем рабочие мозги до resize, на случай если hasTrainedBrains == false
        NeuralNet fallbackThrust = hasTrainedBrains ? bestThrustBrain : agents.at(0).thrustNet;
        NeuralNet fallbackSteer = hasTrainedBrains ? bestSteerBrain : agents.at(0).steerNet;

        agents.resize(2);

        for (int k = 0; k < 2; ++k)
        {
            RocketAgent &ship = agents.at(k);
            ship.thrustNet = fallbackThrust;
            ship.steerNet = fallbackSteer;

            float sideDir = (k == 0) ? -1.0f : 1.0f;
            ship.targetPad = (k == 0) ? padCenter : padCenter2;

            Vec3 startPos(
                ship.targetPad.x + sideDir * 52.0f,
                ship.targetPad.y - 18.0f,
                padGroundZ + 420.0f);
            Vec3 startVel(0.0f, 1.8f, -15.0f);

            ship.physics.Reset(startPos, startVel, padGroundZ);

            float flipAngleRad = -sideDir * (85.0f * 3.14159265f / 180.0f);
            float halfA = flipAngleRad * 0.5f;
            ship.physics.orient = Quat(std::cos(halfA), 0.0f, std::sin(halfA), 0.0f);
            ship.physics.orient.Normalize();
            ship.physics.angVel = Vec3(0.0f, 0.0f, 0.0f);
            ship.physics.tiltDeg = 85.0f;

            ship.controls = RocketControls{};
            ship.thrustFitness = 0.0f;
            ship.steerFitness = 0.0f;
            ship.prevDistXY = 79.0f;
            ship.flightTime = 0.0f;
            ship.timedOut = false;
        }
        return;
    }

    if ((int)agents.size() != populationSize)
    {
        agents.resize(populationSize);
        for (int i = 0; i < populationSize; ++i)
        {
            agents.at(i).thrustNet = bestThrustBrain;
            agents.at(i).steerNet = bestSteerBrain;
            if (i > 3)
            {
                agents.at(i).thrustNet.Mutate(rng, 0.35f, 0.04f);
                agents.at(i).steerNet.Mutate(rng, 0.35f, 0.04f);
            }
        }
    }

    for (int i = 0; i < populationSize; ++i)
    {
        RocketAgent &ag = agents.at(i);
        ag.targetPad = padCenter;

        Vec3 startPos;
        Vec3 startVel;
        float initDist = 0.0f;

        if (stage == CurriculumStage::Stage1_HorizontalSteer)
        {
            float angle = (twoPi * i) / (float)populationSize;
            float rSpawn = 45.0f + (i % 4) * 10.0f;
            initDist = rSpawn;
            startPos = Vec3(
                padCenter.x + std::cos(angle) * rSpawn,
                padCenter.y + std::sin(angle) * rSpawn,
                padGroundZ + 120.0f);
            startVel = Vec3(jitter(rng), jitter(rng), 0.0f);
        }
        else if (stage == CurriculumStage::Stage2_VerticalThrust)
        {
            initDist = 0.0f;
            startPos = Vec3(
                padCenter.x,
                padCenter.y,
                padGroundZ + 200.0f + (i % 8) * 15.0f);
            startVel = Vec3(0.0f, 0.0f, -15.0f - (i % 4) * 3.0f);
        }
        else
        {
            // Стадия 3: Спавн на 420м по кругу радиусом 55..70м, носом К ЦЕНТРУ площадки!
            float angle = (twoPi * i) / (float)populationSize;
            float rSpawn = 55.0f + (i % 4) * 4.0f;
            initDist = rSpawn;

            float dirX = std::cos(angle);
            float dirY = std::sin(angle);

            startPos = Vec3(
                padCenter.x + dirX * rSpawn,
                padCenter.y + dirY * rSpawn,
                padGroundZ + 420.0f);
            startVel = Vec3(-dirX * 5.5f, -dirY * 5.5f, -15.0f);

            ag.physics.Reset(startPos, startVel, padGroundZ);

            // МИНУС 85 градусов — наклоняем носом строго К ЦЕНТРУ площадки!
            Vec3 tiltAxis(-dirY, dirX, 0.0f);
            float flipAngleRad = -85.0f * (3.14159265f / 180.0f);
            float halfA = flipAngleRad * 0.5f;
            ag.physics.orient = Quat(
                std::cos(halfA),
                tiltAxis.x * std::sin(halfA),
                tiltAxis.y * std::sin(halfA),
                0.0f);
            ag.physics.orient.Normalize();
            ag.physics.angVel = Vec3(0.0f, 0.0f, 0.0f);
            ag.physics.tiltDeg = 85.0f;

            ag.controls = RocketControls{};
            ag.thrustFitness = 0.0f;
            ag.steerFitness = 0.0f;
            ag.prevDistXY = initDist;
            ag.flightTime = 0.0f;
            ag.timedOut = false;
            continue;
        }

        ag.physics.Reset(startPos, startVel, padGroundZ);
        ag.physics.orient = Quat(1.0f, 0.0f, 0.0f, 0.0f);
        ag.physics.angVel = Vec3(0.0f, 0.0f, 0.0f);

        ag.controls = RocketControls{};
        ag.thrustFitness = 0.0f;
        ag.steerFitness = 0.0f;
        ag.prevDistXY = initDist;
        ag.flightTime = 0.0f;
        ag.timedOut = false;
    }
}

void PopulationTrainer::ComputeAgentControls(RocketAgent &agent)
{
    RocketPhysics &r = agent.physics;

    // Убираем осевое кручение вокруг себя
    r.angVel.z = 0.0f;
    r.orient.z = 0.0f;
    r.orient.Normalize();

    Vec3 upAxis = r.orient.Rotate(Vec3(0, 0, 1));

    float dx = agent.targetPad.x - r.pos.x;
    float dy = agent.targetPad.y - r.pos.y;
    float normAlt = std::clamp(r.altitudeAGL / 260.0f, 0.0f, 1.5f);

    // 1. SteerNet выдаёт целевой вектор наклона корпуса (targetTiltX, targetTiltY)
    FloatVec steerInputs = {
        std::clamp(dx / 70.0f, -2.0f, 2.0f),
        std::clamp(r.vel.x / 15.0f, -2.0f, 2.0f),
        normAlt,
        std::clamp(dy / 70.0f, -2.0f, 2.0f),
        std::clamp(r.vel.y / 15.0f, -2.0f, 2.0f),
        normAlt};
    FloatVec steerOut = agent.steerNet.Forward(steerInputs);

    // Ограничиваем максимальный наклон от нейросети (~22 градуса)
    float desiredUpX = std::clamp(steerOut.at(0), -1.0f, 1.0f) * 0.48f;
    float desiredUpY = std::clamp(steerOut.at(1), -1.0f, 1.0f) * 0.48f;

    // Ниже 28м активно гасим горизонтальную скорость (H/S -> 0 м/с) и выравниваем корпус к касанию
    if (r.altitudeAGL < 28.0f)
    {
        if (r.altitudeAGL > 3.5f)
        {
            // Контр-наклон против остаточной горизонтальной скорости + доводка в центр площадки
            float brakeTiltX = std::clamp(dx * 0.015f - r.vel.x * 0.055f, -0.22f, 0.22f);
            float brakeTiltY = std::clamp(dy * 0.015f - r.vel.y * 0.055f, -0.22f, 0.22f);
            float w = std::clamp((28.0f - r.altitudeAGL) / 14.0f, 0.0f, 1.0f);
            desiredUpX = desiredUpX * (1.0f - w) + brakeTiltX * w;
            desiredUpY = desiredUpY * (1.0f - w) + brakeTiltY * w;
        }
        else
        {
            // Последние 3.5 метра: строго вертикально на опоры
            float finalBlend = std::clamp((r.altitudeAGL - 0.5f) / 3.0f, 0.0f, 1.0f);
            desiredUpX *= finalBlend;
            desiredUpY *= finalBlend;
        }
    }

    // Фаза Belly Flop (выше 220м падаем брюхом вниз)
    // В ComputeAgentControls (единая логика для Stage 3 и Stage 4):
    bool isBellyFlopPhase = ((stage == CurriculumStage::Stage3_Combined || stage == CurriculumStage::Stage4_SoloDemo) && r.altitudeAGL > 260.0f);
    if (isBellyFlopPhase)
    {
        Vec3 toPadXY(dx, dy, 0.0f);
        float dLen = toPadXY.Length();
        if (dLen > 1.0f)
        {
            desiredUpX = (toPadXY.x / dLen) * 0.96f;
            desiredUpY = (toPadXY.y / dLen) * 0.96f;
        }
    }

    // Фаза Flip Maneuver (ниже 220м разворачиваемся в вертикаль)
    bool isFlipping = ((stage == CurriculumStage::Stage3_Combined || stage == CurriculumStage::Stage4_SoloDemo) && r.altitudeAGL <= 260.0f && r.tiltDeg > 20.0f);

    // Сбалансированный PD-регулятор (высокий gainD гасит инерцию, чтобы ракета не заваливалась после Flip!)
    float tvcBoost = (r.rcsTorque < 1000.0f) ? (1.0f / std::clamp(r.throttle, 0.35f, 1.0f)) : 1.0f;

    float gainP = (isFlipping ? 13.0f : ((r.altitudeAGL < 45.0f) ? 11.5f : 8.5f)) * tvcBoost;
    float gainD = (isFlipping ? 5.2f : ((r.altitudeAGL < 45.0f) ? 4.2f : 3.0f)) * tvcBoost;

    float cmdYaw = std::clamp((desiredUpX - upAxis.x) * gainP - r.angVel.y * gainD, -1.0f, 1.0f);
    float cmdPitch = std::clamp(-(desiredUpY - upAxis.y) * gainP - r.angVel.x * gainD, -1.0f, 1.0f);

    // 2. ThrustNet выдаёт целевую тягу двигателя [0..100%]
    float fallSpeed = std::max(0.1f, -r.vel.z);
    float timeToImpact = std::clamp((r.altitudeAGL / fallSpeed) / 8.0f, 0.0f, 2.0f);
    float fuelRatio = r.fuelMass / r.maxFuelMass;
    float idealVz = -(1.0f + std::sqrt(std::max(0.0f, r.altitudeAGL) * 13.0f));
    float vzErr = r.vel.z - idealVz;

    FloatVec thrustInputs = {
        normAlt,
        std::clamp(r.vel.z / 30.0f, -2.0f, 2.0f),
        std::clamp(vzErr / 18.0f, -2.0f, 2.0f),
        timeToImpact,
        fuelRatio};
    FloatVec thrustOut = agent.thrustNet.Forward(thrustInputs);

    float thrustThrottle = (thrustOut.at(0) + 1.0f) * 0.5f;
    if (thrustThrottle < 0.08f)
        thrustThrottle = 0.0f;

    if (thrustThrottle > 0.0f)
    {
        thrustThrottle = std::clamp(thrustThrottle / std::max(0.6f, upAxis.z), 0.0f, 1.0f);
    }

    if (stage == CurriculumStage::Stage1_HorizontalSteer)
    {
        agent.controls.pitch = cmdPitch;
        agent.controls.yaw = cmdYaw;
        agent.controls.roll = 0.0f;
        agent.controls.throttle = 0.65f;
        r.fuelMass = r.maxFuelMass;
    }
    else if (stage == CurriculumStage::Stage2_VerticalThrust)
    {
        r.orient = Quat(1, 0, 0, 0);
        r.angVel = Vec3(0, 0, 0);
        agent.controls.pitch = 0.0f;
        agent.controls.yaw = 0.0f;
        agent.controls.roll = 0.0f;
        agent.controls.throttle = (r.fuelMass > 0.0f) ? thrustThrottle : 0.0f;
    }
    else if (stage == CurriculumStage::Stage3_Combined || stage == CurriculumStage::Stage4_SoloDemo)
    {
        agent.controls.pitch = cmdPitch;
        agent.controls.yaw = cmdYaw;
        agent.controls.roll = 0.0f;

        if (isBellyFlopPhase)
        {
            agent.controls.throttle = 0.0f;
        }
        else if (r.tiltDeg > 35.0f)
        {
            agent.controls.throttle = (r.fuelMass > 0.0f) ? 0.35f : 0.0f;
        }
        else
        {
            // Точный профиль мягкого касания (почти 0 м/с у земли)
            float totalMass = r.dryMass + r.fuelMass;
            float hoverThrottle = (totalMass * r.gravity) / r.maxThrust;

            float targetVz = 0.0f;
            if (r.altitudeAGL > 4.0f)
            {
                // Основное торможение до 12м
                targetVz = -(2.5f + std::sqrt((r.altitudeAGL - 4.0f) * 10.0f));
            }
            else
            {
                // Финальные 12 метров: линейно сводим скорость с -2.5 м/с до -0.5 м/с у самой земли
                float ratio = std::clamp(r.altitudeAGL / 4.0f, 0.0f, 1.0f);
                targetVz = -(0.5f + ratio * 2.0f);
            }

            float velError = targetVz - r.vel.z;
            float kpVel = (r.altitudeAGL < 15.0f) ? 0.095f : 0.06f;

            float guidedThrottle = std::clamp(hoverThrottle + velError * kpVel, 0.28f, 1.0f);
            float finalThrottle = std::max(thrustThrottle, guidedThrottle);

            // Глушим двигатель на высоте 0.25м прямо перед касанием опор
            agent.controls.throttle = (r.fuelMass > 0.0f && r.altitudeAGL > 0.25f) ? finalThrottle : 0.0f;
        }
    }

    else
    {
        agent.controls.pitch = cmdPitch;
        agent.controls.yaw = cmdYaw;
        agent.controls.roll = 0.0f;
        agent.controls.throttle = (r.fuelMass > 0.0f) ? thrustThrottle : 0.0f;
    }
}

void PopulationTrainer::AccumulateStepFitness(RocketAgent &agent)
{
    const RocketPhysics &r = agent.physics;
    float dx = agent.targetPad.x - r.pos.x;
    float dy = agent.targetPad.y - r.pos.y;
    float distXY = std::sqrt(dx * dx + dy * dy);
    float horizSpeed = std::sqrt(r.vel.x * r.vel.x + r.vel.y * r.vel.y);
    const float maxArenaRadius = 150.0f;
    float progress = agent.prevDistXY - distXY;
    agent.steerFitness += progress * 30.0f + std::max(0.0f, maxArenaRadius - distXY) * 0.05f;
    if (distXY < 15.0f)
    {
        agent.steerFitness += (15.0f - distXY) * 4.0f - horizSpeed * 1.2f;
    }
    agent.prevDistXY = distXY;

    float throttleJerk = std::fabs(agent.controls.throttle - agent.prevThrottle);
    agent.thrustFitness -= throttleJerk * 150.0f;
    agent.prevThrottle = agent.controls.throttle;
}

void PopulationTrainer::FinalizeFitness(RocketAgent &agent)
{
    const RocketPhysics &r = agent.physics;
    if (agent.timedOut)
    {
        agent.thrustFitness = 0.0f;
        agent.steerFitness = 0.0f;
        agent.minVerticalSpeedAtTouch = 999.0f;
        agent.distToPadAtTouch = 999.0f;
        return;
    }
    float dx = agent.targetPad.x - r.pos.x;
    float dy = agent.targetPad.y - r.pos.y;
    float distXY = std::sqrt(dx * dx + dy * dy);
    float vertSpeed = std::fabs(r.vel.z);
    float horizSpeed = std::sqrt(r.vel.x * r.vel.x + r.vel.y * r.vel.y);
    float angleErrorRad = r.tiltDeg * (3.14159265f / 180.0f);
    agent.distToPadAtTouch = distXY;
    agent.minVerticalSpeedAtTouch = vertSpeed;
    float speedScore = std::max(0.0f, (20.0f - vertSpeed) / 20.0f) * 80000.0f;
    float fuelBonus = (r.fuelMass / r.maxFuelMass) * 40000.0f;
    float fastBonus = std::max(0.0f, 15.0f - agent.flightTime) * 6000.0f;
    float padAccuracyBonus = std::max(0.0f, 1.0f - distXY / 50.0f) * 150000.0f;

    float centerPrecision = std::max(0.0f, 1.0f - distXY / 35.0f);
    if (r.state == RocketState::Landed)
    {
        // Огромный бонус за точность: чем ближе к 0.0м от центра площадки, тем выше фитнес
        agent.steerFitness = 200000.0f + (centerPrecision * centerPrecision) * 350000.0f - horizSpeed * 2500.0f;
        agent.thrustFitness = 200000.0f + centerPrecision * 150000.0f + fuelBonus + fastBonus;
    }
    else
    {
        agent.steerFitness += centerPrecision * 40000.0f - distXY * 400.0f;
        agent.thrustFitness = speedScore + centerPrecision * 30000.0f;
    }

    if (r.state == RocketState::Landed && distXY <= 15.0f)
    {
        agent.steerFitness = 300000.0f + (15.0f - distXY) * 15000.0f - horizSpeed * 2000.0f;
        return;
    }

    float accuracyScore = std::max(0.0f, 1.0f - distXY / 120.0f) * 50000.0f;
    float angleScore = std::max(0.0f, 1.0f - angleErrorRad) * 30000.0f;
    agent.steerFitness += accuracyScore + angleScore + speedScore;
}

void PopulationTrainer::StepAll(float dt)
{
    if (!active)
        return;
    for (auto &agent : agents)
    {
        if (agent.physics.state == RocketState::Flying)
        {
            agent.flightTime += dt;
            ComputeAgentControls(agent);
            agent.physics.Step(dt, agent.controls, padGroundZ);
            if (stage == CurriculumStage::Stage1_HorizontalSteer)
            {
                agent.physics.pos.z = padGroundZ + 120.0f + (agent.physics.height * 0.5f);
                agent.physics.vel.z = 0.0f;
                agent.physics.altitudeAGL = 120.0f;
                if (agent.flightTime >= 10.0f)
                {
                    float dx = agent.targetPad.x - agent.physics.pos.x;
                    float dy = agent.targetPad.y - agent.physics.pos.y;
                    float distXY = std::sqrt(dx * dx + dy * dy);
                    agent.physics.state = (distXY <= 8.0f) ? RocketState::Landed : RocketState::Crashed;
                }
            }
            if (agent.physics.state == RocketState::Flying)
            {
                AccumulateStepFitness(agent);
                float dx = agent.targetPad.x - agent.physics.pos.x;
                float dy = agent.targetPad.y - agent.physics.pos.y;
                float distXY = std::sqrt(dx * dx + dy * dy);
                if (distXY > 220.0f || agent.flightTime > 30.0f || agent.physics.altitudeAGL > 600.0f)
                {
                    agent.physics.state = RocketState::Crashed;
                    agent.timedOut = true;
                }
            }
            if (agent.physics.state != RocketState::Flying)
            {
                FinalizeFitness(agent);
            }
        }
    }
    if (IsGenerationFinished())
    {
        if (stage == CurriculumStage::Stage4_SoloDemo)
        {
            SpawnGeneration(padCenter, padGroundZ);
        }
        else
        {
            EvolveNextGeneration();
            SpawnGeneration(padCenter, padGroundZ);
        }
    }
}
bool PopulationTrainer::IsGenerationFinished() const
{
    for (const auto &agent : agents)
    {
        if (agent.physics.state == RocketState::Flying)
            return false;
    }
    return true;
}
void PopulationTrainer::EvolveNextGeneration()
{
    int currentLanded = 0;
    float genBestDist = 999.0f;
    float genBestVert = 999.0f;
    for (const auto &a : agents)
    {
        if (a.timedOut)
            continue;
        if (a.physics.state == RocketState::Landed)
        {
            currentLanded++;
        }
        if (a.distToPadAtTouch < genBestDist)
            genBestDist = a.distToPadAtTouch;
        if (a.minVerticalSpeedAtTouch < genBestVert)
            genBestVert = a.minVerticalSpeedAtTouch;
    }
    landedCount = currentLanded;
    if (currentLanded > bestLandedEver)
    {
        bestLandedEver = currentLanded;
    }
    if (genBestDist < bestPadError)
        bestPadError = genBestDist;
    if (genBestVert < bestVertSpeed)
        bestVertSpeed = genBestVert;
    IntVec thrustRank(populationSize);
    IntVec steerRank(populationSize);
    for (int i = 0; i < populationSize; ++i)
    {
        thrustRank.at(i) = i;
        steerRank.at(i) = i;
    }
    std::sort(thrustRank.begin(), thrustRank.end(), [&](int a, int b)
              { return agents.at(a).thrustFitness > agents.at(b).thrustFitness; });
    std::sort(steerRank.begin(), steerRank.end(), [&](int a, int b)
              { return agents.at(a).steerFitness > agents.at(b).steerFitness; });
    bestThrustBrain = agents.at(thrustRank.at(0)).thrustNet;
    bestSteerBrain = agents.at(steerRank.at(0)).steerNet;
    hasTrainedBrains = true;
    if (currentLanded > 0)
    {
        SaveBestBrains();
    }
    NetVec nextThrustNets(populationSize);
    NetVec nextSteerNets(populationSize);
    int eliteCount = std::min(8, populationSize);
    for (int i = 0; i < eliteCount; ++i)
    {
        nextThrustNets.at(i) = agents.at(thrustRank.at(i)).thrustNet;
        nextSteerNets.at(i) = agents.at(steerRank.at(i)).steerNet;
    }
    int topPool = std::min(15, populationSize - 1);
    std::uniform_int_distribution<int> parentDist(0, topPool);
    for (int i = eliteCount; i < populationSize; ++i)
    {
        nextThrustNets.at(i) = agents.at(thrustRank.at(parentDist(rng))).thrustNet;
        nextThrustNets.at(i).Mutate(rng, 0.30f, 0.04f);
        nextSteerNets.at(i) = agents.at(steerRank.at(parentDist(rng))).steerNet;
        nextSteerNets.at(i).Mutate(rng, 0.30f, 0.04f);
    }
    for (int i = 0; i < populationSize; ++i)
    {
        agents.at(i).thrustNet = std::move(nextThrustNets.at(i));
        agents.at(i).steerNet = std::move(nextSteerNets.at(i));
    }
    generation++;
    // После 5 поколений эволюционной доводки или при 18+ посадках переходим на соло-демонстрацию лучшей ракеты!
    if (generation > 8 && currentLanded >= 16)
    {
        SaveBestBrains();
        SetStage(CurriculumStage::Stage4_SoloDemo);
    }
}
void PopulationTrainer::SaveBestBrains()
{
    bestThrustBrain.SaveToFile(saveDir + "falcon9_thrust_net.bin");
    bestSteerBrain.SaveToFile(saveDir + "falcon9_steer_net.bin");
}
bool PopulationTrainer::LoadBestBrains()
{
    NeuralNet loadedT, loadedS;
    if (loadedT.LoadFromFile(saveDir + "falcon9_thrust_net.bin") && loadedS.LoadFromFile(saveDir + "falcon9_steer_net.bin"))
    {
        bestThrustBrain = loadedT;
        bestSteerBrain = loadedS;
        hasTrainedBrains = true;
        for (int i = 0; i < populationSize; ++i)
        {
            agents.at(i).thrustNet = loadedT;
            agents.at(i).steerNet = loadedS;
            if (i > 0)
            {
                agents.at(i).thrustNet.Mutate(rng, 0.30f, 0.04f);
                agents.at(i).steerNet.Mutate(rng, 0.30f, 0.04f);
            }
        }
        return true;
    }
    return false;
}