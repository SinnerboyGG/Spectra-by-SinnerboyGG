// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Parameters.h"
#include "analysis/SpectrumAnalyzer.h"
#include "dsp/DryWetMixer.h"
#include "dsp/LinearPhaseEngine.h"
#include <juce_dsp/juce_dsp.h>

namespace spectra
{
class SpectraProcessor final : public juce::AudioProcessor,
                               private juce::AudioProcessorValueTreeState::Listener,
                               private juce::AsyncUpdater
{
public:
    SpectraProcessor();
    ~SpectraProcessor() override;

    // --- Ciclo di vita / audio ---
    void prepareToPlay (double sampleRate, int maxBlockSize) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    // Elaborazione a 64 bit nativa quando la DAW la offre (Reaper, Cubase, Studio One...).
    bool supportsDoublePrecisionProcessing() const override { return true; }
    juce::AudioProcessorParameter* getBypassParameter() const override;

    // --- Editor ---
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    // --- Info ---
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    // Linear Phase: coda = lunghezza del kernel FIR (le DAW non tagliano il riverbero del filtro).
    double getTailLengthSeconds() const override { return tailSeconds.load(); }

    // --- Programmi (non usati; molte DAW richiedono almeno 1) ---
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    // --- Stato ---
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // --- Accesso per l'editor ---
    juce::AudioProcessorValueTreeState apvts;
    const ParamRefs params;
    AnalyzerFifo fifoPre, fifoPost, fifoSide;
    std::atomic<double> currentSampleRate { 48000.0 };
    // Sample rate a cui gira l'EQ (host * fattore di oversampling): la UI disegna la
    // curva con gli stessi filtri che sente l'utente.
    std::atomic<double> eqSampleRate { 48000.0 };

    // Applica la modalita' scelta nei parametri (oversampling, Linear Phase e sua qualita'):
    // aggiorna la latenza dichiarata e chiede al thread audio di passare alla nuova
    // modalita' con una breve dissolvenza. Solo dal thread dei messaggi.
    void updateProcessingMode();
    // Fattore di oversampling effettivo per i parametri attuali (1 in Linear Phase).
    int requestedOversamplingFactor() const noexcept;
    // true quando l'uscita viene dal motore Linear Phase (la UI disegna la curva a fase zero).
    std::atomic<bool> linearPhaseActive { false };
    // Latenza della modalita' attiva sul thread audio (diventa uguale a quella dichiarata
    // quando lo switch, con l'eventuale attesa del kernel LP, e' completato).
    std::atomic<int> activeLatencySamples { 0 };

    enum class SideStatus { notConnected, silent, active, mirrorsMain };
    SideStatus getSideStatus() const noexcept { return (SideStatus) sideStatus.load(); }

    std::atomic<int> editorWidth { 1240 }, editorHeight { 720 };

    // Guadagno dinamico attuale per banda (dB), scritto dal thread audio, letto dalla UI.
    std::array<std::atomic<float>, numBands> dynamicGainDb {};
    // Livello attuale del detector per banda (dBFS, canale o sidechain), per il meter della soglia.
    std::array<std::atomic<float>, numBands> detectorLevelDb {};

private:
    template <typename T> void process (juce::AudioBuffer<T>&, bool forceBypass);
    template <typename T> void processChunk (T* const* io, int numCh, int n, const juce::AudioBuffer<T>* side,
                                             int sideOffset, bool forceBypass);
    void parameterChanged (const juce::String&, float) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override { updateProcessingMode(); }
    // Modalita': 0, 1, 2 = Zero Latency con oversampling 1x/2x/4x; 3 = Linear Phase.
    static constexpr int lpMode = 3;
    using LinearPhase = dsp::LinearPhaseEngine<numBands>;
    int requestedModeFromParams() const noexcept;
    int requestedQualityFromParams() const noexcept;
    int latencyFor (int mode, int quality) const noexcept;
    bool modeReady (int mode, int quality) noexcept;
    void activateMode (int mode, int quality) noexcept;
    void prepareLinearPhase (int quality);
    static int factorIndexFor (int factor) noexcept { return factor >= 4 ? 2 : factor >= 2 ? 1 : 0; }

    dsp::Equalizer<numBands> eq;
    dsp::DryWetMixer mixer;
    dsp::MonoDelay sideDelay;
    // Oversampler preallocati per 2x e 4x (indice 1, 2): cambiare modalita' non alloca.
    std::array<std::unique_ptr<juce::dsp::Oversampling<double>>, 3> oversamplers;
    // Oversampler del sidechain, identici a quelli del main (stesso ritardo: detector allineati).
    // Usati solo se almeno una banda dinamica legge il sidechain.
    std::array<std::unique_ptr<juce::dsp::Oversampling<double>>, 3> sideOversamplers;
    bool sideOversamplerRunning = false;
    std::array<std::atomic<int>, 3> latencyForFactor {};
    // Motore Linear Phase: creato solo quando serve (fuori dal thread audio), poi pubblicato
    // al thread audio tramite puntatore atomico; vive fino alla distruzione del plugin.
    std::unique_ptr<LinearPhase> linearPhase;
    std::atomic<LinearPhase*> linearPhaseReady { nullptr };
    std::atomic<int> requestedMode { 0 }, requestedQuality { 1 };
    std::atomic<double> tailSeconds { 0.0 };
    int activeMode = 0, switchToMode = 0, switchToQuality = 1;
    bool switchingMode = false;
    double hostSampleRate = 48000.0;
    juce::AudioBuffer<double> dryScratch, workScratch, sideScratch;
    juce::AudioBuffer<float> monoScratch; // [0]=pre, [1]=post, [2]=side
    std::atomic<int> sideStatus { (int) SideStatus::notConnected };
    int sideSilentSamples = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectraProcessor)
};
} // namespace spectra
