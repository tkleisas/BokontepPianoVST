cmake_minimum_required(VERSION 3.22)

project(BokontepPianoVST VERSION 0.2.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BOKONTEP_BUILD_PLUGIN "Build JUCE audio plugins (VST3, LV2, CLAP, Standalone)" ON)
option(BOKONTEP_BUILD_CLAP "Build CLAP plugin via clap-juce-extensions" ON)
option(BOKONTEP_BUILD_CLI "Build headless WAV render CLI" ON)
option(BOKONTEP_BUILD_TESTS "Build automated DSP unit & stress test suite" ON)
option(BOKONTEP_BUILD_SCREENSHOTS "Build automated UI screenshot generator" OFF)

# ------------------------------------------------------------------------------
# Pure C++ DSP library (no JUCE dependency)
# ------------------------------------------------------------------------------
add_library(bokontep_dsp INTERFACE)
target_include_directories(bokontep_dsp INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_features(bokontep_dsp INTERFACE cxx_std_20)

# ------------------------------------------------------------------------------
# Headless CLI renderer for fast DSP iteration & verification
# ------------------------------------------------------------------------------
if(BOKONTEP_BUILD_CLI)
    add_executable(bokontep_render_cli
        tools/render_cli/main.cpp
    )
    target_link_libraries(bokontep_render_cli PRIVATE bokontep_dsp)
    if(MSVC)
        target_compile_options(bokontep_render_cli PRIVATE /W4 /O2)
    else()
        target_compile_options(bokontep_render_cli PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

# ------------------------------------------------------------------------------
# Automated DSP Unit & Stress Test Suite (CTest)
# ------------------------------------------------------------------------------
if(BOKONTEP_BUILD_TESTS)
    enable_testing()
    add_executable(bokontep_dsp_tests
        tests/dsp_tests.cpp
    )
    target_link_libraries(bokontep_dsp_tests PRIVATE bokontep_dsp)
    if(MSVC)
        target_compile_options(bokontep_dsp_tests PRIVATE /W4 /O2)
    else()
        target_compile_options(bokontep_dsp_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME BokontepDspTests COMMAND bokontep_dsp_tests)
endif()

# ------------------------------------------------------------------------------
# JUCE 8 + CLAP Plugin Targets (VST3, LV2, CLAP, Standalone)
# ------------------------------------------------------------------------------
if(BOKONTEP_BUILD_PLUGIN)
    include(FetchContent)

    FetchContent_Declare(
        JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.6
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(JUCE)

    if(BOKONTEP_BUILD_CLAP)
        FetchContent_Declare(
            clap-juce-extensions
            GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
            GIT_TAG main
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(clap-juce-extensions)
    endif()

    set(BOKONTEP_FORMATS VST3 Standalone)
    if(UNIX AND NOT APPLE)
        list(APPEND BOKONTEP_FORMATS LV2)
    elseif(WIN32)
        list(APPEND BOKONTEP_FORMATS LV2)
    endif()

    juce_add_plugin(BokontepPiano
        COMPANY_NAME "Bokontep"
        PRODUCT_NAME "Bokontep Piano"
        PLUGIN_MANUFACTURER_CODE Bknt
        PLUGIN_CODE Bpno
        FORMATS ${BOKONTEP_FORMATS}
        LV2URI "https://bokontep.com/plugins/piano"
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        COPY_PLUGIN_AFTER_BUILD FALSE
    )

    target_sources(BokontepPiano PRIVATE
        src/plugin/PluginProcessor.cpp
        src/ui/PianoEditor.cpp
    )

    target_include_directories(BokontepPiano PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )

    target_compile_definitions(BokontepPiano PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
    )

    target_link_libraries(BokontepPiano PRIVATE
        bokontep_dsp
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_dsp
        juce::juce_gui_basics
        juce::juce_gui_extra
    )

    if(MSVC)
        target_compile_options(BokontepPiano PRIVATE /W4 $<$<CONFIG:Release>:/O2 /fp:fast>)
    else()
        target_compile_options(BokontepPiano PRIVATE -Wall -Wextra $<$<CONFIG:Release>:-O3 -fno-math-errno -fno-trapping-math>)
    endif()

    if(BOKONTEP_BUILD_CLAP)
        clap_juce_extensions_plugin(
            TARGET BokontepPiano
            CLAP_ID "com.bokontep.piano"
            CLAP_FEATURES instrument "physical-modeling" stereo
        )
    endif()

    if(BOKONTEP_BUILD_SCREENSHOTS)
        juce_add_console_app(bokontep_screenshots
            PRODUCT_NAME "Bokontep Screenshot Generator"
        )
        target_sources(bokontep_screenshots PRIVATE
            tools/screenshot_gen/main.cpp
        )
        target_include_directories(bokontep_screenshots PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
        )
        target_link_libraries(bokontep_screenshots PRIVATE
            BokontepPiano
            juce::juce_audio_utils
            juce::juce_audio_processors
            juce::juce_gui_basics
            juce::juce_gui_extra
        )
    endif()
endif()
