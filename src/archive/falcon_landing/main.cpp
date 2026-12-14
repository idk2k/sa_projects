#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <algorithm>

#include "MinHook.h"
#include "Math3D.h"
#include "RocketPhysics.h"
#include "GtaEngine.h"
#include "RocketRenderer.h"
#include "PopulationTrainer.h"
#include "RocketAudio.h"

namespace
{
    int g_SimSpeed = 1;
    RocketPhysics g_Rocket;
    RocketControls g_Controls;
    PopulationTrainer g_Trainer;

    int g_CameraMode = 0; // 0 = орбита/площадка, 1 = от игрока вверх, 2 = обычная камера
    float g_CamYaw = 0.0f;
    float g_CamPitch = 0.35f;
    float g_CamDist = 65.0f;

    using CGameProcess_t = void(__cdecl *)();
    using CCameraProcess_t = void(__fastcall *)(uintptr_t self, void *edx);
    using CHudDraw_t = void(__cdecl *)();

    CGameProcess_t oGameProcess = nullptr;
    CCameraProcess_t oCameraProcess = nullptr;
    CHudDraw_t oHudDraw = nullptr;

    struct ScopedTimer
    {
        LARGE_INTEGER start, freq;
        double &outMs;
        ScopedTimer(double &target) : outMs(target)
        {
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&start);
        }
        ~ScopedTimer()
        {
            LARGE_INTEGER end;
            QueryPerformanceCounter(&end);
            double elapsed = (double)(end.QuadPart - start.QuadPart) * 1000.0 / (double)freq.QuadPart;
            // Плавное сглаживание (EMA), чтобы цифры не мельтешили в HUD
            outMs = (outMs <= 0.0001) ? elapsed : (outMs * 0.90 + elapsed * 0.10);
        }
    };

    static double g_ProfPhysicsMs = 0.0;
    static double g_ProfRenderMs = 0.0;
    static double g_ProfAudioMs = 0.0;

    void LaunchManualSimulation()
    {
        g_Trainer.active = false;
        Vec3 playerPos = GtaEngine::GetPlayerPosition();
        Vec3 startPos(playerPos.x + 25.0f, playerPos.y + 25.0f, playerPos.z + 320.0f);
        Vec3 startVel(-5.0f, -5.0f, -20.0f);
        float groundZ = GtaEngine::GetGroundZ(startPos.x, startPos.y);

        g_Rocket.Reset(startPos, startVel, groundZ);
        g_Controls = RocketControls{};
        g_CameraMode = 0;
        g_CamDist = 24.0f;
    }

    void LaunchPopulationAI()
    {
        g_Rocket.state = RocketState::Inactive;
        Vec3 playerPos = GtaEngine::GetPlayerPosition();
        Vec3 padPos(playerPos.x + 35.0f, playerPos.y + 35.0f, playerPos.z);
        float groundZ = GtaEngine::GetGroundZ(padPos.x, padPos.y);

        g_Trainer.InitPopulation(padPos, groundZ);
        g_CameraMode = 0;
        g_CamDist = 95.0f;
        g_CamPitch = 0.45f;
    }

    void UpdateInput(float dt)
    {

        // F10 — Переключение скорости симуляции (1x -> 15x -> 50x)
        static bool prevF10 = false;
        bool curF10 = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
        if (curF10 && !prevF10)
        {
            if (g_SimSpeed == 1)
                g_SimSpeed = 15;
            else if (g_SimSpeed == 15)
                g_SimSpeed = 50;
            else
                g_SimSpeed = 1;
        }
        prevF10 = curF10;

        // f11
        static bool prevF11 = false;
        bool curF11 = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
        if (curF11 && !prevF11 && g_Trainer.active)
        {
            int nextStage = ((int)g_Trainer.stage % 4) + 1;
            g_Trainer.SetStage((CurriculumStage)nextStage);
        }
        prevF11 = curF11;

        // F7 — Ручной одиночный тест
        static bool prevF7 = false;
        bool curF7 = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
        if (curF7 && !prevF7)
        {
            LaunchManualSimulation();
        }
        prevF7 = curF7;

        // F9 — Запуск популяции из 20 ракет (2 нейросети: Тяга + Руление)
        static bool prevF9 = false;
        bool curF9 = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        if (curF9 && !prevF9)
        {
            LaunchPopulationAI();
        }
        prevF9 = curF9;

        // Numpad 0 — Переключение режима камеры
        static bool prevNum0 = false;
        bool curNum0 = ((GetAsyncKeyState(VK_NUMPAD0) & 0x8000) != 0) || ((GetAsyncKeyState(VK_INSERT) & 0x8000) != 0);
        if (curNum0 && !prevNum0)
        {
            g_CameraMode = (g_CameraMode + 1) % 3;
        }
        prevNum0 = curNum0;

        // Вращение и зум камеры работают в обоих режимах
        if (GetAsyncKeyState(VK_LEFT) & 0x8000)
            g_CamYaw -= 1.6f * dt;
        if (GetAsyncKeyState(VK_RIGHT) & 0x8000)
            g_CamYaw += 1.6f * dt;
        if (GetAsyncKeyState(VK_UP) & 0x8000)
            g_CamPitch = std::min(1.45f, g_CamPitch + 1.2f * dt);
        if (GetAsyncKeyState(VK_DOWN) & 0x8000)
            g_CamPitch = std::max(0.05f, g_CamPitch - 1.2f * dt);
        if (GetAsyncKeyState(VK_ADD) & 0x8000)
            g_CamDist = std::max(12.0f, g_CamDist - 35.0f * dt);
        if (GetAsyncKeyState(VK_SUBTRACT) & 0x8000)
            g_CamDist = std::min(220.0f, g_CamDist + 35.0f * dt);

        if (g_Rocket.state != RocketState::Flying)
        {
            g_Controls.pitch = 0.0f;
            g_Controls.yaw = 0.0f;
            g_Controls.roll = 0.0f;
            return;
        }

        float pitch = 0.0f, yaw = 0.0f, roll = 0.0f;
        if (GetAsyncKeyState('W') & 0x8000)
            pitch += 1.0f;
        if (GetAsyncKeyState('S') & 0x8000)
            pitch -= 1.0f;
        if (GetAsyncKeyState('A') & 0x8000)
            yaw -= 1.0f;
        if (GetAsyncKeyState('D') & 0x8000)
            yaw += 1.0f;
        if (GetAsyncKeyState('Q') & 0x8000)
            roll += 1.0f;
        if (GetAsyncKeyState('E') & 0x8000)
            roll -= 1.0f;

        g_Controls.pitch = pitch;
        g_Controls.yaw = yaw;
        g_Controls.roll = roll;

        if (GetAsyncKeyState(VK_SPACE) & 0x8000)
        {
            g_Controls.throttle = 1.0f;
        }
        else
        {
            g_Controls.throttle = 0.0f;
        }
    }

    void __cdecl Hook_CGameProcess()
    {
        oGameProcess();
        if (GtaEngine::IsPaused())
            return;

        float dt = GtaEngine::GetDeltaTime();
        UpdateInput(dt);

        if (g_Trainer.active)
        {
            // Замер 1: Физика и прогон нейросетей
            {
                ScopedTimer tPhys(g_ProfPhysicsMs);
                for (int step = 0; step < g_SimSpeed; ++step)
                {
                    g_Trainer.StepAll(dt);
                    if (g_SimSpeed == 1)
                    {
                        for (const auto &agent : g_Trainer.agents)
                        {
                            if (agent.physics.state == RocketState::Crashed && !agent.timedOut && agent.physics.altitudeAGL <= 0.01f)
                            {
                                GtaEngine::TriggerExplosion(agent.physics.pos);
                            }
                        }
                    }
                }
            }

            // Замер 2: Обновление звука
            {
                ScopedTimer tAud(g_ProfAudioMs);
                const RocketAgent *activeShip = nullptr;
                for (const auto &ag : g_Trainer.agents)
                {
                    if (ag.physics.state == RocketState::Flying && ag.physics.throttle > 0.02f)
                    {
                        activeShip = &ag;
                        break;
                    }
                }
                if (!activeShip && !g_Trainer.agents.empty())
                {
                    activeShip = &g_Trainer.agents.at(0);
                }

                if (activeShip)
                {
                    RocketAudio::Update(
                        activeShip->physics.pos,
                        activeShip->physics.vel,
                        activeShip->physics.throttle,
                        activeShip->physics.altitudeAGL,
                        activeShip->physics.state == RocketState::Flying);
                }
                else
                {
                    RocketAudio::Update(Vec3(), Vec3(), 0.0f, 0.0f, false);
                }
            }
        }
        else if (g_Rocket.state == RocketState::Flying)
        {
            {
                ScopedTimer tPhys(g_ProfPhysicsMs);
                float groundZ = GtaEngine::GetGroundZ(g_Rocket.pos.x, g_Rocket.pos.y);
                g_Rocket.Step(dt, g_Controls, groundZ);
            }

            {
                ScopedTimer tAud(g_ProfAudioMs);
                RocketAudio::Update(
                    g_Rocket.pos,
                    g_Rocket.vel,
                    g_Rocket.throttle,
                    g_Rocket.altitudeAGL,
                    true);
            }

            if (g_Rocket.state == RocketState::Crashed)
            {
                GtaEngine::TriggerExplosion(g_Rocket.pos);
            }
        }
        else
        {
            RocketAudio::Update(Vec3(), Vec3(), 0.0f, 0.0f, false);
        }
    }

    void __fastcall Hook_CCameraProcess(uintptr_t self, void *edx)
    {
        oCameraProcess(self, edx);

        if (g_Trainer.active)
        {
            float centerX = (g_Trainer.stage == CurriculumStage::Stage4_SoloDemo)
                                ? (g_Trainer.padCenter.x + 18.0f)
                                : g_Trainer.padCenter.x;

            Vec3 focusPos = Vec3(centerX, g_Trainer.padCenter.y, g_Trainer.padGroundZ + 45.0f);
            float avgZ = 0.0f;
            int flying = 0;
            for (const auto &a : g_Trainer.agents)
            {
                if (a.physics.state == RocketState::Flying)
                {
                    avgZ += a.physics.pos.z;
                    flying++;
                }
            }
            if (flying > 0)
            {
                focusPos.z = (avgZ / (float)flying) * 0.65f + (g_Trainer.padGroundZ + 15.0f) * 0.35f;
            }

            if (g_CameraMode == 0)
            {
                GtaEngine::SetCameraOrbit(focusPos, g_CamYaw, g_CamPitch, g_CamDist);
            }
            else if (g_CameraMode == 1)
            {
                Vec3 playerEye = GtaEngine::GetPlayerPosition() + Vec3(0.0f, 0.0f, 1.2f);
                GtaEngine::SetCameraLookFromGround(playerEye, focusPos);
            }
            return;
        }

        if (g_Rocket.state == RocketState::Inactive)
            return;

        if (g_CameraMode == 0)
        {
            GtaEngine::SetCameraOrbit(g_Rocket.pos, g_CamYaw, g_CamPitch, g_CamDist);
        }
        else if (g_CameraMode == 1)
        {
            Vec3 playerEye = GtaEngine::GetPlayerPosition() + Vec3(0.0f, 0.0f, 1.2f);
            GtaEngine::SetCameraLookFromGround(playerEye, g_Rocket.pos);
        }
    }

    void __cdecl Hook_CHudDraw()
    {
        // 1. Сначала рисуем 3D-объекты в мире и замеряем время рендера
        {
            ScopedTimer tRend(g_ProfRenderMs);
            if (g_Trainer.active)
            {
                RocketRenderer::RenderLandingPad(g_Trainer.padCenter, g_Trainer.padGroundZ, 14.0f);
                if (g_Trainer.stage == CurriculumStage::Stage4_SoloDemo)
                {
                    RocketRenderer::RenderLandingPad(g_Trainer.padCenter2, g_Trainer.padGroundZ, 14.0f);
                }
                for (size_t i = 0; i < g_Trainer.agents.size(); ++i)
                {
                    const auto &agent = g_Trainer.agents.at(i);
                    RocketRenderer::Render(agent.physics, agent.controls);
                    // if (i == 0 || g_Trainer.stage == CurriculumStage::Stage4_SoloDemo)
                    // {
                    //     RocketRenderer::RenderTrajectory(agent.physics, agent.targetPad, g_Trainer.padGroundZ);
                    // }
                }
            }
            else
            {
                RocketRenderer::Render(g_Rocket, g_Controls);
            }
        }

        // 2. Затем стандартный HUD игры (один раз!)
        oHudDraw();

        char buf[160];
        RwRGBA white = {245, 245, 245, 255};
        RwRGBA cyan = {100, 220, 255, 255};
        RwRGBA yellow = {255, 210, 80, 255};
        RwRGBA green = {80, 255, 120, 255};
        RwRGBA red = {255, 85, 85, 255};

        if (g_Trainer.active)
        {
            float y = 275.0f;
            const float step = 20.0f;

            const char *stageTitle = "STAGE 1/4: STEER NET (Horizontal Approach)";
            if (g_Trainer.stage == CurriculumStage::Stage2_VerticalThrust)
            {
                stageTitle = "STAGE 2/4: THRUST NET (Vertical Hover Slam)";
            }
            else if (g_Trainer.stage == CurriculumStage::Stage3_Combined)
            {
                stageTitle = "STAGE 3/4: COMBINED DUAL-NN TRAINING";
            }
            else if (g_Trainer.stage == CurriculumStage::Stage4_SoloDemo)
            {
                stageTitle = "STAGE 4/4: TRAINED AUTOPILOT (SOLO DEMO)";
            }

            std::snprintf(buf, sizeof(buf), "=== %s ===", stageTitle);
            GtaEngine::DrawHudText(25.0f, y, buf, cyan);
            y += step;

            int activeRockets = 0;
            for (const auto &a : g_Trainer.agents)
            {
                if (a.physics.state == RocketState::Flying)
                    activeRockets++;
            }

            std::snprintf(buf, sizeof(buf), "GENERATION: %d   |   FLYING: %d / %d", g_Trainer.generation, activeRockets, (int)g_Trainer.agents.size());
            GtaEngine::DrawHudText(25.0f, y, buf, white);
            y += step;

            std::snprintf(buf, sizeof(buf), "LAST LANDED: %d / %d   |   RECORD: %d / %d", g_Trainer.landedCount, g_Trainer.populationSize, g_Trainer.bestLandedEver, g_Trainer.populationSize);
            GtaEngine::DrawHudText(25.0f, y, buf, (g_Trainer.landedCount > 0) ? green : yellow);
            y += step;

            std::snprintf(buf, sizeof(buf), "BEST PAD ACCURACY: %.1f m   |   BEST V/S: %.1f m/s", g_Trainer.bestPadError, g_Trainer.bestVertSpeed);
            GtaEngine::DrawHudText(25.0f, y, buf, white);
            y += step;

            std::snprintf(buf, sizeof(buf), "SIM SPEED: %dx %s", g_SimSpeed, (g_SimSpeed > 1) ? "(VISUAL TURBO)" : "(NORMAL)");
            GtaEngine::DrawHudText(25.0f, y, buf, (g_SimSpeed > 1) ? green : white);
            y += step;

            // Телеметрия ведущей ракеты (внутри блока g_Trainer.active!)
            if (!g_Trainer.agents.empty())
            {
                const RocketPhysics &lead = g_Trainer.agents.at(0).physics;
                float dx = g_Trainer.padCenter.x - lead.pos.x;
                float dy = g_Trainer.padCenter.y - lead.pos.y;
                float padDist = std::sqrt(dx * dx + dy * dy);
                float hSpd = std::sqrt(lead.vel.x * lead.vel.x + lead.vel.y * lead.vel.y);
                int thrPct = (int)(lead.throttle * 100.0f + 0.5f);
                int fuelPct = (int)((lead.fuelMass / lead.maxFuelMass) * 100.0f + 0.5f);

                y += 6.0f;
                GtaEngine::DrawHudText(25.0f, y, "--- LEAD BOOSTER TELEMETRY ---", yellow);
                y += step;

                std::snprintf(buf, sizeof(buf), "ALTITUDE: %.1f m   |   PAD OFFSET: %.1f m", lead.altitudeAGL, padDist);
                GtaEngine::DrawHudText(25.0f, y, buf, white);
                y += step;

                std::snprintf(buf, sizeof(buf), "V/S: %+.1f m/s   |   H/S: %.1f m/s   |   TILT: %.1f deg", lead.vel.z, hSpd, lead.tiltDeg);
                GtaEngine::DrawHudText(25.0f, y, buf, (lead.tiltDeg < 3.0f && lead.altitudeAGL < 15.0f) ? green : white);
                y += step;

                std::snprintf(buf, sizeof(buf), "THROTTLE: %d%%   |   FUEL: %d%% (%.0f kg)", thrPct, fuelPct, lead.fuelMass);
                GtaEngine::DrawHudText(25.0f, y, buf, cyan);
                y += step;
            }

            GtaEngine::DrawHudText(25.0f, y, "CTRL: F10 - Speed 1x/15x/50x | F11 - Next Stage | Num0 - Camera | F7 - Manual", cyan);
            y += step;
            GtaEngine::DrawHudText(25.0f, y, RocketAudio::GetDebugStatus(), green);

            double totalMs = g_ProfPhysicsMs + g_ProfRenderMs + g_ProfAudioMs;
            double frameBudgetPct = (totalMs / 16.666) * 100.0; // % от бюджета кадра 60 FPS

            std::vector<char> profBuf(160, 0);
            std::snprintf(
                profBuf.data(), profBuf.size(),
                "PROFILER: TOTAL %.2f ms (%.1f%% of 60fps) | PHYS: %.2f ms | REND: %.2f ms | AUD: %.3f ms",
                totalMs, frameBudgetPct, g_ProfPhysicsMs, g_ProfRenderMs, g_ProfAudioMs);

            // Цвет автоматически меняется: зелёный (< 2 мс), жёлтый (2..5 мс), красный (> 5 мс)
            RwRGBA profCol = (totalMs < 2.0)   ? RwRGBA{130, 255, 160, 255}
                             : (totalMs < 5.0) ? RwRGBA{255, 225, 100, 255}
                                               : RwRGBA{255, 100, 100, 255};

            y += step;
            GtaEngine::DrawHudText(25.0f, y, profBuf.data(), profCol);

            return;
        }

        if (g_Rocket.state == RocketState::Inactive)
        {
            GtaEngine::DrawHudText(25.0f, 275.0f, "[FALCON-9 SIM] F7: Manual Test | F9: Launch Dual-NN AI Population (24 Rockets)", {200, 220, 255, 255});
            return;
        }

        float y = 210.0f;
        const float step = 20.0f;

        GtaEngine::DrawHudText(25.0f, y, "=== FALCON-9 LANDING TELEMETRY (MANUAL) ===", cyan);
        y += step;

        std::snprintf(buf, sizeof(buf), "ALTITUDE (AGL):  %.1f m", g_Rocket.altitudeAGL);
        GtaEngine::DrawHudText(25.0f, y, buf, white);
        y += step;

        float horizSpeed = std::sqrt(g_Rocket.vel.x * g_Rocket.vel.x + g_Rocket.vel.y * g_Rocket.vel.y);
        RwRGBA vsColor = (g_Rocket.vel.z < -8.0f && g_Rocket.altitudeAGL < 60.0f) ? red : white;
        std::snprintf(buf, sizeof(buf), "VERT SPEED:      %+.1f m/s   |   HORIZ: %.1f m/s", g_Rocket.vel.z, horizSpeed);
        GtaEngine::DrawHudText(25.0f, y, buf, vsColor);
        y += step;

        RwRGBA tiltColor = (g_Rocket.tiltDeg > 15.0f) ? red : white;
        std::snprintf(buf, sizeof(buf), "TILT ANGLE:      %.1f deg", g_Rocket.tiltDeg);
        GtaEngine::DrawHudText(25.0f, y, buf, tiltColor);
        y += step;

        int throttlePct = (int)(g_Rocket.throttle * 100.0f + 0.5f);
        int fuelPct = (int)((g_Rocket.fuelMass / g_Rocket.maxFuelMass) * 100.0f + 0.5f);
        std::snprintf(buf, sizeof(buf), "THROTTLE:        %d%%   |   FUEL: %d%% (%.0f kg)", throttlePct, fuelPct, g_Rocket.fuelMass);
        GtaEngine::DrawHudText(25.0f, y, buf, (fuelPct < 15) ? red : yellow);
        y += step;

        if (g_Rocket.state == RocketState::Flying)
        {
            GtaEngine::DrawHudText(25.0f, y, "CTRL: W/A/S/D - Steer | Hold SPACE - Thrust | F7 - Reset | F9 - AI Swarm", cyan);
        }
        else if (g_Rocket.state == RocketState::Landed)
        {
            GtaEngine::DrawHudText(25.0f, y, "STATUS: TOUCHDOWN CONFIRMED! (F7 - Retry | F9 - AI Swarm)", green);
        }
        else if (g_Rocket.state == RocketState::Crashed)
        {
            GtaEngine::DrawHudText(25.0f, y, "STATUS: RUD / CRASHED! (F7 - Retry | F9 - AI Swarm)", red);
        }
    }

    DWORD WINAPI InitThread(LPVOID)
    {
        while (!GtaEngine::IsGameReady())
        {
            Sleep(100);
        }
        if (MH_Initialize() != MH_OK)
            return 0;
        MH_CreateHook((LPVOID)0x53BEE0, &Hook_CGameProcess, (LPVOID *)&oGameProcess);
        MH_CreateHook((LPVOID)0x52B730, &Hook_CCameraProcess, (LPVOID *)&oCameraProcess);
        MH_CreateHook((LPVOID)0x58FAE0, &Hook_CHudDraw, (LPVOID *)&oHudDraw);
        MH_EnableHook(MH_ALL_HOOKS);
        return 0;
    }
}
BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID)
{
    if (ul_reason_for_call == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (ul_reason_for_call == DLL_PROCESS_DETACH)
    {
        RocketAudio::Shutdown();
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
    }
    return TRUE;
}