# Краткий справочник API модулей (`FalconLanding`)

## 1. `Math3D.h` — Базовая математика
* `struct Vec3 { float x, y, z; }` — 3D-вектор (`Length()`, `LengthSq()`, `Normalized()`, `Dot()`, `Cross()`).
* `struct Quat { float w, x, y, z; }` — кватернион ориентации (`Normalize()`, `Rotate(Vec3)` — перевод из локальных координат ракеты в мировые).

## 2. `RocketPhysics.h/.cpp` — 6-DOF физика и TVC
* `struct RocketControls { float throttle, pitch, yaw, roll; }` — управляющие сигналы (`throttle` `[0..1]`, оси `[-1..1]`).
* `class RocketPhysics`:
  * `Reset(pos, vel, groundZ)` — сброс состояния, массы топлива и ориентации.
  * `Step(dt, controls, groundZ)` — шаг симуляции: гравитация, аэродинамика (*Belly Flop*), инерция тяги, отклонение сопла (**TVC**), проверка касания опор (`Landed` / `Crashed`).

## 3. `NeuralNet.h/.cpp` — Нейросеть (MLP)
* `class NeuralNet`:
  * `Forward(inputs)` — прямой проход (возвращает вектор выходов `tanh`).
  * `TrainStep(inputs, targets, lr)` — шаг обучения (обратное распространение ошибки) для предобучения.
  * `Mutate(rate, strength)` — случайная мутация весов для эволюции.
  * `Save(path)` / `Load(path)` — бинарная сериализация весов (`.bin`).

## 4. `PopulationTrainer.h/.cpp` — Обучение и автопилот
* `enum class CurriculumStage` — стадии: `Stage1` (вертикаль), `Stage2` (наведение), `Stage3` (24 агента вместе), `Stage4_SoloDemo` (синхронная посадка двух ступеней на две площадки).
* `class PopulationTrainer`:
  * `Init()` — предобучение `SteerNet` и `ThrustNet` и загрузка весов.
  * `SpawnGeneration()` — расстановка популяции по текущей стадии.
  * `StepAll(dt)` — опрос нейросетей, расчёт PD-коррекции, шаг физики всех агентов и переход к следующему поколению (`FinalizeFitness` -> `Evolve`).
  * `ComputeAgentControls(agent)` — преобразование выходов `SteerNet` (6 входов) и `ThrustNet` (5 входов) в углы TVC и профиль мягкого касания.

## 5. `RocketRenderer.h/.cpp` — DirectX 9 визуализация
* `RocketRenderer::Render(rocket, controls)` — отрисовка корпуса Falcon 9, решетчатых рулей, раскрывающихся опор и факела; спавн пыли в точке пересечения луча сопла с землёй.
* `RocketRenderer::RenderLandingPad(center, groundZ, radius)` — отрисовка посадочной площадки и запуск обновления частиц дыма (`UpdateAndRenderSmoke`).
* `RocketRenderer::RenderTrajectory(...)` — баллистическая дуга прогноза падения (закомментирована в `main.cpp`).

## 6. `RocketAudio.h/.cpp` — Звуковой движок (`bass.dll`)
* `RocketAudio::Init()` / `Shutdown()` — генерация WAV-сэмплов в `%TEMP%` и инициализация потоков BASS (`BASS_CONFIG_GVOL_STREAM = 10000`).
* `RocketAudio::Update(pos, vel, throttle, altAGL, isActive)` — управление громкостью (от дистанции и высоты) и тоном двигателя; триггер звукового удара.
* `RocketAudio::TriggerSonicBoom(pos)` — проигрывание двойного ударного хлопка при поджиге на снижении.
* `RocketAudio::GetDebugStatus()` — строка состояния и кодов ошибок BASS.

## 7. `GtaEngine.h/.cpp` — Мост с GTA San Andreas 1.0 US
* `GetPlayerPosition()` / `GetCameraPosition()` — мировые координаты игрока и активной камеры (`CCamera::GetGameCamPosition`, `0x50AE50`).
* `GetGroundZ(x, y)` — поиск высоты поверхности земли (`CWorld::FindGroundZForCoord`).
* `TriggerExplosion(pos)` — создание игрового взрыва при крушении.
* `DrawHudText(x, y, text, color)` — вывод телеметрии поверх экрана (`CFont`).
* `GetDeltaTime()` / `IsPaused()` — шаг времени кадра и проверка паузы.
