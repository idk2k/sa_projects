cmake_minimum_required(VERSION 3.15)
project(GTASA_UI LANGUAGES CXX)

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
    PRIVATE
        minhook
)

target_compile_features(GTASA_UI PUBLIC cxx_std_17)
