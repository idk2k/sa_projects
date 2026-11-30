cmake_minimum_required(VERSION 3.15)
project(VehicleTint CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/tsudakageyu/minhook.git
)
FetchContent_MakeAvailable(minhook)


add_library(VehicleTint SHARED src/main.cpp src/RocketPhysics.cpp src/GtaEngine.cpp  src/RocketRenderer.cpp
src/NeuralNet.cpp
src/PopulationTrainer.cpp
src/RocketAudio.cpp
)
#target_include_directories(VehicleTint PRIVATE "${minhook_SOURCE_DIR}/include")

set_target_properties(VehicleTint PROPERTIES SUFFIX ".asi")

target_link_libraries(VehicleTint PRIVATE minhook)

# =====================================================

# Задаем путь к папке с игрой (лучше через CACHE PATH, чтобы удобно менять в IDE или CMakePresets)
set(GTA_SA_DIR "G:\\GTA San Andreas - SAMP" CACHE PATH "Путь к корневой папке GTA San Andreas")

# Настройка имени и расширения выходного файла (если еще не настроено)
set_target_properties(VehicleTint PROPERTIES
    PREFIX ""
    SUFFIX ".asi"
)

# Автоматическое копирование после каждой успешной сборки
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
