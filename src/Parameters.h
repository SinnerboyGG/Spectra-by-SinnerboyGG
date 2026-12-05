// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "dsp/Equalizer.h"

namespace spectra
{
inline constexpr int numBands = 12;
using EqParamsN = dsp::EqParams<numBands>;

// ID dei parametri: STABILI per sempre (le DAW salvano automazioni e preset con questi ID).
// Per aggiungere parametri in futuro: nuovi ID con versionHint piu' alto, mai rinominare.
namespace ids
{
    inline juce::String band (int i, const char* what) { return "b" + juce::String (i + 1) + "_" + what; }
    inline constexpr const char* outGain     = "out_gain";
    inline constexpr const char* bypass      = "bypass";
    inline constexpr const char* rtaPost     = "rta_post";
    inline constexpr const char* sensitivity = "conflict_sens";
    // versionHint 3: Mix e modalita' di elaborazione.
    inline constexpr const char* mix          = "mix";
    inline constexpr const char* phaseMode    = "phase_mode";   // non automatizzabile (cambia la latenza)
    inline constexpr const char* lpQuality    = "lp_quality";   // non automatizzabile (cambia la latenza)
    inline constexpr const char* oversampling = "oversampling"; // non automatizzabile (cambia la latenza)
    // versionHint 4: sorgente del detector dinamico per banda (band (i, "dyn_src")) e scala dB del display.
    inline constexpr const char* displayRange = "display_range"; // solo visualizzazione, non automatizzabile
    // versionHint 5: canale per banda (band (i, "ch")): Stereo, Mid, Side.
    // versionHint 6: stadio stereo globale (solo Side).
    inline constexpr const char* monoFreq    = "mono_freq";    // Mono Maker, 0-500 Hz, < 20 Hz = Off
    inline constexpr const char* stereoWidth = "stereo_width"; // 0-200 %
}

// Sorgente del detector dell'EQ dinamico (b{i}_dyn_src).
enum class DynSource : int { internal = 0, sidechain = 1 };
juce::StringArray dynSourceNames();
// Canale della banda (b{i}_ch): stesso ordine di dsp::ChannelMode.
juce::StringArray channelModeNames();
// Scala verticale del display (display_range): +-12 dB (default) o +-24 dB.
juce::StringArray displayRangeNames();
inline constexpr float displayRangesDb[] = { 12.0f, 24.0f }; // indice = valore del parametro

// Modalita' di fase: Zero Latency (default, latenza 0) o Linear Phase (FIR, latenza dichiarata).
enum class PhaseMode : int { zeroLatency = 0, linearPhase = 1 };
juce::StringArray phaseModeNames();
juce::StringArray lpQualityNames();
juce::StringArray oversamplingNames();
inline constexpr int oversamplingFactors[] = { 1, 2, 4 }; // indice = valore del parametro

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
juce::StringArray filterTypeNames();
juce::StringArray slopeNames();

// Lettura lock-free dei parametri (thread audio e UI).
struct ParamRefs
{
    struct Band
    {
        std::atomic<float> *on, *type, *freq, *gain, *q, *slope;
        std::atomic<float> *dyn, *dynRange, *thresh, *attack, *release, *dynSrc, *channel;
    };
    std::array<Band, numBands> bands {};
    std::atomic<float>* outGain = nullptr;
    std::atomic<float>* bypass = nullptr;
    std::atomic<float>* rtaPost = nullptr;
    std::atomic<float>* sensitivity = nullptr;
    std::atomic<float>* mix = nullptr;
    std::atomic<float>* phaseMode = nullptr;
    std::atomic<float>* lpQuality = nullptr;
    std::atomic<float>* oversampling = nullptr;
    std::atomic<float>* displayRange = nullptr;
    std::atomic<float>* monoFreq = nullptr;
    std::atomic<float>* stereoWidth = nullptr;

    explicit ParamRefs (juce::AudioProcessorValueTreeState&);
    EqParamsN snapshot() const noexcept;
};
} // namespace spectra
