cmake_minimum_required(VERSION 3.22)

set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project(SubGuard VERSION 2.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# ----------------------------------------------------------------- engine
# Portable analysis engine, no dependencies.
add_library(subguard_core STATIC core/LfeEngine.cpp core/TransientDetector.cpp core/PlaybackSim.cpp core/Loudness532.cpp core/AnalysisRunner.cpp core/RoomSim.cpp core/TestSignals.cpp core/Timecode.cpp core/EventLog.cpp core/OfflineAnalysis.cpp core/Verdict.cpp core/Integrated.cpp core/MooreLoudness.cpp core/Conformance.cpp core/ChannelGuess.cpp core/ChannelMetadata.cpp core/DeliverableChecks.cpp core/StageAlignment.cpp)
target_include_directories(subguard_core PUBLIC core)
find_package(Threads REQUIRED)
target_link_libraries(subguard_core PUBLIC Threads::Threads)

# The engine tests: not built with the app (cmake --build build --target engine_tests to build them)
add_executable(engine_tests EXCLUDE_FROM_ALL tests/EngineTests.cpp)
target_link_libraries(engine_tests PRIVATE subguard_core)

# Writes the 5.1 test files and what the engine reads on each of them (not built with the app:
# cmake --build build --target subguard_testfiles).
add_executable(subguard_testfiles EXCLUDE_FROM_ALL tools/TestFiles.cpp)
target_link_libraries(subguard_testfiles PRIVATE subguard_core)

# -------------------------------------------------------------------- app
option(SUBGUARD_BUILD_APP "Build the application (needs JUCE)" ON)
# The showcase: the LFE / LCR spectrum alone, to show on screen, as "LFE Analyzer", without the
# SubGUARD name or icon (build_showcase.sh). No score, no playback systems, no other window.
option(SUBGUARD_SHOWCASE "Build the showcase analyzer instead of the full app" OFF)

if(SUBGUARD_BUILD_APP)
    # Use a local JUCE checkout with -DSUBGUARD_JUCE_PATH=..., else download it.
    set(SUBGUARD_JUCE_PATH "" CACHE PATH "Path to an existing JUCE checkout")

    if(SUBGUARD_JUCE_PATH)
        add_subdirectory("${SUBGUARD_JUCE_PATH}" juce EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        FetchContent_Declare(juce
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.9
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(juce)
    endif()

    # Optional artwork: drop the files in assets/ and they are built in.
    set(icon_args "")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png" AND NOT SUBGUARD_SHOWCASE)
        set(icon_args ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png")
    endif()

    if(SUBGUARD_SHOWCASE)
        set(subguard_product "LFE Analyzer")
        set(subguard_company "LFE Analyzer")
        set(subguard_bundle "com.lfeanalyzer.app")
        set(subguard_microphone "LFE Analyzer needs access to the audio input to show the spectrum.")
    else()
        set(subguard_product "SubGuard")
        set(subguard_company "SubGuard")
        set(subguard_bundle "com.subguard.analyzer")
        set(subguard_microphone "SubGuard needs access to the audio input to analyze low frequencies.")
    endif()

    juce_add_gui_app(SubGuard
        PRODUCT_NAME "${subguard_product}"
        COMPANY_NAME "${subguard_company}"
        BUNDLE_ID "${subguard_bundle}"
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "${subguard_microphone}"
        ${icon_args})

    target_sources(SubGuard PRIVATE
        app/Main.cpp
        app/MainComponent.cpp
        app/Widgets.cpp
        app/LogView.cpp
        app/StageView.cpp
        app/Lang.cpp)

    target_compile_definitions(SubGuard PRIVATE
        JUCE_WEB_BROWSER=1
        JUCE_USE_CURL=0
        JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:SubGuard,JUCE_PRODUCT_NAME>"
        JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:SubGuard,JUCE_VERSION>"
        SUBGUARD_SHOWCASE=$<BOOL:${SUBGUARD_SHOWCASE}>)

    target_link_libraries(SubGuard
        PRIVATE
            subguard_core
            juce::juce_audio_devices
            juce::juce_audio_formats
            juce::juce_gui_basics
            juce::juce_gui_extra
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/logo.png" AND NOT SUBGUARD_SHOWCASE)
        juce_add_binary_data(SubGuardAssets
            HEADER_NAME SubGuardAssets.h
            NAMESPACE SubGuardAssets
            SOURCES assets/logo.png)
        target_link_libraries(SubGuard PRIVATE SubGuardAssets)
        target_compile_definitions(SubGuard PRIVATE SUBGUARD_HAS_LOGO=1)
    endif()
endif()
