cmake_minimum_required(VERSION 3.15)
project(GTASA_UI LANGUAGES CXX)

if(NOT TARGET imgui_dx9)
    include(FetchContent)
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
endif()

add_library(GTASA_UI STATIC
    src/UIManager.cpp
    src/CursorManager.cpp
    src/CursorManager.h
    include/UIManager.h
)

target_include_directories(GTASA_UI
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

# Используем ваш таргет imgui_dx9, который уже включает d3d9 и заголовки backends
target_link_libraries(GTASA_UI
    PUBLIC
        imgui_dx9
        GTASA_Core
)

target_compile_features(GTASA_UI PUBLIC cxx_std_17)
