cmake_minimum_required(VERSION 3.15)
project(sa_projects CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(FULL_BUILD "Build archived projects (FalconLanding)" OFF)
set(GTA_SA_DIR "G:\\GTA San Andreas - SAMP" CACHE PATH "Path to the GTA San Andreas folder")

# Additional Modules
add_subdirectory(modules/GTASA_Core)
add_subdirectory(modules/GTASA_UI)

# =====================================================
# 1. Main Project
# =====================================================

add_library(sa_project_main SHARED 
    src/main.cpp
)

target_link_libraries(sa_project_main PRIVATE 
    GTASA_Core
    GTASA_UI
)

set_target_properties(sa_project_main PROPERTIES
    PREFIX ""
    SUFFIX ".asi"
)

if(EXISTS "${GTA_SA_DIR}")
    add_custom_command(TARGET sa_project_main POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:sa_project_main>"
            "${GTA_SA_DIR}/$<TARGET_FILE_NAME:sa_project_main>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_PDB_FILE:sa_project_main>"
            "${GTA_SA_DIR}/$<TARGET_PDB_FILE_NAME:sa_project_main>"
        COMMENT "Copying $<TARGET_FILE_NAME:sa_project_main> and PDB to game folder..."
    )
else()
    message(WARNING "Folder GTA SA doesn`t finded at path: ${GTA_SA_DIR}. Auto-copy disabled...")
endif()


# =====================================================
# 2. Archived Projects (FULL_BUILD=ON)
# =====================================================

if(FULL_BUILD)
    add_subdirectory(src/archive/falcon_landing)
endif()