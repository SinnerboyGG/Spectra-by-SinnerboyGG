// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

namespace spectra::ui
{
// Display principale: RTA (main + sidechain), conflitti in rosso, curva EQ
// (totale + area di ogni banda + escursione dinamica) e nodi interattivi.
//  - doppio click su area vuota: crea una banda
//  - trascina: frequenza/guadagno (Shift = regolazione fine) · rotella: Q
//  - click destro su un nodo: tipo, pendenza, canale (Stereo/Mid/Side), dinamico, elimina
//  - con bande Mid/Side: curva principale = Mid, curva tratteggiata = Side (legenda MID / SIDE)
//  - Mono Maker attivo: linea alla frequenza di taglio e zona mono ombreggiata
//  - selettore "12 | 24" in alto a destra: scala dB dell'asse EQ (solo visualizzazione)
class SpectrumView final : public juce::Component, private juce::Timer
{
public:
    explicit SpectrumView (SpectraProcessor&);
    ~SpectrumView() override;

    std::function<void (int)> onBandSelected;
    void setSelectedBand (int b) { selected = b; repaint(); }
    const SpectrumAnalyzer::Result& analysis() const noexcept { return analyzer.result(); }
    void refreshNow() { timerCallback(); } // usato anche dal render-check offline

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hovered = -1; }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static constexpr float rtaTopDb = 6.0f, rtaBottomDb = -84.0f;
    float getEqRangeDb() const noexcept { return eqRangeDb; }

private:
    void timerCallback() override;
    float xForHz (float hz) const;
    float hzForX (float x) const;
    float yForEqDb (float db) const;
    float eqDbForY (float y) const;
    float yForRtaDb (float db) const;
    juce::Point<float> nodePosition (int band) const;
    int hitTestNode (juce::Point<float>) const;
    juce::RangedAudioParameter* param (int band, const char* what) const;
    void setParam (int band, const char* what, float value);
    void showBandMenu (int band);
    void rebuildCurves();
    void drawGrid (juce::Graphics&);
    void drawSpectra (juce::Graphics&);
    void drawCurves (juce::Graphics&);
    void drawMonoMaker (juce::Graphics&);
    bool monoInput() const { return proc.getMainBusNumInputChannels() < 2; }
    void drawNodes (juce::Graphics&);
    void drawReadout (juce::Graphics&, int band);
    void setDisplayRange (int index);
    void syncDisplayRange();

    SpectraProcessor& proc;
    SpectrumAnalyzer analyzer;
    EqParamsN params;
    std::array<float, numBands> dyn {};
    std::array<std::vector<float>, numBands> bandDb;   // risposta di ogni banda (dB) per pixel
    std::array<std::vector<float>, numBands> rangeDb;  // risposta al massimo dell'escursione dinamica
    std::vector<float> totalDb, sideDb; // sideDb vuoto = una sola curva (nessuna banda M/S)
    std::vector<std::complex<double>> totalH, sideH;
    int selected = 0, dragging = -1, hovered = -1;
    juce::Point<float> dragStart; float dragStartHz = 0, dragStartDb = 0;
    juce::Rectangle<float> plot;
    // Scala dell'asse EQ (+-12 o +-24 dB, parametro display_range). Frequenze, RTA e DSP invariati.
    float eqRangeDb = 12.0f;
    juce::TextButton range12 { "12" }, range24 { "24" };
    bool gainDragged = false;
};
} // namespace spectra::ui
