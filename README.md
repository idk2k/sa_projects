# SA Projects — GTA San Andreas / SA-MP C++ ASI Plugins

A modular C++17 workspace for developing native x86 **ASI plugins** for **GTA San Andreas / SA-MP (1.0 US)** using DirectX 9, RenderWare engine hooks, and [MinHook](https://github.com/tsudakageyu/minhook).

---

## Repository Structure

```text
sa_projects/
├── CMakeLists.txt                       # Root CMake configuration (supports FULL_BUILD flag)
├── README.md                            # Main repository documentation
└── src/
    ├── main.cpp                         # Active plugin entry point (currently VehicleTint template)
    └── archive/                         # Completed plugins, prototypes, and R&D experiments
        ├── falcon_landing_latest/       # 6-DOF Falcon 9 AI Propulsive Landing Simulator (Final)
        │   ├── CMakeLists.txt           # Standalone subproject target (FalconLanding.asi)
        │   └── README.md                # Detailed simulator documentation & controls
        ├── falcon_landing_v1/           # Early physics & rendering prototype
        ├── falcon_landing_v2/           # Neural network steering & thrust iteration
        ├── falcon_landing_v3/           # Multi-pad curriculum learning iteration
        ├── vehicle_tint.cpp             # Custom vehicle window tinting shader/material hook
        ├── car_wireframe_inspector.cpp  # Vehicle mesh & wireframe debug renderer
        ├── obj_wireframe_inspector.cpp  # World object geometry & wireframe inspector
        └── v2_obj_wireframe_inspector.cpp
```

---

## Included Projects

### 1. Active Workspace (`src/main.cpp`)
* **Target:** `VehicleTint.asi`
* Clean MinHook-based ASI template ready for new feature development, automatically deployed to your GTA San Andreas directory on build.

### 2. Falcon 9 AI Landing Simulator (`src/archive/falcon_landing_latest/`)
* **Target:** `FalconLanding.asi` (enabled via `-DFULL_BUILD=ON`)
* Full 6-DOF rigid-body physics simulation with aerodynamic drag (*Belly Flop*), engine turbopump spool-up lag, and Thrust Vector Control (**TVC / Gimbal**).
* Closed-loop neural network autopilot (`SteerNet` & `ThrustNet`) trained via neuroevolution and curriculum learning.
* Procedural DirectX 9 3D renderer (Falcon 9 booster, grid fins, articulated landing legs, exhaust plume, and ground-impact dust particles) + procedural BASS engine audio & sonic boom.
* See [`src/archive/falcon_landing_latest/README.md`](src/archive/falcon_landing_latest/README.md) for full details and keybinds.

### 3. Research & Debug Utilities (`src/archive/*.cpp`)
* **Wireframe Inspectors (`car_wireframe_inspector`, `obj_wireframe_inspector`)**: RenderWare / D3D9 utilities for inspecting vehicle and world object polygon meshes in real time.
* **Vehicle Tint (`vehicle_tint.cpp`)**: Experiment for modifying vehicle glass transparency and tint properties.

---

## Building

### Prerequisites
* **Windows** (32-bit `Win32` / `x86` target required for `gta_sa.exe`)
* **CMake 3.15+**
* **Visual Studio 2019 / 2022** with *Desktop development with C++*
* `MinHook` is fetched and built automatically via CMake `FetchContent`.

### Build Commands

1. **Configure the project** (set `GTA_SA_DIR` to your game folder for automatic `.asi` deployment):
   ```bash
   cmake -B build -A Win32 -DGTA_SA_DIR="G:\GTA San Andreas - SAMP"
   ```

2. **Build the active plugin only (`VehicleTint.asi`):**
   ```bash
   cmake --build build --config Release
   ```

3. **Build everything including archived subprojects (`FULL_BUILD=ON`):**
   ```bash
   cmake -B build -A Win32 -DFULL_BUILD=ON && cmake --build build --config Release
   ```

All compiled `.asi` binaries are automatically copied to `GTA_SA_DIR` upon a successful build.
