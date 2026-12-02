# Offline demo-video renderer for SPECTRA HARMONIQ (macOS).
#
# Runs the real processor and editor on a stretch of audio, steps through the
# factory presets, and writes the processed audio (WAV) plus raw 1920x1080 BGRA
# frames on stdout for encode.swift. See render.sh.

cmake_minimum_required(VERSION 3.22)
project(sh_demo_video LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(SH_BUILD_TESTS OFF CACHE BOOL "" FORCE)

add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../.. spectra_harmoniq)

add_executable(sh_demo_render DemoRender.cpp)
target_include_directories(sh_demo_render PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../source)
target_link_libraries(sh_demo_render PRIVATE
    SpectraHarmoniq sh_dsp sh_assets
    juce::juce_audio_utils juce::juce_dsp
    "-framework CoreFoundation")
