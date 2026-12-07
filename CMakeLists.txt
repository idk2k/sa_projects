cmake_minimum_required(VERSION 3.15)
project(VehicleTint CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(FULL_BUILD "Build archived projects (FalconLanding)" OFF)

set(GTA_SA_DIR "G:\\GTA San Andreas - SAMP" CACHE PATH "Path to the GTA San Andreas folder")


include(FetchContent)
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/tsudakageyu/minhook.git
)
FetchContent_MakeAvailable(minhook)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
)
FetchContent_MakeAvailable(imgui)

add_library(imgui_dx9 STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx9.cpp
)

target_include_directories(imgui_dx9 PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)

target_link_libraries(imgui_dx9 PUBLIC d3d9)

# GTASA UI Module (for imgui)
add_subdirectory(modules/GTASA_UI)

# =====================================================
# 1. Main Project
# =====================================================
add_library(VehicleTint SHARED 
    src/main.cpp
)

target_link_libraries(VehicleTint PRIVATE GTASA_UI minhook)

set_target_properties(VehicleTint PROPERTIES
    PREFIX ""
    SUFFIX ".asi"
)

if(EXISTS "${GTA_SA_DIR}")
    add_custom_command(TARGET VehicleTint POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:VehicleTint>"
            "${GTA_SA_DIR}/$<TARGET_FILE_NAME:VehicleTint>"
        COMMENT "Copying $<TARGET_FILE_NAME:VehicleTint> to game folder..."
    )
else()
    message(WARNING "Folder GTA SA doesn`t finded at path: ${GTA_SA_DIR}. Auto-copy disabled...")
endif()

# =====================================================
# 2. Archive Projects (FULL_BUILD=ON)
# =====================================================
if(FULL_BUILD)
    add_subdirectory(src/archive/falcon_landing)
endif()