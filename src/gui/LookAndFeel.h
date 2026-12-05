// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace spectra::ui
{
namespace colours
{
    inline const juce::Colour bgTop    { 0xff14121f };
    inline const juce::Colour bgBottom { 0xff07070c };
    inline const juce::Colour panel    { 0xff1a1826 };
    inline const juce::Colour grid     { 0xff262338 };
    inline const juce::Colour text     { 0xffe8e6f2 };
    inline const juce::Colour dim      { 0xff8a86a0 };
    inline const juce::Colour accent   { 0xffa855f7 }; // viola firma SinnerboyGG
    inline const juce::Colour accent2  { 0xffec4899 }; // magenta (gradiente firma)
    inline const juce::Colour main     { 0xff38bdf8 };
    inline const juce::Colour side     { 0xfff59e0b };
    inline const juce::Colour conflict { 0xffff3b4e };
    inline const juce::Colour curve    { 0xfff8f7ff };
    inline const juce::Colour sideCurve { 0xff34d399 }; // risposta del Side, sezione STEREO
    juce::Colour band (int index);
}

// Disegno condiviso "vetro lucido": pannelli con riflesso, bordo luminoso, ombra.
void drawGlassPanel (juce::Graphics&, juce::Rectangle<float>, float radius, juce::Colour tint = colours::panel);
// Logo: prisma + "SPECTRA" cromato + firma "by SinnerboyGG".
void drawLogo (juce::Graphics&, juce::Rectangle<float> area);
// Bordo destro della firma "by SinnerboyGG" disegnata da drawLogo nella stessa area.
float logoSignatureRight (juce::Rectangle<float> area);

class SpectraLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    SpectraLookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox& c) override { return juce::FontOptions (c.getHeight() < 22 ? 11.0f : 13.0f); }
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return juce::FontOptions (h < 22 ? 10.5f : 12.5f, juce::Font::bold); }
    void drawTickBox (juce::Graphics&, juce::Component&, float x, float y, float w, float h,
                      bool ticked, bool enabled, bool over, bool down) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
};
} // namespace spectra::ui
