#pragma once
#include <vector>
#include <string>
#include <random>
#include "RocketPhysics.h"
#include "NeuralNet.h"

enum class CurriculumStage {
    Stage1_HorizontalSteer = 1, // Стадия 1: Горизонтальный подлёт к центру и удержание над ним
    Stage2_VerticalThrust  = 2, // Стадия 2: Вертикальный Hover Slam (ШИМ-модуляция тяги ниже 90м)
    Stage3_Combined        = 3, // Стадия 3: Совместное обучение обеих сетей (спавн вертикально по бокам)
    Stage4_SoloDemo        = 4  // Стадия 4: Соло-демонстрация 1 лучшей обученной ракеты
};

struct RocketAgent {
    RocketPhysics  physics;
    RocketControls controls;
    NeuralNet      thrustNet;
    NeuralNet      steerNet;
    Vec3           targetPad; // Целевая посадочная площадка конкретного корабля

    float thrustFitness = 0.0f;
    float steerFitness  = 0.0f;
    float prevDistXY    = 0.0f;
    float minVerticalSpeedAtTouch = 999.0f;
    float distToPadAtTouch = 999.0f;
    float flightTime = 0.0f;
    bool  timedOut = false;

    float prevThrottle = 0.0f;
};


class PopulationTrainer {
public:
    bool active = false;
    CurriculumStage stage = CurriculumStage::Stage1_HorizontalSteer;

    Vec3  padCenter;
    Vec3  padCenter2; // Вторая площадка для синхронной посадки двух Starship
    float padGroundZ = 0.0f;


    int   populationSize = 24;
    int   generation = 1;
    int   landedCount = 0;
    int   bestLandedEver = 0;
    float bestPadError = 999.0f;
    float bestVertSpeed = 999.0f;

    std::string saveDir;

    NeuralNet bestThrustBrain;
    NeuralNet bestSteerBrain;
    bool hasTrainedBrains = false;

    std::vector< RocketAgent > agents;

    PopulationTrainer();

    void InitPopulation(const Vec3& centerPos, float groundZ);
    void SetStage(CurriculumStage newStage);
    void SpawnGeneration(const Vec3& centerPos, float groundZ);
    void StepAll(float dt);
    bool IsGenerationFinished() const;
    void EvolveNextGeneration();

    void SaveBestBrains();
    bool LoadBestBrains();

private:
    std::mt19937 rng;
    void ComputeAgentControls(RocketAgent& agent);
    void AccumulateStepFitness(RocketAgent& agent);
    void FinalizeFitness(RocketAgent& agent);
};
