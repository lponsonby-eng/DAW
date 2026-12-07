cmake_minimum_required(VERSION 3.22)

project(LiveDAW VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(LIVEDAW_BUILD_APP "Build the JUCE application" ON)
option(LIVEDAW_BUILD_TESTS "Build the unit tests" ON)

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# Pinned dependencies. JUCE is used under AGPLv3 (see docs/migration-plan.md).
if(LIVEDAW_BUILD_APP)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.6
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

if(LIVEDAW_BUILD_TESTS)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.16.1
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(Catch2)
    enable_testing()
endif()

add_subdirectory(src)
