// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "gui/LookAndFeel.h"
#include "gui/SpectrumView.h"
#include "gui/WelcomeOverlay.h"

namespace spectra
{
class SpectraEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SpectraEditor (SpectraProcessor&);
    ~SpectraEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshNow() { timerCallback(); } // usato dal render-check offline
    ui::WelcomeOverlay& getWelcome() noexcept { return welcome; }
    juce::Button& getHelpButton() noexcept { return helpButton; }

private:
    static constexpr int minWidth = 1220; // header: logo + modalita' + RTA + STEREO + Mix/Output/Bypass
    using SliderAtt = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAtt = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAtt  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Knob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<SliderAtt> att;
    };

    void timerCallback() override;
    void selectBand (int);
    void setupKnob (Knob&, const juce::String& name, bool textBox = true);
    void setRtaPost (bool post);
    void setDynSource (DynSource);
    void setChannel (dsp::ChannelMode);
    bool monoInput() const { return proc.getMainBusNumInputChannels() < 2; }

    // Meter del detector: livello attuale (canale o sidechain) contro la soglia.
    struct DetectorMeter final : public juce::Component, public juce::SettableTooltipClient
    {
        float levelDb = -120.0f, thresholdDb = -30.0f;
        bool active = false;
        juce::Colour colour;
        void paint (juce::Graphics&) override;
    };

    SpectraProcessor& proc;
    ui::SpectraLookAndFeel lnf;
    juce::TooltipWindow tooltips { this, 600 };
    ui::SpectrumView spectrum;

    // Header
    juce::TextButton preButton { "PRE" }, postButton { "POST" }, bypassButton { "BYPASS" };
    Knob sens, mix, out;
    // Sezione STEREO (globale, solo Side): Mono Maker e Stereo Width.
    Knob monoKnob, widthKnob;
    juce::Rectangle<int> stereoArea;
    std::unique_ptr<ButtonAtt> bypassAtt;
    // Modalita' di elaborazione: Zero Latency / Linear Phase, qualita' LP (solo Linear Phase),
    // oversampling (solo Zero Latency).
    juce::TextButton zeroLatButton { "ZERO LATENCY" }, linPhaseButton { "LINEAR PHASE" };
    juce::ComboBox oversamplingBox, qualityBox;
    std::unique_ptr<ComboAtt> oversamplingAtt, qualityAtt;
    int shownLatency = -1;
    juce::Label sideLabel;

    // Pannello banda
    std::array<juce::TextButton, numBands> chips;
    juce::TextButton bandOn { "ON" }, dynOn { "DYNAMIC" };
    juce::TextButton srcInt { "INT" }, srcSc { "SC" }; // sorgente del detector dinamico
    juce::TextButton chSt { "ST" }, chMid { "M" }, chSide { "S" }; // canale della banda
    juce::Label scWarning;
    DetectorMeter detMeter;
    juce::ComboBox bandType, bandSlope;
    Knob freq, gain, q, thresh, range, attack, release;
    std::unique_ptr<ButtonAtt> onAtt, dynAtt;
    std::unique_ptr<ComboAtt> typeAtt, slopeAtt;
    int selected = 0;

    juce::Rectangle<int> header, footer, bandPanel, dynPanel;

    // Benvenuto: overlay interno (sempre l'ultimo figlio, sopra tutto) e pulsante "?" accanto alla firma.
    juce::TextButton helpButton { "?" };
    ui::WelcomeOverlay welcome;
    juce::Rectangle<float> logoArea() const { return header.toFloat().reduced (22, 12).withWidth (420); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectraEditor)
};
} // namespace spectra
