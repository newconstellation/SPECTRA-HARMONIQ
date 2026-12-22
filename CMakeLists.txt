cmake_minimum_required(VERSION 3.22)

# Must come before project(), which otherwise fixes it to the build Mac's own version.
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")

project(SPECTRA_HARMONIQ VERSION 0.2.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(SH_BUILD_TESTS "Build the DSP unit tests" ON)
option(SH_BUILD_PLUGIN "Build the JUCE plugin (needs JUCE)" ON)
option(SH_COPY_PLUGIN "Copy the built plugin into the user plug-in folders" OFF)

# ---------------------------------------------------------------------------
# DSP core: plain C++, no JUCE, unit tested on its own.
# ---------------------------------------------------------------------------
add_library(sh_dsp STATIC
    source/dsp/ToneBank.cpp
    source/dsp/CutFilter.cpp
    source/dsp/DynamicBand.cpp
    source/dsp/DriveBus.cpp
    source/dsp/ColorStages.cpp
    source/dsp/AnalogSaturator.cpp)
target_include_directories(sh_dsp PUBLIC source)
set_target_properties(sh_dsp PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(sh_dsp PRIVATE /W4)
else()
    target_compile_options(sh_dsp PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
endif()

include(FetchContent)

# ---------------------------------------------------------------------------
# Plugin
# ---------------------------------------------------------------------------
if(SH_BUILD_PLUGIN)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.9
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)

    if(APPLE)
        set(SH_FORMATS AU VST3 Standalone)
    else()
        set(SH_FORMATS VST3 Standalone)
    endif()

    juce_add_plugin(SpectraHarmoniq
        COMPANY_NAME "SPECTRA"
        BUNDLE_ID "com.spectra.harmoniq"
        PLUGIN_MANUFACTURER_CODE Sptr
        PLUGIN_CODE Hmq1
        PRODUCT_NAME "SPECTRA HARMONIQ"
        PLUGIN_NAME "SPECTRA HARMONIQ"
        DESCRIPTION "Parallel Tone Engine"
        FORMATS ${SH_FORMATS}
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        AU_MAIN_TYPE kAudioUnitType_Effect
        VST3_CATEGORIES Fx EQ Mastering
        COPY_PLUGIN_AFTER_BUILD ${SH_COPY_PLUGIN})

    target_sources(SpectraHarmoniq PRIVATE
        source/PluginProcessor.cpp
        source/PluginEditor.cpp
        source/Parameters.cpp
        source/PresetManager.cpp
        source/ui/Theme.cpp
        source/ui/Controls.cpp
        source/ui/Displays.cpp)

    # Fonts from the mockup, under the SIL Open Font License (resources/fonts/OFL-*.txt).
    juce_add_binary_data(sh_assets SOURCES
        resources/fonts/Michroma-Regular.ttf
        resources/fonts/BarlowSemiCondensed-SemiBold.ttf
        resources/fonts/BarlowSemiCondensed-Bold.ttf
        resources/fonts/IBMPlexMono-Regular.ttf
        resources/fonts/IBMPlexMono-Medium.ttf)
    set_target_properties(sh_assets PROPERTIES POSITION_INDEPENDENT_CODE ON)

    target_compile_definitions(SpectraHarmoniq PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(SpectraHarmoniq
        PRIVATE
            sh_dsp
            sh_assets
            juce::juce_audio_utils
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(SH_BUILD_TESTS)
    FetchContent_Declare(googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.15.2
        GIT_SHALLOW ON)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    enable_testing()
    add_executable(sh_dsp_tests
        tests/ToneBankTests.cpp
        tests/CutFilterTests.cpp
        tests/DynamicBandTests.cpp
        tests/DriveBusTests.cpp
        tests/ColorStagesTests.cpp
        tests/AnalogSaturatorTests.cpp
        tests/CoefficientCacheTests.cpp)
    target_link_libraries(sh_dsp_tests PRIVATE sh_dsp GTest::gtest_main)
    include(GoogleTest)
    # PRE_TEST: list the tests when ctest runs, not at link time. Xcode signs
    # the test programs after linking, and macOS kills unsigned arm64 binaries.
    gtest_discover_tests(sh_dsp_tests DISCOVERY_MODE PRE_TEST)

    if(SH_BUILD_PLUGIN)
        # Runs the whole processor (Mid/Side routing, bypass, state) without a host.
        add_executable(sh_plugin_tests tests/ProcessorTests.cpp)
        target_link_libraries(sh_plugin_tests PRIVATE SpectraHarmoniq sh_dsp juce::juce_audio_utils juce::juce_dsp GTest::gtest_main)
        target_include_directories(sh_plugin_tests PRIVATE source)
        gtest_discover_tests(sh_plugin_tests DISCOVERY_TIMEOUT 60 DISCOVERY_MODE PRE_TEST)

        # CPU benchmark and render-for-comparison tool (not run by ctest).
        add_executable(sh_bench tests/ProcessorBench.cpp)
        target_link_libraries(sh_bench PRIVATE SpectraHarmoniq sh_dsp juce::juce_audio_utils juce::juce_dsp)
        target_include_directories(sh_bench PRIVATE source)
    endif()
endif()
