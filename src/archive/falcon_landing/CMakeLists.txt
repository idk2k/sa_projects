add_library(FalconLanding SHARED
    main.cpp
    RocketPhysics.cpp
    GtaEngine.cpp
    RocketRenderer.cpp
    NeuralNet.cpp
    PopulationTrainer.cpp
    RocketAudio.cpp
)

# Подключаем локальные заголовки этой папки и библиотеку minhook из корневого проекта
target_include_directories(FalconLanding PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(FalconLanding PRIVATE minhook)

set_target_properties(FalconLanding PROPERTIES
    PREFIX ""
    SUFFIX ".asi"
)

# Автокопирование в папку с игрой после сборки
if(EXISTS "${GTA_SA_DIR}")
    add_custom_command(TARGET FalconLanding POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:FalconLanding>"
            "${GTA_SA_DIR}/$<TARGET_FILE_NAME:FalconLanding>"
        COMMENT "Копирование $<TARGET_FILE_NAME:FalconLanding> в папку с игрой..."
    )
endif()
