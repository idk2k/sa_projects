# Системный контекст для продолжения работы над проектом (SA Projects / FalconLanding & GTA SA ASI)

Ты помогаешь мне разрабатывать нативные x86 C++17 `.asi` плагины для **GTA San Andreas 1.0 US / SA-MP 0.3.7-R5** с использованием **MinHook**, **DirectX 9 (`d3d9.dll`)**, **RenderWare 3.6** и **BASS (`bass.dll`)**.

## 1. Структура репозитория и сборка
* **Корневой `CMakeLists.txt`**: CMake 3.15+, `Win32` (x86), `MinHook` подключается через `FetchContent`. После сборки `.asi` автоматически копируется в `GTA_SA_DIR` (`G:\GTA San Andreas - SAMP`).
* **Флаг `FULL_BUILD`**: по умолчанию `OFF` (собирается только активный шаблон `src/main.cpp` -> `VehicleTint.asi`). При `-DFULL_BUILD=ON` подключается подпроект `src/archive/falcon_landing_latest/CMakeLists.txt` -> `FalconLanding.asi`.
* **Архив `src/archive/falcon_landing_latest/`**:
  * `main.cpp` — хуки `CGameProcess` и `CHudDraw`, управление (`F9` — AI старт/стоп, `F10` — скорость `1x/10x/50x`, `F11` — смена стадий `Stage 1..4`, `F7` — ручной тест), встроенный профайлер `ScopedTimer` (`QueryPerformanceCounter`).
  * `RocketPhysics.h/.cpp` — 6-DOF физика твёрдого тела (`dryMass = 20000 кг`, `maxFuelMass = 10000 кг`, `maxThrust = 950 кН`), аэродинамика (включая торможение «брюхом» *Belly Flop*), задержка раскрутки турбонасоса, управление вектором тяги сопла (**TVC / Gimbal**, `rcsTorque = 0.0f` на посадке).
  * `NeuralNet.h/.cpp` & `PopulationTrainer.h/.cpp` — замкнутый контур управления (Closed-Loop) на двух перцептронах (`SteerNet` — 6 входов, `ThrustNet` — 5 входов), нейроэволюция и Curriculum Learning (`Stage 1..3` обучение 24 агентов, `Stage 4` — синхронная посадка двух ступеней на две площадки).
  * `RocketRenderer.h/.cpp` — процедурный рендер на D3D9 (корпус Falcon 9, решетчатые рули, кинематика раскрытия 4 опор по S-кривой, факел с отклонением, частицы дыма/пыли по пересечению луча сопла с плоскостью земли).
  * `RocketAudio.h/.cpp` — процедурная генерация WAV во временную директорию `%TEMP%` и воспроизведение через динамически загружаемую `bass.dll` (низкочастотный рокот с ударным треском + двойной Sonic Boom).
  * `GtaEngine.h/.cpp` — обёртки над функциями и памятью GTA SA 1.0 US.
  * `Math3D.h` — `Vec3` и `Quat`.

## 2. Критические технические правила и адреса GTA SA 1.0 US (НЕ НАРУШАТЬ)
1. **DirectX 9 vs RenderWare (защита от крашей и пропадания HUD)**:
   * В `RocketRenderer.cpp` **НЕ использовать `IDirect3DStateBlock9`** (приводит к крашу при `Alt+Tab` во время `IDirect3DDevice9::Reset()`).
   * Всегда проверять `dev->TestCooperativeLevel() == D3D_OK`.
   * В `BeginOriginalRender` / `EndOriginalRender` вручную сохранять и восстанавливать **не только** `RenderState` и `TextureStageState(0)` (`COLOROP`, `COLORARG1/2`, `ALPHAOP`, `ALPHAARG1/2`), но и **`GetStreamSource(0)` / `GetIndices()`** — иначе `DrawPrimitiveUP` обнуляет буфер вершин и следующий вызов `CSprite2d::Draw` (радар/HUD) крашит игру по `0x007FBCED`.
   * Не вызывать `CPointLights::AddLight` (`0x7000E0`) внутри хука рендера HUD (вызывает мигание освещения).
2. **Проверенные адреса памяти GTA SA 1.0 US**:
   * `LPDIRECT3DDEVICE9`: `*(LPDIRECT3DDEVICE9*)0xC97C28`
   * `HWND` окна игры: `*(HWND*)0xC97C1C`
   * Позиция активной камеры: нативный вызов `CCamera::GetGameCamPosition` (`0x50AE50`, `__thiscall` от `0xB6F028`, возвращает `Vec3*`).
3. **Аудио (`bass.dll` в SA-MP)**:
   * SA-MP обнуляет глобальную громкость потоков при простое, поэтому перед проигрыванием обязательно вызывать `BASS_SetConfig(5 /*BASS_CONFIG_GVOL_STREAM*/, 10000)`.
   * Потоки создавать из временных `.wav` файлов на диске (`BASS_StreamCreateFile(FALSE, ...)`), а при ошибке `BASS_ERROR_HANDLE (5)` (сброс устройства при коннекте к серверу) — пересоздавать потоки.
4. **Оптимизация CPU**:
   * В горячих циклах рендера и частиц использовать `static std::vector` с `.clear()` и предвычисленные таблицы `std::array` вместо `sin/cos`.
   * Не форматировать отладочные строки (`snprintf`/`vsnprintf`) чаще раза в 150 мс.

## 3. Стиль взаимодействия и выдачи кода
* Отвечай на русском языке, кратко, технически точно, без воды.
* Всегда указывай **конкретный файл и имя функции**, куда вносить изменения.
* Избегай сишных массивов с квадратными скобками в примерах кода (используй `std::vector` / `std::array` / `std::string`), чтобы при копировании кода не терялись индексы.

---
**Текущая задача:** Я готов продолжить работу. Жди моего следующего сообщения с конкретной задачей (доработка `FalconLanding` или новый плагин в `src/main.cpp`).
