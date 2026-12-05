// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#include "LookAndFeel.h"

namespace spectra::ui
{
juce::Colour colours::band (int i)
{
    // 12 tinte distribuite sulla ruota cromatica, sature e luminose.
    return juce::Colour::fromHSV (std::fmod (0.92f + 0.083f * (float) i, 1.0f), 0.62f, 1.0f, 1.0f);
}

void drawGlassPanel (juce::Graphics& g, juce::Rectangle<float> r, float radius, juce::Colour tint)
{
    // Ombra morbida
    juce::DropShadow (juce::Colours::black.withAlpha (0.55f), 18, { 0, 6 }).drawForRectangle (g, r.toNearestInt());
    // Corpo con gradiente verticale
    g.setGradientFill (juce::ColourGradient (tint.brighter (0.10f), r.getX(), r.getY(), tint.darker (0.35f), r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle (r, radius);
    // Riflesso lucido nella meta' superiore
    auto gloss = r.reduced (1.0f).withHeight (r.getHeight() * 0.45f);
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.07f), gloss.getX(), gloss.getY(),
                                             juce::Colours::white.withAlpha (0.0f), gloss.getX(), gloss.getBottom(), false));
    g.fillRoundedRectangle (gloss, radius);
    // Bordo: luce in alto, scuro in basso
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.16f), r.getX(), r.getY(),
                                             juce::Colours::white.withAlpha (0.02f), r.getX(), r.getBottom(), false));
    g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
}

namespace
{
juce::Font logoTitleFont (float h) { return juce::Font (juce::FontOptions (h * 0.62f, juce::Font::bold)).withExtraKerningFactor (0.18f); }
juce::Font logoSignatureFont (float h) { return juce::Font (juce::FontOptions (h * 0.30f, juce::Font::italic)).withExtraKerningFactor (0.04f); }
}

float logoSignatureRight (juce::Rectangle<float> area)
{
    const float h = area.getHeight();
    const float titleX = area.getX() + h * 1.25f + h * 0.3f;
    juce::GlyphArrangement ga;
    ga.addLineOfText (logoTitleFont (h), "SPECTRA", titleX, 0.0f);
    juce::Path title; ga.createPath (title);
    juce::GlyphArrangement sig;
    sig.addLineOfText (logoSignatureFont (h), "by SinnerboyGG", title.getBounds().getRight() + h * 0.25f, 0.0f);
    juce::Path sp; sig.createPath (sp);
    return sp.getBounds().getRight();
}

void drawLogo (juce::Graphics& g, juce::Rectangle<float> area)
{
    // Prisma: raggio bianco in ingresso, spettro in uscita.
    const float h = area.getHeight();
    auto icon = area.removeFromLeft (h * 1.25f).reduced (h * 0.12f);
    const juce::Point<float> top (icon.getCentreX(), icon.getY()), bl (icon.getX(), icon.getBottom()), br (icon.getRight(), icon.getBottom());
    for (int i = 0; i < 6; ++i)
    {
        const float t = (float) i / 5.0f;
        g.setColour (juce::Colour::fromHSV (0.0f + 0.75f * t, 0.85f, 1.0f, 0.85f));
        g.drawLine ({ { icon.getX() + icon.getWidth() * 0.62f, icon.getY() + icon.getHeight() * 0.55f },
                      { icon.getRight() + h * 0.12f, icon.getY() + icon.getHeight() * (0.42f + 0.11f * t) } }, 1.6f);
    }
    g.setColour (juce::Colours::white.withAlpha (0.9f));
    g.drawLine ({ { icon.getX() - h * 0.1f, icon.getY() + icon.getHeight() * 0.72f },
                  { icon.getX() + icon.getWidth() * 0.38f, icon.getY() + icon.getHeight() * 0.55f } }, 1.6f);
    juce::Path tri; tri.addTriangle (top, br, bl);
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.35f), top.x, top.y, colours::accent.withAlpha (0.15f), bl.x, bl.y, false));
    g.fillPath (tri);
    g.setColour (juce::Colours::white.withAlpha (0.85f));
    g.strokePath (tri, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));

    area.removeFromLeft (h * 0.3f);

    // "SPECTRA" cromato (testo convertito in path e riempito con gradiente metallico).
    juce::GlyphArrangement ga;
    const auto titleFont = logoTitleFont (h);
    ga.addLineOfText (titleFont, "SPECTRA", area.getX(), area.getY() + h * 0.68f);
    juce::Path title; ga.createPath (title);
    const auto tb = title.getBounds();
    juce::ColourGradient chrome (juce::Colour (0xffffffff), 0, tb.getY(), juce::Colour (0xff8f8aa8), 0, tb.getBottom(), false);
    chrome.addColour (0.48, juce::Colour (0xffd9d6ea));
    chrome.addColour (0.52, juce::Colour (0xff9c97b8));
    g.setColour (colours::accent.withAlpha (0.25f));
    g.fillPath (title, juce::AffineTransform::translation (0, 1.5f));
    g.setGradientFill (chrome);
    g.fillPath (title);

    // Firma
    juce::GlyphArrangement sig;
    sig.addLineOfText (logoSignatureFont (h), "by SinnerboyGG", tb.getRight() + h * 0.25f, area.getY() + h * 0.68f);
    juce::Path sp; sig.createPath (sp);
    const auto sb = sp.getBounds();
    g.setGradientFill (juce::ColourGradient (colours::accent, sb.getX(), 0, colours::accent2, sb.getRight(), 0, false));
    g.fillPath (sp);
}

SpectraLookAndFeel::SpectraLookAndFeel()
{
    using namespace colours;
    setColour (juce::ResizableWindow::backgroundColourId, bgBottom);
    setColour (juce::Label::textColourId, text);
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::rotarySliderFillColourId, accent);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::arrowColourId, dim);
    setColour (juce::PopupMenu::backgroundColourId, panel.darker (0.2f));
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.45f));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::TextButton::buttonColourId, panel);
    setColour (juce::TextButton::buttonOnColourId, accent);
    setColour (juce::TextButton::textColourOffId, dim);
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    setColour (juce::TooltipWindow::backgroundColourId, panel);
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::ToggleButton::textColourId, text);
}

void SpectraLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                           float a0, float a1, juce::Slider& s)
{
    const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (3.0f);
    const float radius = std::min (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto c = bounds.getCentre();
    const float angle = a0 + pos * (a1 - a0);
    const auto fill = s.isEnabled() ? s.findColour (juce::Slider::rotarySliderFillColourId) : colours::dim.withAlpha (0.5f);
    const float arcR = radius - 2.0f, bodyR = radius * 0.68f;

    // Traccia + arco del valore con alone
    juce::Path track, value;
    track.addCentredArc (c.x, c.y, arcR, arcR, 0, a0, a1, true);
    // Parametri bipolari (gain, range): l'arco parte dal centro.
    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float from = bipolar ? (a0 + a1) * 0.5f : a0;
    value.addCentredArc (c.x, c.y, arcR, arcR, 0, std::min (from, angle), std::max (from, angle), true);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.strokePath (track, juce::PathStrokeType (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (fill.withAlpha (0.25f));
    g.strokePath (value, juce::PathStrokeType (7.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (fill);
    g.strokePath (value, juce::PathStrokeType (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Corpo metallico lucido
    const auto body = juce::Rectangle<float> (bodyR * 2, bodyR * 2).withCentre (c);
    juce::DropShadow (juce::Colours::black.withAlpha (0.7f), 8, { 0, 3 }).drawForPath (g, [&] { juce::Path p; p.addEllipse (body); return p; }());
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff4a4660), c.x, body.getY(), juce::Colour (0xff15131e), c.x, body.getBottom(), false));
    g.fillEllipse (body);
    juce::ColourGradient spec (juce::Colours::white.withAlpha (0.28f), c.x - bodyR * 0.35f, c.y - bodyR * 0.55f,
                               juce::Colours::white.withAlpha (0.0f), c.x, c.y + bodyR * 0.2f, true);
    g.setGradientFill (spec);
    g.fillEllipse (body.reduced (1.5f));
    g.setColour (juce::Colours::white.withAlpha (0.18f));
    g.drawEllipse (body.reduced (0.5f), 1.0f);

    // Indicatore
    g.setColour (s.isEnabled() ? juce::Colours::white : colours::dim);
    g.drawLine ({ c.getPointOnCircumference (bodyR * 0.25f, angle), c.getPointOnCircumference (bodyR * 0.82f, angle) }, 2.2f);
}

void SpectraLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool over, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const float rad = r.getHeight() * 0.5f;
    const bool on = b.getToggleState();
    auto c = on ? b.findColour (juce::TextButton::buttonOnColourId) : base;
    if (over) c = c.brighter (0.12f);
    if (down) c = c.darker (0.15f);

    if (on)
    {
        g.setColour (c.withAlpha (0.35f));
        g.fillRoundedRectangle (r.expanded (1.5f), rad + 1.5f); // alone
    }
    g.setGradientFill (juce::ColourGradient (c.brighter (0.25f), 0, r.getY(), c.darker (0.35f), 0, r.getBottom(), false));
    g.fillRoundedRectangle (r, rad);
    auto gloss = r.reduced (2.0f).withHeight (r.getHeight() * 0.45f);
    g.setColour (juce::Colours::white.withAlpha (on ? 0.22f : 0.08f));
    g.fillRoundedRectangle (gloss, gloss.getHeight() * 0.5f);
    g.setColour (juce::Colours::white.withAlpha (on ? 0.35f : 0.12f));
    g.drawRoundedRectangle (r, rad, 1.0f);
}

void SpectraLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                  .withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.4f));
    g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred);
}

void SpectraLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (1.0f);
    g.setGradientFill (juce::ColourGradient (colours::panel.brighter (0.15f), 0, 0, colours::panel.darker (0.3f), 0, (float) h, false));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (juce::Colours::white.withAlpha (box.isEnabled() ? 0.14f : 0.05f));
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
    juce::Path arrow;
    const float ax = (float) w - 14.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 4, ay - 2, ax + 4, ay - 2, ax, ay + 3);
    g.setColour (colours::dim);
    g.fillPath (arrow);
}

void SpectraLookAndFeel::drawTickBox (juce::Graphics& g, juce::Component& c, float x, float y, float w, float h,
                                      bool ticked, bool enabled, bool over, bool down)
{
    juce::ignoreUnused (c);
    const auto r = juce::Rectangle<float> (x, y, w, h).reduced (1.0f);
    const float rad = 4.0f;
    auto base = ticked ? colours::accent : colours::panel;
    if (over) base = base.brighter (0.12f);
    if (down) base = base.darker (0.15f);
    if (ticked)
    {
        g.setColour (colours::accent.withAlpha (0.35f));
        g.fillRoundedRectangle (r.expanded (1.5f), rad + 1.5f); // alone
    }
    g.setGradientFill (juce::ColourGradient (base.brighter (0.25f), 0, r.getY(), base.darker (0.35f), 0, r.getBottom(), false));
    g.fillRoundedRectangle (r, rad);
    g.setColour (juce::Colours::white.withAlpha (ticked ? 0.4f : 0.18f));
    g.drawRoundedRectangle (r, rad, 1.0f);
    if (ticked)
    {
        juce::Path tick;
        const auto t = r.reduced (r.getWidth() * 0.24f);
        tick.startNewSubPath (t.getX(), t.getCentreY());
        tick.lineTo (t.getX() + t.getWidth() * 0.38f, t.getBottom());
        tick.lineTo (t.getRight(), t.getY());
        g.setColour (juce::Colours::white.withAlpha (enabled ? 1.0f : 0.5f));
        g.strokePath (tick, juce::PathStrokeType (1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

juce::Label* SpectraLookAndFeel::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (juce::FontOptions (12.0f));
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    l->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    return l;
}
} // namespace spectra::ui
