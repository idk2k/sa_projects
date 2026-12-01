cmake_minimum_required(VERSION 3.15)
project(VehicleTint CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Флаг полной сборки (по умолчанию выключен — собирается только основной проект)
option(FULL_BUILD "Собирать также архивные проекты (FalconLanding)" OFF)

set(GTA_SA_DIR "G:\\GTA San Andreas - SAMP" CACHE PATH "Путь к корневой папке GTA San Andreas")


include(FetchContent)
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/tsudakageyu/minhook.git
)
FetchContent_MakeAvailable(minhook)

# =====================================================
# 1. Основной проект (собирается всегда)
# =====================================================
add_library(VehicleTint SHARED 
    src/main.cpp
)

target_link_libraries(VehicleTint PRIVATE minhook)

set_target_properties(VehicleTint PROPERTIES
    PREFIX ""
    SUFFIX ".asi"
)

if(EXISTS "${GTA_SA_DIR}")
    add_custom_command(TARGET VehicleTint POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:VehicleTint>"
            "${GTA_SA_DIR}/$<TARGET_FILE_NAME:VehicleTint>"
        COMMENT "Копирование $<TARGET_FILE_NAME:VehicleTint> в папку с игрой..."
    )
else()
    message(WARNING "Папка GTA SA не найдена по пути: ${GTA_SA_DIR}. Автокопирование отключено.")
endif()

# =====================================================
# 2. Архивные проекты (подключаются только при FULL_BUILD=ON)
# =====================================================
if(FULL_BUILD)
    add_subdirectory(src/archive/falcon_landing_latest)
endif()