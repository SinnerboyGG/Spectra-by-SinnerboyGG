# Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
# SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
# Render-check: istanzia il processor, fa passare segnali sintetici (main + sidechain
# con risonanza comune), renderizza la UI in PNG e misura il conflitto Pre vs Post.
juce_add_console_app(spectra_render_check PRODUCT_NAME "spectra_render_check")
target_sources(spectra_render_check PRIVATE
    render_check.cpp
    ${CMAKE_SOURCE_DIR}/src/PluginProcessor.cpp
    ${CMAKE_SOURCE_DIR}/src/PluginEditor.cpp
    ${CMAKE_SOURCE_DIR}/src/Parameters.cpp
    ${CMAKE_SOURCE_DIR}/src/analysis/SpectrumAnalyzer.cpp
    ${CMAKE_SOURCE_DIR}/src/gui/SpectrumView.cpp
    ${CMAKE_SOURCE_DIR}/src/gui/LookAndFeel.cpp
    ${CMAKE_SOURCE_DIR}/src/gui/WelcomeOverlay.cpp)
target_include_directories(spectra_render_check PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_BINARY_DIR}/generated)
target_compile_definitions(spectra_render_check PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JucePlugin_Name="Spectra" JucePlugin_VersionString="${SPECTRA_VERSION}")
target_link_libraries(spectra_render_check PRIVATE spectra_dsp juce::juce_audio_utils juce::juce_dsp
    juce::juce_recommended_config_flags)
