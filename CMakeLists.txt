# Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
# SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
cmake_minimum_required(VERSION 3.22)

# ---------------------------------------------------------------------------
# Versione: UNICA fonte di verita' = file VERSION (SemVer MAJOR.MINOR.PATCH).
# Da qui derivano: metadati VST3/AU, stringa mostrata nella UI, nome degli
# artifact di build e tag di release su GitHub (vMAJOR.MINOR.PATCH).
# ---------------------------------------------------------------------------
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" SPECTRA_VERSION LIMIT_COUNT 1)
string(STRIP "${SPECTRA_VERSION}" SPECTRA_VERSION)
if(NOT SPECTRA_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "VERSION deve essere SemVer MAJOR.MINOR.PATCH, trovato: '${SPECTRA_VERSION}'")
endif()

project(Spectra VERSION ${SPECTRA_VERSION} LANGUAGES C CXX)

# Niente contrazione FMA (Clang la attiva di default, e su Apple Silicon l'istruzione FMA
# c'e' sempre): cambierebbe gli arrotondamenti e romperebbe le garanzie bit-exact
# (bypass, Mix 0, bande neutre, null test). MSVC non contrae di default.
if(NOT MSVC)
    add_compile_options(-ffp-contract=off)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

option(SPECTRA_BUILD_PLUGIN "Build the JUCE plugin targets" ON)
option(SPECTRA_BUILD_TESTS "Build the DSP unit tests (no JUCE needed)" ON)
option(SPECTRA_BUILD_DEVTOOLS "Build offline render check (end-to-end visual test)" OFF)
option(SPECTRA_COPY_AFTER_BUILD "Copy plugins to the system plugin folders after build" OFF)

# Build metadata (SemVer "+build"): hash git corto, solo informativo.
set(SPECTRA_GIT_HASH "nogit")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE _hash OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_hash)
        set(SPECTRA_GIT_HASH ${_hash})
    endif()
endif()
configure_file(src/Version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/Version.h @ONLY)

# DSP puro C++ (nessuna dipendenza JUCE): testabile e riusabile.
add_library(spectra_dsp INTERFACE)
target_include_directories(spectra_dsp INTERFACE src)

if(SPECTRA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(NOT SPECTRA_BUILD_PLUGIN)
    return()
endif()

# JUCE: versione fissata. Per usare una copia locale:
#   -DFETCHCONTENT_SOURCE_DIR_JUCE=/percorso/JUCE
include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.6
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

if(MSVC)
    # Runtime statico: nessun VC++ redistributable richiesto sulle macchine degli utenti.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(SPECTRA_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND SPECTRA_FORMATS AU)
endif()

juce_add_plugin(Spectra
    PRODUCT_NAME "Spectra"
    COMPANY_NAME "SinnerboyGG"
    COMPANY_WEBSITE "https://github.com/SinnerboyGG/Spectra-by-SinnerboyGG"
    BUNDLE_ID "com.sinnerboygg.spectra"
    VERSION ${SPECTRA_VERSION}
    DESCRIPTION "Spectra by SinnerboyGG - zero-latency precision EQ with sidechain conflict analysis"
    # Codici a 4 caratteri: NON cambiarli mai dopo la prima release,
    # altrimenti le DAW vedono un plugin diverso e i progetti salvati si rompono.
    PLUGIN_MANUFACTURER_CODE Snbg
    PLUGIN_CODE Spct
    FORMATS ${SPECTRA_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx EQ Analyzer
    AU_MAIN_TYPE kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD ${SPECTRA_COPY_AFTER_BUILD})

target_sources(Spectra PRIVATE
    src/PluginProcessor.cpp
    src/PluginEditor.cpp
    src/Parameters.cpp
    src/analysis/SpectrumAnalyzer.cpp
    src/gui/SpectrumView.cpp
    src/gui/LookAndFeel.cpp
    src/gui/WelcomeOverlay.cpp)

target_include_directories(Spectra PRIVATE src ${CMAKE_CURRENT_BINARY_DIR}/generated)

target_compile_definitions(Spectra PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(Spectra
    PRIVATE
        spectra_dsp
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Test d'integrazione sul processor reale (oversampling JUCE, null test in ogni modalita').
if(SPECTRA_BUILD_TESTS)
    juce_add_console_app(spectra_plugin_tests PRODUCT_NAME "spectra_plugin_tests")
    target_sources(spectra_plugin_tests PRIVATE
        tests/plugin_tests.cpp
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/Parameters.cpp
        src/analysis/SpectrumAnalyzer.cpp
        src/gui/SpectrumView.cpp
        src/gui/LookAndFeel.cpp
        src/gui/WelcomeOverlay.cpp)
    target_include_directories(spectra_plugin_tests PRIVATE src ${CMAKE_CURRENT_BINARY_DIR}/generated)
    target_compile_definitions(spectra_plugin_tests PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JucePlugin_Name="Spectra" JucePlugin_VersionString="${SPECTRA_VERSION}")
    target_link_libraries(spectra_plugin_tests PRIVATE spectra_dsp juce::juce_audio_utils juce::juce_dsp
        juce::juce_recommended_config_flags)
    add_test(NAME plugin COMMAND spectra_plugin_tests)
endif()

if(SPECTRA_BUILD_DEVTOOLS)
    add_subdirectory(tools)
endif()
