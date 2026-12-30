include_guard(DIRECTORY)

include(${CMAKE_CURRENT_LIST_DIR}/input-demo-codec-deps.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/input-demo-build-metadata.cmake)

set(DXX_SHARED_GAME_DIR "${CMAKE_CURRENT_LIST_DIR}/../android/app/src/main/cpp/shared")
set(DXX_INPUT_DEMO_SOURCES
    ${DXX_SHARED_GAME_DIR}/input_demo_controls.cpp
    ${DXX_SHARED_GAME_DIR}/input_demo_fixture.cpp
    ${DXX_SHARED_GAME_DIR}/input_demo_codec.cpp
    ${DXX_SHARED_GAME_DIR}/input_demo_result.cpp
    ${DXX_SHARED_GAME_DIR}/input_demo_state_trace.cpp
    ${DXX_SHARED_GAME_DIR}/input_demo_recorder.cpp
    ${DXX_SHARED_GAME_DIR}/input_demo_replay.cpp
    ${DXX_SHARED_GAME_DIR}/input_demo_direct_command_policy.c)

if(NOT ANDROID)
    if(NOT TARGET nlohmann_json::nlohmann_json)
        include(FetchContent)
        FetchContent_Declare(nlohmann_json GIT_REPOSITORY https://github.com/nlohmann/json.git
                             GIT_TAG v3.11.3 GIT_SHALLOW TRUE)
        set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
        set(JSON_Install OFF CACHE BOOL "" FORCE)
        set(JSON_MultipleHeaders OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(nlohmann_json)
    endif()
    find_package(ZLIB REQUIRED)
endif()
