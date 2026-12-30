cmake_minimum_required(VERSION 3.25)
project(dock_profiles CXX)

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(DUSK_DIR "" CACHE PATH "Path to Dusklight (Alek's Ultimate NX Edition) source root")
    if (NOT DUSK_DIR OR NOT EXISTS "${DUSK_DIR}/sdk/CMakeLists.txt")
        message(FATAL_ERROR "Set -DDUSK_DIR=/path/to/dusklight-nx-repo (containing sdk/CMakeLists.txt)")
    endif ()
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    add_subdirectory("${DUSK_DIR}/sdk" dusk-sdk EXCLUDE_FROM_ALL)
endif ()

add_mod(dock_profiles
    SOURCES  src/mod.cpp
    MOD_JSON mod.json
    RES_DIR  res
)
