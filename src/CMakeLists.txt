# --- Core: plain C++20, no JUCE, so it is quick to build and easy to test.
# Engine, commands and other real-time code will live here as phases land.
add_library(livedaw_core STATIC
    common/BuildInfo.cpp
    engine/Engine.cpp
    engine/Realtime.cpp)
target_include_directories(livedaw_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(livedaw_core PRIVATE
    LIVEDAW_VERSION="${PROJECT_VERSION}")
if(MSVC)
    target_compile_options(livedaw_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(livedaw_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()

# --- The application.
if(LIVEDAW_BUILD_APP)
    juce_add_gui_app(LiveDAW
        PRODUCT_NAME "Live DAW"
        COMPANY_NAME "Live DAW"
        VERSION ${PROJECT_VERSION})

    target_sources(LiveDAW PRIVATE
        app/Main.cpp
        app/MainComponent.cpp)

    target_compile_definitions(LiveDAW PRIVATE
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:LiveDAW,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:LiveDAW,JUCE_VERSION>"
        # No network or web code in the performance app: Claude calls go
        # through the Python sidecar.
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        # ASIO on Windows; JUCE bundles the header it needs.
        $<$<PLATFORM_ID:Windows>:JUCE_ASIO=1>
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(LiveDAW
        PRIVATE
            livedaw_core
            juce::juce_gui_basics
            juce::juce_audio_devices
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endif()

# --- Unit tests.
if(LIVEDAW_BUILD_TESTS)
    add_executable(livedaw_tests
        tests/BuildInfoTests.cpp
        tests/EngineTests.cpp
        tests/RealtimeGuard.cpp
        tests/RealtimeGuardTests.cpp)
    target_include_directories(livedaw_tests PRIVATE tests)
    target_link_libraries(livedaw_tests PRIVATE livedaw_core Catch2::Catch2WithMain ${CMAKE_DL_LIBS})
    include(Catch)
    catch_discover_tests(livedaw_tests)
endif()
