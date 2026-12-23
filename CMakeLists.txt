cmake_minimum_required(VERSION 3.22)

project(LiveDAW VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Source files are UTF-8 (labels like "·", test paths like "Über Pad.fxp"). MSVC otherwise reads
# them in the Windows code page, which garbles u8"" literals.
if(MSVC)
    add_compile_options(/utf-8)
endif()
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(LIVEDAW_BUILD_APP "Build the JUCE application" ON)
option(LIVEDAW_BUILD_TESTS "Build the unit tests" ON)
option(LIVEDAW_LTO "Optimise the app across files when linking (slow; turn off while developing)" ON)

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

# JSON for the command layer (tool schemas, songs on disk). Never used on the audio thread.
FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(nlohmann_json)

# CLAP plugins (docs/phase8-clap.md): the official SDK, MIT, C headers only.
FetchContent_Declare(clap
    GIT_REPOSITORY https://github.com/free-audio/clap.git
    GIT_TAG 1.2.11
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(clap)

# Time-stretching and pitch-shifting audio clips off the audio thread (docs/phase21-redesign.md): MIT, headers only.
FetchContent_Declare(signalsmith-stretch
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG 1.4.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(signalsmith-stretch)

if(LIVEDAW_BUILD_TESTS)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.16.1
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(Catch2)
    enable_testing()
endif()

add_subdirectory(src)
