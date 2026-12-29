cmake_minimum_required(VERSION 3.20)
project(tactical_planning_suite VERSION 1.2.6 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Door Kickers 2 is 64-bit; configure with an x64 toolchain.")
endif()

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(DK2ML_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/dk2ml" CACHE PATH "Folder containing dk2ml.h and dk2ml.hpp")
if(NOT EXISTS "${DK2ML_INCLUDE}/dk2ml.hpp")
    message(FATAL_ERROR "dk2ml.h/dk2ml.hpp not found in ${DK2ML_INCLUDE}")
endif()

option(TPS_BUILD_E2E "Build local-only zero-disturbance in-game E2E test harness" ON)

set(TPS_CORE_SOURCES
    src/core/symbols.cpp
    src/core/i18n.cpp
    src/core/config.cpp
    src/core/game_bridge.cpp
    src/net/net_bus.cpp
    src/features/plan_staging.cpp
    src/features/plan_history.cpp
    src/features/multi_action.cpp
    src/features/squad_formation.cpp
    src/features/sync_points.cpp
    src/features/speed_control.cpp
    src/features/path_hover.cpp
    src/ui/overlay_ui.cpp
)

add_library(${PROJECT_NAME} SHARED
    src/plugin_main.cpp
    ${TPS_CORE_SOURCES}
)

set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "")

target_include_directories(${PROJECT_NAME} PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${DK2ML_INCLUDE}"
)

target_compile_definitions(${PROJECT_NAME} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

if(MINGW)
    target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra -Wno-unused-parameter)
    target_link_options(${PROJECT_NAME} PRIVATE -static -static-libgcc -static-libstdc++)
    target_link_libraries(${PROJECT_NAME} PRIVATE user32 gdi32)
elseif(MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE /W4 /utf-8)
    target_link_libraries(${PROJECT_NAME} PRIVATE user32 gdi32)
endif()

if(TPS_BUILD_E2E)
    add_library(tps_e2e_harness SHARED
        tests/e2e/tps_e2e_harness.cpp
        tests/e2e/e2e_protocol.cpp
    )
    set_target_properties(tps_e2e_harness PROPERTIES PREFIX "")
    target_include_directories(tps_e2e_harness PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e"
        "${DK2ML_INCLUDE}"
    )
    target_compile_definitions(tps_e2e_harness PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    if(MINGW)
        target_compile_options(tps_e2e_harness PRIVATE -Wall -Wextra -Wno-unused-parameter)
        target_link_options(tps_e2e_harness PRIVATE -static -static-libgcc -static-libstdc++)
        target_link_libraries(tps_e2e_harness PRIVATE user32 gdi32 opengl32)
    elseif(MSVC)
        target_compile_options(tps_e2e_harness PRIVATE /W4 /utf-8)
        target_link_libraries(tps_e2e_harness PRIVATE user32 gdi32 opengl32)
    endif()
endif()

option(TPS_BUILD_TESTS "Build standalone C++17 unit tests" ON)
if(TPS_BUILD_TESTS)
    enable_testing()

    function(tps_add_unit_test test_name)
        add_executable(${test_name} ${ARGN})
        target_include_directories(${test_name} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
            "${DK2ML_INCLUDE}"
        )
        target_compile_definitions(${test_name} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX TPS_UNIT_TEST=1)
        if(MINGW)
            target_compile_options(${test_name} PRIVATE -Wall -Wextra -Wno-unused-parameter)
            target_link_options(${test_name} PRIVATE -static -static-libgcc -static-libstdc++)
        elseif(MSVC)
            target_compile_options(${test_name} PRIVATE /W4 /utf-8)
        endif()
        add_test(NAME ${test_name} COMMAND ${test_name})
    endfunction()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_net_bus.cpp")
        tps_add_unit_test(test_net_bus tests/test_net_bus.cpp src/net/net_bus.cpp)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_plan_staging.cpp")
        tps_add_unit_test(test_plan_staging tests/test_plan_staging.cpp src/features/plan_staging.cpp)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_plan_history.cpp")
        tps_add_unit_test(test_plan_history tests/test_plan_history.cpp src/features/plan_history.cpp)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_multi_action.cpp")
        tps_add_unit_test(test_multi_action tests/test_multi_action.cpp src/features/multi_action.cpp)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_squad_formation.cpp")
        tps_add_unit_test(test_squad_formation tests/test_squad_formation.cpp src/features/squad_formation.cpp)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_sync_points.cpp")
        tps_add_unit_test(test_sync_points tests/test_sync_points.cpp src/features/sync_points.cpp)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_speed_and_hover.cpp")
        tps_add_unit_test(test_speed_and_hover tests/test_speed_and_hover.cpp src/features/speed_control.cpp src/features/path_hover.cpp)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_i18n.cpp")
        tps_add_unit_test(test_i18n tests/test_i18n.cpp src/core/i18n.cpp)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_config.cpp")
        tps_add_unit_test(test_config tests/test_config.cpp src/core/config.cpp)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e/test_e2e_protocol.cpp")
        tps_add_unit_test(test_e2e_protocol tests/e2e/test_e2e_protocol.cpp tests/e2e/e2e_protocol.cpp)
        target_include_directories(test_e2e_protocol PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e")
    endif()
endif()
