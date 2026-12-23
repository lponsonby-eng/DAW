# --- Core: plain C++20, no JUCE, so it is quick to build and easy to test.
# Engine, commands and other real-time code will live here as phases land.
add_library(livedaw_core STATIC
    claude/ClaudeSession.cpp
    claude/LocalSocket.cpp
    claude/Prompt.cpp
    claude/SidecarClient.cpp
    clips/ClipLoader.cpp
    clips/TimeStretch.cpp
    commands/CommandStore.cpp
    logs/SessionLog.cpp
    commands/NoteRecorder.cpp
    commands/ShowMode.cpp
    commands/Autosave.cpp
    commands/Song.cpp
    commands/SongFile.cpp
    commands/SongSync.cpp
    commands/Tools.cpp
    common/BuildInfo.cpp
    common/DeviceWatch.cpp
    common/JsonFile.cpp
    controllers/Mapping.cpp
    controllers/ControlActions.cpp
    controllers/Learn.cpp
    controllers/Router.cpp
    engine/DrumVoice.cpp
    engine/Engine.cpp
    engine/SectionClock.cpp
    engine/Realtime.cpp
    plugins/ChildProcess.cpp
    plugins/ClapRenderer.cpp
    plugins/HostConnection.cpp
    plugins/HostSupervisor.cpp
    plugins/PluginFiles.cpp
    plugins/PluginSlot.cpp
    plugins/Presets.cpp
    plugins/TestSynth.cpp
    plugins/ipc/SharedMemory.cpp
    samples/SampleIndex.cpp
    samples/OnlineSounds.cpp
    recreate/Recreate.cpp
    record/ShowRecorder.cpp
    setlist/Setlist.cpp
    sync/ClockSender.cpp
    soundmatch/SoundMatch.cpp)
target_include_directories(livedaw_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
foreach(lib signalsmith-stretch signalsmith-linear)
    target_include_directories(livedaw_core SYSTEM PRIVATE $<TARGET_PROPERTY:${lib},INTERFACE_INCLUDE_DIRECTORIES>)
endforeach()
# Stretching a long stem in a debug build would take minutes.
if(NOT MSVC)
    set_source_files_properties(clips/TimeStretch.cpp PROPERTIES COMPILE_OPTIONS "-O2")
endif()
find_package(Threads REQUIRED)
target_link_libraries(livedaw_core PUBLIC Threads::Threads nlohmann_json::nlohmann_json clap ${CMAKE_DL_LIBS})
if(WIN32)
    target_link_libraries(livedaw_core PUBLIC ws2_32 winmm)  # the local socket to the Claude sidecar; 1 ms timers for MIDI clock
endif()
target_compile_definitions(livedaw_core PRIVATE
    LIVEDAW_VERSION="${PROJECT_VERSION}")
if(MSVC)
    target_compile_options(livedaw_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(livedaw_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()

# --- The plugin host: a separate process per plugin (see docs/phase2-plugin-host.md).
if(LIVEDAW_BUILD_APP)
    juce_add_console_app(LiveDAWPluginHost
        PRODUCT_NAME "LiveDAWPluginHost"
        COMPANY_NAME "Live DAW"
        BUNDLE_ID com.livedaw.pluginhost
        VERSION ${PROJECT_VERSION})

    target_sources(LiveDAWPluginHost PRIVATE plugin-host/Main.cpp)

    target_compile_definitions(LiveDAWPluginHost PRIVATE
        JUCE_PLUGINHOST_VST3=1
        JUCE_PLUGINHOST_AU=0
        JUCE_PLUGINHOST_LADSPA=0
        JUCE_PLUGINHOST_LV2=0
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(LiveDAWPluginHost
        PRIVATE
            livedaw_core
            juce::juce_audio_processors
        PUBLIC
            juce::juce_recommended_config_flags
            $<$<BOOL:${LIVEDAW_LTO}>:juce::juce_recommended_lto_flags>
            juce::juce_recommended_warning_flags)
endif()

# --- The application.
if(LIVEDAW_BUILD_APP)
    juce_add_gui_app(LiveDAW
        PRODUCT_NAME "Live DAW"
        COMPANY_NAME "Live DAW"
        BUNDLE_ID com.livedaw.app
        VERSION ${PROJECT_VERSION})

    target_sources(LiveDAW PRIVATE
        app/Main.cpp
        app/ClaudePanel.cpp
        app/ControllerHub.cpp
        app/KeepAwake.cpp
        app/CrashHandler.cpp
        app/SectionStrip.cpp
        app/SessionGrid.cpp
        app/SetupWindow.cpp
        app/SongOrder.cpp
        app/EffectsWindow.cpp
        app/SetlistWindow.cpp
        app/SampleBrowser.cpp
        app/OnlineBrowser.cpp
        app/RecreateWindow.cpp
        app/MainComponent.cpp
        app/NoteEditor.cpp
        app/SoundMatcher.cpp
        app/TrackRow.cpp
        clips/AudioFileDecoder.cpp)

    target_compile_definitions(LiveDAW PRIVATE
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:LiveDAW,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:LiveDAW,JUCE_VERSION>"
        # No network or web code in the performance app: Claude calls go
        # through the Python sidecar.
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        # ASIO on Windows; JUCE bundles the header it needs.
        $<$<PLATFORM_ID:Windows>:JUCE_ASIO=1>
        # JACK on Linux, for development: its dummy driver runs the app with no sound card.
        $<$<PLATFORM_ID:Linux>:JUCE_JACK=1>
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    if(WIN32)
        target_link_libraries(LiveDAW PRIVATE dbghelp)  # crash minidumps
    endif()
    target_link_libraries(LiveDAW
        PRIVATE
            livedaw_core
            juce::juce_gui_basics
            juce::juce_audio_devices
            juce::juce_audio_formats
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            $<$<BOOL:${LIVEDAW_LTO}>:juce::juce_recommended_lto_flags>
            juce::juce_recommended_warning_flags)

    # The app starts the plugin host from its own folder.
    add_dependencies(LiveDAW LiveDAWPluginHost)
    add_custom_command(TARGET LiveDAW POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:LiveDAWPluginHost> $<TARGET_FILE_DIR:LiveDAW>
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/songs $<TARGET_FILE_DIR:LiveDAW>/songs
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/controllers $<TARGET_FILE_DIR:LiveDAW>/controllers
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/sidecar/claude_sidecar $<TARGET_FILE_DIR:LiveDAW>/sidecar/claude_sidecar
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PROJECT_SOURCE_DIR}/sidecar/run.py ${PROJECT_SOURCE_DIR}/sidecar/requirements.txt $<TARGET_FILE_DIR:LiveDAW>/sidecar
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/analysis/sound_match $<TARGET_FILE_DIR:LiveDAW>/analysis/sound_match
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/analysis/sample_index $<TARGET_FILE_DIR:LiveDAW>/analysis/sample_index
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/analysis/recreate $<TARGET_FILE_DIR:LiveDAW>/analysis/recreate
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/analysis/freesound $<TARGET_FILE_DIR:LiveDAW>/analysis/freesound
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PROJECT_SOURCE_DIR}/analysis/run.py ${PROJECT_SOURCE_DIR}/analysis/requirements.txt $<TARGET_FILE_DIR:LiveDAW>/analysis
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/library $<TARGET_FILE_DIR:LiveDAW>/library
        COMMENT "Copying the plugin host, example songs, controller mappings, the sidecars and the sound library next to the app")
endif()

# --- Unit tests.
if(LIVEDAW_BUILD_TESTS)
    # A CLAP instrument for testing the CLAP host (docs/phase8-clap.md).
    add_library(livedaw_test_clap MODULE tests/clap-test-synth/TestClapSynth.cpp)
    target_link_libraries(livedaw_test_clap PRIVATE clap)
    set_target_properties(livedaw_test_clap PROPERTIES PREFIX "" SUFFIX ".clap" OUTPUT_NAME "LiveDAWTestSynth"
        CXX_VISIBILITY_PRESET hidden)

    # A helper process for the cross-process IPC tests.
    add_executable(livedaw_ipc_peer tests/IpcPeer.cpp)
    target_link_libraries(livedaw_ipc_peer PRIVATE livedaw_core)

    add_executable(livedaw_tests
        tests/BuildInfoTests.cpp
        tests/CommandStoreTests.cpp
        tests/CommandTests.cpp
        tests/ToolTests.cpp
        tests/TransportTests.cpp
        tests/DrumVoiceTests.cpp
        tests/EnginePluginTests.cpp
        tests/EngineTests.cpp
        tests/IpcTests.cpp
        tests/PluginFilesTests.cpp
        tests/PluginSlotTests.cpp
        tests/RealtimeGuard.cpp
        tests/RealtimeGuardTests.cpp
        tests/SequencerTests.cpp
        tests/EffectsEngineTests.cpp
        tests/ClipTests.cpp
        tests/ClipLoaderTests.cpp
        tests/MappingTests.cpp
        tests/RouterTests.cpp
        tests/ControlActionsTests.cpp
        tests/LearnTests.cpp
        tests/SongFileTests.cpp
        tests/SynthTrackTests.cpp
        tests/SynthEngineTests.cpp
        tests/SynthsEngineTests.cpp
        tests/SetlistTests.cpp
        tests/RecorderTests.cpp
        tests/CueEngineTests.cpp
        tests/MacrosEngineTests.cpp
        tests/NoteRecorderTests.cpp
        tests/AutosaveTests.cpp
        tests/SectionTests.cpp
        tests/SampleTests.cpp
        tests/SampleIndexTests.cpp
        tests/OnlineSoundsTests.cpp
        tests/RecreateTests.cpp
        tests/EffectsModelTests.cpp
        tests/RecordingEngineTests.cpp
        tests/LimiterTests.cpp
        tests/DeviceWatchTests.cpp
        tests/SoundMatchTests.cpp
        tests/SnapshotExchangeTests.cpp
        tests/SongSyncTests.cpp
        tests/ClaudeSessionTests.cpp
        tests/ShowModeTests.cpp
        tests/Phase21Tests.cpp
        tests/SessionLogTests.cpp
        tests/ProfileTests.cpp
        tests/ClapRendererTests.cpp
        tests/PresetsTests.cpp
        tests/PromptTests.cpp
        tests/SidecarClientTests.cpp)
    target_include_directories(livedaw_tests PRIVATE tests)
    target_compile_definitions(livedaw_tests PRIVATE
        LIVEDAW_IPC_PEER="$<TARGET_FILE:livedaw_ipc_peer>"
        LIVEDAW_SONGS_DIR="${PROJECT_SOURCE_DIR}/songs"
        LIVEDAW_CONTROLLERS_DIR="${PROJECT_SOURCE_DIR}/controllers"
        LIVEDAW_SIDECAR_DIR="${PROJECT_SOURCE_DIR}/sidecar"
        LIVEDAW_TEST_CLAP="$<TARGET_FILE:livedaw_test_clap>")
    target_include_directories(livedaw_tests PRIVATE tests/clap-test-synth)
    # End-to-end tests against the real Claude sidecar in scripted mode (no API calls), if Python 3.11+ is here.
    find_package(Python3 3.11 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        target_compile_definitions(livedaw_tests PRIVATE LIVEDAW_PYTHON="${Python3_EXECUTABLE}")
    endif()
    # The analysis sidecar needs numpy and librosa: test it end to end only where its venv is set up
    # (analysis/setup.sh), or where LIVEDAW_ANALYSIS_PYTHON names a Python that has them.
    set(analysis_python "$ENV{LIVEDAW_ANALYSIS_PYTHON}")
    if(NOT analysis_python)
        foreach(candidate "${PROJECT_SOURCE_DIR}/analysis/.venv/bin/python" "${PROJECT_SOURCE_DIR}/analysis/.venv/Scripts/python.exe")
            if(EXISTS "${candidate}")
                set(analysis_python "${candidate}")
            endif()
        endforeach()
    endif()
    if(analysis_python)
        target_compile_definitions(livedaw_tests PRIVATE LIVEDAW_ANALYSIS_PYTHON="${analysis_python}"
            LIVEDAW_ANALYSIS_DIR="${PROJECT_SOURCE_DIR}/analysis")
    endif()
    add_dependencies(livedaw_tests livedaw_ipc_peer livedaw_test_clap)
    if(LIVEDAW_BUILD_APP)
        # End-to-end tests against the real host process.
        target_sources(livedaw_tests PRIVATE tests/HostProcessTests.cpp)
        target_compile_definitions(livedaw_tests PRIVATE LIVEDAW_PLUGIN_HOST="$<TARGET_FILE:LiveDAWPluginHost>")
        # Decoding real audio files needs JUCE's format readers.
        target_sources(livedaw_tests PRIVATE clips/AudioFileDecoder.cpp tests/AudioFileDecoderTests.cpp)
        target_link_libraries(livedaw_tests PRIVATE juce::juce_audio_formats)
        target_compile_definitions(livedaw_tests PRIVATE
            JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_STANDALONE_APPLICATION=0)
        add_dependencies(livedaw_tests LiveDAWPluginHost)
    endif()
    target_link_libraries(livedaw_tests PRIVATE livedaw_core Catch2::Catch2WithMain ${CMAKE_DL_LIBS})
    include(Catch)
    catch_discover_tests(livedaw_tests)
endif()
