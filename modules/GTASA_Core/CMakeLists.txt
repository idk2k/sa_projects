cmake_minimum_required(VERSION 3.15)
project(GTASA_Core LANGUAGES CXX)

if(NOT TARGET minhook)
    include(FetchContent)
    FetchContent_Declare(
        minhook
        GIT_REPOSITORY https://github.com/tsudakageyu/minhook.git
    )
    FetchContent_MakeAvailable(minhook)
endif()

add_library(GTASA_Core STATIC
    src/HookManager.cpp
    src/Logger.cpp
    include/HookManager.h
    include/Memory.h
    include/Game.h
    include/Logger.h
)

target_include_directories(GTASA_Core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# MinHook делаем PUBLIC, чтобы шаблон HookManager::Create в заголовке видел MH_CreateHook
target_link_libraries(GTASA_Core
    PUBLIC
        minhook
)

target_compile_features(GTASA_Core PUBLIC cxx_std_17)
