// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#include "SpectrumView.h"
#include "LookAndFeel.h"

namespace spectra::ui
{
namespace
{
    constexpr float minHz = SpectrumAnalyzer::minHz, maxHz = SpectrumAnalyzer::maxHz;
    juce::String hzText (float f) { return f >= 1000.0f ? juce::String (f / 1000.0f, 2) + " kHz" : juce::String (juce::roundToInt (f)) + " Hz"; }
}

SpectrumView::SpectrumView (SpectraProcessor& p) : proc (p)
{
    setOpaque (false);
    for (auto* b : { &range12, &range24 })
    {
        b->setRadioGroupId (1);
        b->setClickingTogglesState (false);
        b->setTooltip ("Scala dB del display: +-12 dB (precisione) o +-24 dB (tutta l'escursione). "
                       "Non cambia l'EQ ne' l'RTA");
        addAndMakeVisible (b);
    }
    range12.setConnectedEdges (juce::Button::ConnectedOnRight);
    range24.setConnectedEdges (juce::Button::ConnectedOnLeft);
    range12.onClick = [this] { setDisplayRange (0); };
    range24.onClick = [this] { setDisplayRange (1); };
    syncDisplayRange();
    startTimerHz (30);
}

SpectrumView::~SpectrumView() { stopTimer(); }

void SpectrumView::resized()
{
    plot = getLocalBounds().toFloat().reduced (10.0f).withTrimmedRight (26.0f).withTrimmedBottom (14.0f);
    const auto seg = juce::Rectangle<int> ((int) plot.getRight() - 66, (int) plot.getY() + 6, 60, 18);
    range12.setBounds (seg.withWidth (30));
    range24.setBounds (seg.withTrimmedLeft (30));
    rebuildCurves();
}

float SpectrumView::xForHz (float hz) const { return plot.getX() + plot.getWidth() * std::log (hz / minHz) / std::log (maxHz / minHz); }
float SpectrumView::hzForX (float x) const  { return minHz * std::pow (maxHz / minHz, (x - plot.getX()) / plot.getWidth()); }
float SpectrumView::yForEqDb (float db) const { return juce::jmap (db, eqRangeDb, -eqRangeDb, plot.getY(), plot.getBottom()); }
float SpectrumView::eqDbForY (float y) const  { return juce::jmap (y, plot.getY(), plot.getBottom(), eqRangeDb, -eqRangeDb); }
float SpectrumView::yForRtaDb (float db) const
{
    return juce::jmap (juce::jlimit (rtaBottomDb, rtaTopDb, db), rtaTopDb, rtaBottomDb, plot.getY(), plot.getBottom());
}

juce::RangedAudioParameter* SpectrumView::param (int band, const char* what) const
{
    return proc.apvts.getParameter (ids::band (band, what));
}

void SpectrumView::setParam (int band, const char* what, float value)
{
    auto* p = param (band, what);
    p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 (value));
    p->endChangeGesture();
}

void SpectrumView::setDisplayRange (int index)
{
    auto* p = proc.apvts.getParameter (ids::displayRange);
    p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 ((float) index));
    p->endChangeGesture();
    syncDisplayRange();
    rebuildCurves();
    repaint();
}

void SpectrumView::syncDisplayRange()
{
    const int idx = juce::jlimit (0, 1, juce::roundToInt (proc.params.displayRange->load()));
    eqRangeDb = displayRangesDb[idx];
    range12.setToggleState (idx == 0, juce::dontSendNotification);
    range24.setToggleState (idx == 1, juce::dontSendNotification);
}

void SpectrumView::timerCallback()
{
    syncDisplayRange();
    analyzer.update ({ &proc.fifoPre, &proc.fifoPost, &proc.fifoSide }, proc.currentSampleRate.load(),
                     proc.params.rtaPost->load() > 0.5f, proc.params.sensitivity->load() / 100.0f,
                     proc.getSideStatus() == SpectraProcessor::SideStatus::active);
    params = proc.params.snapshot();
    for (int b = 0; b < numBands; ++b) dyn[(size_t) b] = proc.dynamicGainDb[(size_t) b].load();
    rebuildCurves();
    repaint();
}

void SpectrumView::rebuildCurves()
{
    const int w = std::max (1, (int) plot.getWidth());
    // Stesso sample rate dell'EQ (con oversampling: host * fattore): curva = cio' che si sente.
    const double sr = proc.eqSampleRate.load();
    const bool linearPhase = proc.linearPhaseActive.load();
    using Eq = dsp::Equalizer<numBands>;
    // Con bande Mid/Side: h = risposta del Mid (Stereo + Mid), hs = risposta del Side (Stereo + Side).
    // Ingresso mono: solo il Mid (le bande Side non hanno effetto).
    const bool ms = dsp::hasMidSideBands (params) && ! monoInput();
    std::vector<std::complex<double>>& h = totalH;
    std::vector<std::complex<double>>& hs = sideH;
    h.assign ((size_t) w, { 1.0, 0.0 });
    hs.assign (ms ? (size_t) w : 0, { 1.0, 0.0 });
    for (int b = 0; b < numBands; ++b)
    {
        const auto& bp = params.bands[(size_t) b];
        auto& v = bandDb[(size_t) b];
        auto& r = rangeDb[(size_t) b];
        v.assign ((size_t) w, 0.0f);
        r.clear();
        if (! bp.on) continue;
        const bool dynBand = bp.dynamic && dsp::typeUsesGain (bp.type);
        const bool inMid = dsp::bandInDomain (bp, dsp::ChannelMode::Mid);
        const bool inSide = ms && dsp::bandInDomain (bp, dsp::ChannelMode::Side);
        if (linearPhase)
        {
            // Linear Phase: fase zero, modulo del prototipo analogico (cio' che realizza il FIR).
            auto full = bp;
            full.gainDb += bp.dynRangeDb;
            full.dynamic = false;
            if (dynBand) r.assign ((size_t) w, 0.0f);
            for (int x = 0; x < w; ++x)
            {
                const double f = (double) hzForX (plot.getX() + (float) x);
                const double m = Eq::bandAnalogMagnitude (bp, f, sr, dyn[(size_t) b]);
                v[(size_t) x] = (float) (20.0 * std::log10 (std::max (m, 1e-9)));
                if (inMid) h[(size_t) x] *= m;
                if (inSide) hs[(size_t) x] *= m;
                if (dynBand) r[(size_t) x] = (float) (20.0 * std::log10 (std::max (Eq::bandAnalogMagnitude (full, f, sr), 1e-9)));
            }
            continue;
        }
        const auto d = dsp::designBand (bp.type, bp.freqHz, bp.q, bp.gainDb + (dynBand ? dyn[(size_t) b] : 0.0f), bp.slopeIndex, sr);
        const auto dr = dsp::designBand (bp.type, bp.freqHz, bp.q, bp.gainDb + bp.dynRangeDb, bp.slopeIndex, sr);
        if (dynBand) r.assign ((size_t) w, 0.0f);
        for (int x = 0; x < w; ++x)
        {
            const double om = 2.0 * dsp::pi * std::min ((double) hzForX (plot.getX() + (float) x), 0.4999 * sr) / sr;
            const auto hb = d.response (om);
            v[(size_t) x] = (float) (20.0 * std::log10 (std::max (std::abs (hb), 1e-9)));
            if (inMid) h[(size_t) x] *= hb;
            if (inSide) hs[(size_t) x] *= hb;
            if (dynBand) r[(size_t) x] = (float) (20.0 * std::log10 (std::max (dr.magnitude (om), 1e-9)));
        }
    }
    // Curva totale = uscita reale: Mix dry/wet con interazione di fase |(1-m) + m*H| + guadagno
    // (in Linear Phase H e' reale e positivo: |(1-m) + m*|H||, nessuna interazione di fase).
    totalDb.resize ((size_t) w);
    const double m = params.mixPercent * 0.01;
    for (int x = 0; x < w; ++x)
        totalDb[(size_t) x] = (float) (20.0 * std::log10 (std::max (dsp::Equalizer<numBands>::mixedMagnitude (h[(size_t) x], m), 1e-9))
                                       + params.outputGainDb);
    sideDb.resize (hs.size());
    for (size_t x = 0; x < hs.size(); ++x)
        sideDb[x] = (float) (20.0 * std::log10 (std::max (dsp::Equalizer<numBands>::mixedMagnitude (hs[x], m), 1e-9)) + params.outputGainDb);
}

void SpectrumView::paint (juce::Graphics& g)
{
    auto frame = getLocalBounds().toFloat().reduced (2.0f);
    drawGlassPanel (g, frame, 10.0f, juce::Colour (0xff0e0d16));
    {
        juce::Graphics::ScopedSaveState s (g);
        juce::Path clip; clip.addRoundedRectangle (frame.reduced (1.0f), 10.0f);
        g.reduceClipRegion (clip);
        drawGrid (g);
        drawSpectra (g);
        drawMonoMaker (g);
        drawCurves (g);
        drawNodes (g);
    }
    const int rb = dragging >= 0 ? dragging : hovered;
    if (rb >= 0) drawReadout (g, rb);
}

void SpectrumView::drawGrid (juce::Graphics& g)
{
    g.setFont (juce::FontOptions (10.5f));
    for (float f : { 20.f, 30.f, 40.f, 50.f, 60.f, 70.f, 80.f, 90.f, 100.f, 200.f, 300.f, 400.f, 500.f, 600.f, 700.f, 800.f, 900.f,
                     1000.f, 2000.f, 3000.f, 4000.f, 5000.f, 6000.f, 7000.f, 8000.f, 9000.f, 10000.f, 20000.f })
    {
        const float x = xForHz (f);
        const float mant = f / std::pow (10.0f, std::floor (std::log10 (f)));
        const bool major = std::abs (mant - 1.0f) < 0.01f || std::abs (mant - 2.0f) < 0.01f || std::abs (mant - 5.0f) < 0.01f;
        g.setColour (colours::grid.withAlpha (major ? 0.9f : 0.35f));
        g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
        if (major)
        {
            g.setColour (colours::dim.withAlpha (0.8f));
            const auto label = f >= 1000.f ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f);
            g.drawText (label, juce::Rectangle<float> (x - 20, plot.getBottom() + 1, 40, 12), juce::Justification::centred);
        }
    }
    // Griglia: ogni 3 dB a +-12, ogni 6 dB a +-24.
    const float step = eqRangeDb <= 12.0f ? 3.0f : 6.0f;
    for (float db = -eqRangeDb + step; db < eqRangeDb - 0.01f; db += step)
    {
        const float y = yForEqDb (db);
        const bool zero = std::abs (db) < 0.1f;
        g.setColour (zero ? colours::grid.brighter (0.5f) : colours::grid.withAlpha (0.7f));
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        g.setColour (colours::dim.withAlpha (0.8f));
        g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db), juce::Rectangle<float> (plot.getRight() + 3, y - 6, 24, 12),
                    juce::Justification::centredLeft);
    }
}

void SpectrumView::drawSpectra (juce::Graphics& g)
{
    const auto& r = analyzer.result();
    constexpr int N = SpectrumAnalyzer::numPoints;
    auto buildPath = [&] (const std::array<float, N>& a, bool closed)
    {
        juce::Path p;
        p.preallocateSpace (N * 3 + 12);
        p.startNewSubPath (xForHz (SpectrumAnalyzer::pointToHz (0)), closed ? plot.getBottom() : yForRtaDb (a[0]));
        for (int i = 0; i < N; ++i) p.lineTo (xForHz (SpectrumAnalyzer::pointToHz (i)), yForRtaDb (a[(size_t) i]));
        if (closed) { p.lineTo (plot.getRight(), plot.getBottom()); p.closeSubPath(); }
        return p;
    };
    auto verticalFill = [&] (juce::Colour c, float topAlpha)
    {
        return juce::ColourGradient (c.withAlpha (topAlpha), 0, plot.getY(), c.withAlpha (0.02f), 0, plot.getBottom(), false);
    };

    if (r.sideActive)
    {
        g.setGradientFill (verticalFill (colours::side, 0.22f));
        g.fillPath (buildPath (r.side, true));
        g.setColour (colours::side.withAlpha (0.75f));
        g.strokePath (buildPath (r.side, false), juce::PathStrokeType (1.1f));
    }

    g.setGradientFill (verticalFill (colours::main, 0.32f));
    g.fillPath (buildPath (r.main, true));
    g.setColour (colours::main.withAlpha (0.9f));
    g.strokePath (buildPath (r.main, false), juce::PathStrokeType (1.3f));

    // Conflitti: colonne rosse sfumate + linea luminosa sopra lo spettro.
    if (r.sideActive)
    {
        for (int i = 0; i < N - 1; ++i)
        {
            const float c = r.conflict[(size_t) i];
            if (c < 0.03f) continue;
            const float x0 = xForHz (SpectrumAnalyzer::pointToHz (i)), x1 = xForHz (SpectrumAnalyzer::pointToHz (i + 1));
            const float yTop = yForRtaDb (std::min (r.main[(size_t) i], r.side[(size_t) i]));
            g.setGradientFill (juce::ColourGradient (colours::conflict.withAlpha (0.6f * c), 0, yTop,
                                                     colours::conflict.withAlpha (0.05f * c), 0, plot.getBottom(), false));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x0, yTop, x1 + 0.5f, plot.getBottom()));
            const juce::Line<float> seg (x0, yForRtaDb (r.main[(size_t) i]), x1, yForRtaDb (r.main[(size_t) i + 1]));
            g.setColour (colours::conflict.withAlpha (0.35f * c));
            g.drawLine (seg, 6.0f);
            g.setColour (colours::conflict.withAlpha (std::min (1.0f, 1.4f * c)));
            g.drawLine (seg, 2.0f);
        }
    }
}

void SpectrumView::drawCurves (juce::Graphics& g)
{
    const int w = (int) totalDb.size();
    const float y0 = yForEqDb (0);
    auto curvePath = [&] (const std::vector<float>& v)
    {
        juce::Path p;
        p.preallocateSpace (w * 3 + 6);
        for (int x = 0; x < w; ++x)
        {
            const float y = juce::jlimit (plot.getY() - 2, plot.getBottom() + 2, yForEqDb (v[(size_t) x]));
            x == 0 ? p.startNewSubPath (plot.getX(), y) : p.lineTo (plot.getX() + (float) x, y);
        }
        return p;
    };

    // Area di ogni banda attiva, nel suo colore.
    for (int b = 0; b < numBands; ++b)
    {
        if (! params.bands[(size_t) b].on) continue;
        const auto c = colours::band (b);
        const bool sel = b == selected;
        // Banda Side su ingresso mono: nessun effetto, area appena accennata.
        const float k = monoInput() && params.bands[(size_t) b].channel == dsp::ChannelMode::Side ? 0.35f : 1.0f;
        auto p = curvePath (bandDb[(size_t) b]);
        juce::Path fill (p);
        fill.lineTo (plot.getRight(), y0); fill.lineTo (plot.getX(), y0); fill.closeSubPath();
        g.setColour (c.withAlpha ((sel ? 0.22f : 0.10f) * k));
        g.fillPath (fill);
        if (sel)
        {
            g.setColour (c.withAlpha (0.7f));
            g.strokePath (p, juce::PathStrokeType (1.2f));
        }
        // Escursione dinamica: area tratteggiata tra statico e massimo range.
        if (! rangeDb[(size_t) b].empty())
        {
            auto rp = curvePath (rangeDb[(size_t) b]);
            juce::Path dashed;
            const float dashes[] = { 4.0f, 4.0f };
            juce::PathStrokeType (1.2f).createDashedStroke (dashed, rp, dashes, 2);
            g.setColour (c.withAlpha (0.75f));
            g.fillPath (dashed);
        }
    }

    // Curva totale con alone (effetto "glow"). Con bande M/S e' la curva del Mid; quella del
    // Side e' sottile e tratteggiata, con legenda.
    const auto total = curvePath (totalDb);
    const bool bypassed = proc.params.bypass->load() > 0.5f;
    if (! sideDb.empty() && (int) sideDb.size() == w)
    {
        const auto sc = bypassed ? colours::dim : colours::sideCurve;
        juce::Path dashed;
        const float dashes[] = { 6.0f, 4.0f };
        juce::PathStrokeType (1.6f, juce::PathStrokeType::curved).createDashedStroke (dashed, curvePath (sideDb), dashes, 2);
        g.setColour (sc.withAlpha (0.95f));
        g.fillPath (dashed);

        // Legenda MID / SIDE (in alto a sinistra).
        auto lg = juce::Rectangle<float> (plot.getX() + 10.0f, plot.getY() + 8.0f, 128.0f, 20.0f);
        drawGlassPanel (g, lg, 6.0f, juce::Colour (0xff1c1a28));
        g.setFont (juce::FontOptions (10.5f, juce::Font::bold).withKerningFactor (0.08f));
        auto a = lg.reduced (8.0f, 0.0f);
        auto midA = a.removeFromLeft (a.getWidth() * 0.45f), sideA = a;
        g.setColour (bypassed ? colours::dim : colours::curve);
        g.fillRect (juce::Rectangle<float> (midA.getX(), midA.getCentreY() - 1.0f, 14.0f, 2.0f));
        g.drawText ("MID", midA.withTrimmedLeft (18.0f), juce::Justification::centredLeft);
        g.setColour (sc);
        for (int d = 0; d < 2; ++d) g.fillRect (juce::Rectangle<float> (sideA.getX() + d * 8.0f, sideA.getCentreY() - 1.0f, 5.0f, 2.0f));
        g.drawText ("SIDE", sideA.withTrimmedLeft (18.0f), juce::Justification::centredLeft);
    }
    const auto cc = bypassed ? colours::dim : colours::curve;
    g.setColour (cc.withAlpha (0.08f)); g.strokePath (total, juce::PathStrokeType (9.0f, juce::PathStrokeType::curved));
    g.setColour (cc.withAlpha (0.18f)); g.strokePath (total, juce::PathStrokeType (4.5f, juce::PathStrokeType::curved));
    g.setColour (cc);                   g.strokePath (total, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved));
}

// Mono Maker: linea verticale alla frequenza di taglio e zona mono (sotto) ombreggiata.
void SpectrumView::drawMonoMaker (juce::Graphics& g)
{
    const float f = proc.params.monoFreq->load();
    if (! dsp::monoMakerOn (f) || monoInput()) return;
    const float x = xForHz (f);
    const auto zone = juce::Rectangle<float>::leftTopRightBottom (plot.getX(), plot.getY(), x, plot.getBottom());
    g.setGradientFill (juce::ColourGradient (colours::sideCurve.withAlpha (0.0f), plot.getX(), 0,
                                             colours::sideCurve.withAlpha (0.10f), x, 0, false));
    g.fillRect (zone);
    g.setColour (colours::sideCurve.withAlpha (0.7f));
    g.drawLine (x, plot.getY(), x, plot.getBottom(), 1.2f);
    g.setFont (juce::FontOptions (10.0f, juce::Font::bold).withKerningFactor (0.12f));
    g.drawText ("MONO", juce::Rectangle<float> (x - 46.0f, plot.getBottom() - 18.0f, 42.0f, 14.0f), juce::Justification::centredRight);
}

juce::Point<float> SpectrumView::nodePosition (int b) const
{
    const auto& band = params.bands[(size_t) b];
    // Oltre la scala il nodo resta appoggiato al bordo (la curva viene tagliata).
    const float g = dsp::typeUsesGain (band.type) ? juce::jlimit (-eqRangeDb, eqRangeDb, band.gainDb) : 0.0f;
    return { xForHz (band.freqHz), yForEqDb (g) };
}

void SpectrumView::drawNodes (juce::Graphics& g)
{
    for (int b = 0; b < numBands; ++b)
    {
        const auto& bp = params.bands[(size_t) b];
        if (! bp.on) continue;
        const auto pos = nodePosition (b);
        const auto c = colours::band (b);
        const bool sel = b == selected, hot = b == hovered || b == dragging;
        const float r = sel ? 9.0f : 7.5f;
        // Banda Side su ingresso mono: inattiva, nodo attenuato.
        const bool inactive = monoInput() && bp.channel == dsp::ChannelMode::Side;
        if (inactive) g.beginTransparencyLayer (0.4f);

        // Posizione dinamica attuale (pallino piu' piccolo collegato al nodo).
        if (bp.dynamic && dsp::typeUsesGain (bp.type) && std::abs (dyn[(size_t) b]) > 0.05f)
        {
            const juce::Point<float> dp (pos.x, yForEqDb (juce::jlimit (-eqRangeDb, eqRangeDb, bp.gainDb + dyn[(size_t) b])));
            g.setColour (c.withAlpha (0.6f));
            g.drawLine ({ pos, dp }, 1.5f);
            g.fillEllipse (juce::Rectangle<float> (7, 7).withCentre (dp));
        }

        // Alone + sfera lucida.
        g.setColour (c.withAlpha (hot ? 0.35f : (sel ? 0.25f : 0.12f)));
        g.fillEllipse (juce::Rectangle<float> (r * 3.2f, r * 3.2f).withCentre (pos));
        const auto body = juce::Rectangle<float> (r * 2, r * 2).withCentre (pos);
        g.setGradientFill (juce::ColourGradient (c.brighter (0.45f), pos.x - r * 0.4f, pos.y - r * 0.6f, c.darker (0.55f), pos.x + r * 0.5f, pos.y + r, true));
        g.fillEllipse (body);
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.fillEllipse (juce::Rectangle<float> (r * 0.9f, r * 0.55f).withCentre ({ pos.x - r * 0.15f, pos.y - r * 0.45f }));
        g.setColour (sel ? juce::Colours::white : juce::Colours::white.withAlpha (0.35f));
        g.drawEllipse (body, sel ? 1.6f : 1.0f);
        g.setColour (juce::Colours::black.withAlpha (0.75f));
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        g.drawText (juce::String (b + 1), body.translated (0, 0.5f), juce::Justification::centred);

        // Badge "SC": il detector dinamico di questa banda legge il sidechain.
        if (bp.sidechain && bp.dynamic && dsp::typeUsesGain (bp.type))
        {
            const auto badge = juce::Rectangle<float> (18.0f, 11.0f).withCentre ({ pos.x + r + 6.0f, pos.y - r - 2.0f });
            g.setColour (colours::side.withAlpha (0.95f));
            g.fillRoundedRectangle (badge, 3.0f);
            g.setColour (juce::Colours::black.withAlpha (0.85f));
            g.setFont (juce::FontOptions (8.5f, juce::Font::bold));
            g.drawText ("SC", badge, juce::Justification::centred);
        }

        // Lettera del canale: "M" (Mid) o "S" (Side); nulla per Stereo.
        if (bp.channel != dsp::ChannelMode::Stereo)
        {
            const bool mid = bp.channel == dsp::ChannelMode::Mid;
            const auto badge = juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ pos.x + r + 3.0f, pos.y + r + 1.0f });
            g.setColour ((mid ? colours::curve : colours::sideCurve).withAlpha (0.95f));
            g.fillEllipse (badge);
            g.setColour (juce::Colours::black.withAlpha (0.85f));
            g.setFont (juce::FontOptions (8.5f, juce::Font::bold));
            g.drawText (mid ? "M" : "S", badge.translated (0, 0.5f), juce::Justification::centred);
        }
        if (inactive) g.endTransparencyLayer();
    }
}

void SpectrumView::drawReadout (juce::Graphics& g, int b)
{
    const auto& bp = params.bands[(size_t) b];
    if (! bp.on) return;
    juce::String txt = filterTypeNames()[(int) bp.type] + "  " + hzText (bp.freqHz);
    if (dsp::typeUsesGain (bp.type)) txt << "  " << (bp.gainDb > 0 ? "+" : "") << juce::String (bp.gainDb, 1) << " dB";
    else if (bp.type != dsp::FilterType::Notch) txt << "  " << slopeNames()[bp.slopeIndex];
    txt << "  Q " << juce::String (bp.q, 2);
    if (bp.channel == dsp::ChannelMode::Mid) txt << "  MID";
    else if (bp.channel == dsp::ChannelMode::Side) txt << (monoInput() ? "  SIDE (mono: inattiva)" : "  SIDE");
    if (bp.dynamic && dsp::typeUsesGain (bp.type))
        txt << (bp.sidechain ? "  DYN SC " : "  DYN ") << juce::String (dyn[(size_t) b], 1);

    const juce::Font font (juce::FontOptions (12.0f, juce::Font::bold));
    const float w = (float) juce::GlyphArrangement::getStringWidthInt (font, txt) + 20.0f;
    const auto pos = nodePosition (b);
    auto box = juce::Rectangle<float> (w, 24).withCentre ({ pos.x, pos.y - 30 });
    if (box.getY() < plot.getY()) box.setY (pos.y + 18);
    box = box.constrainedWithin (getLocalBounds().toFloat().reduced (4));
    drawGlassPanel (g, box, 8.0f, juce::Colour (0xff22202f));
    g.setColour (colours::band (b));
    g.fillEllipse (box.getX() + 7, box.getCentreY() - 3, 6, 6);
    g.setColour (colours::text);
    g.setFont (font);
    g.drawText (txt, box.withTrimmedLeft (10), juce::Justification::centred);
}

int SpectrumView::hitTestNode (juce::Point<float> pt) const
{
    int best = -1;
    float bestDist = 14.0f;
    for (int b = 0; b < numBands; ++b)
    {
        if (! params.bands[(size_t) b].on) continue;
        const float d = nodePosition (b).getDistanceFrom (pt);
        if (d < bestDist) { bestDist = d; best = b; }
    }
    return best;
}

void SpectrumView::mouseMove (const juce::MouseEvent& e)
{
    hovered = hitTestNode (e.position);
    setMouseCursor (hovered >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::CrosshairCursor);
}

void SpectrumView::mouseDown (const juce::MouseEvent& e)
{
    const int hit = hitTestNode (e.position);
    if (hit < 0) return;
    selected = hit;
    if (onBandSelected) onBandSelected (selected);
    if (e.mods.isPopupMenu()) { showBandMenu (hit); return; }

    dragging = hit;
    dragStart = e.position;
    dragStartHz = params.bands[(size_t) hit].freqHz;
    dragStartDb = params.bands[(size_t) hit].gainDb;
    gainDragged = false;
    // Gesture: indispensabili perche' le DAW registrino correttamente l'automazione.
    param (dragging, "freq")->beginChangeGesture();
    param (dragging, "gain")->beginChangeGesture();
}

void SpectrumView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0) return;
    const float fine = e.mods.isShiftDown() ? 0.15f : 1.0f; // Shift: regolazione fine
    const auto d = (e.position - dragStart) * fine;
    auto set = [] (juce::RangedAudioParameter* p, float v) { p->setValueNotifyingHost (p->convertTo0to1 (v)); };
    set (param (dragging, "freq"), juce::jlimit (minHz, maxHz, hzForX (xForHz (dragStartHz) + d.x)));
    // Il guadagno segue il nodo (che sta entro la scala): si tocca solo dopo un movimento
    // verticale, cosi' una banda oltre la scala non cambia trascinandola in orizzontale.
    gainDragged = gainDragged || std::abs (e.position.y - dragStart.y) > 1.0f;
    if (gainDragged && dsp::typeUsesGain (params.bands[(size_t) dragging].type))
    {
        const float startY = yForEqDb (juce::jlimit (-eqRangeDb, eqRangeDb, dragStartDb));
        set (param (dragging, "gain"), juce::jlimit (-eqRangeDb, eqRangeDb, eqDbForY (startY + d.y)));
    }
}

void SpectrumView::mouseUp (const juce::MouseEvent&)
{
    if (dragging < 0) return;
    param (dragging, "freq")->endChangeGesture();
    param (dragging, "gain")->endChangeGesture();
    dragging = -1;
}

void SpectrumView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int hit = hitTestNode (e.position);
    if (hit >= 0) { setParam (hit, "gain", 0.0f); return; } // doppio click sul nodo: gain a 0 dB
    if (! plot.contains (e.position)) return;

    // Crea una nuova banda sulla prima libera.
    for (int b = 0; b < numBands; ++b)
    {
        if (params.bands[(size_t) b].on) continue;
        const float f = hzForX (e.position.x);
        const int type = f < 30.0f ? (int) dsp::FilterType::LowCut : f > 17000.0f ? (int) dsp::FilterType::HighCut : (int) dsp::FilterType::Bell;
        setParam (b, "type", (float) type);
        setParam (b, "freq", f);
        setParam (b, "gain", type == 0 ? juce::jlimit (-eqRangeDb, eqRangeDb, eqDbForY (e.position.y)) : 0.0f);
        setParam (b, "q", type == 0 ? 1.0f : 0.707f);
        setParam (b, "dyn", 0.0f);
        setParam (b, "on", 1.0f);
        selected = b;
        if (onBandSelected) onBandSelected (b);
        return;
    }
}

void SpectrumView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int hit = hitTestNode (e.position);
    const int b = hit >= 0 ? hit : selected;
    if (! params.bands[(size_t) b].on) return;
    auto* q = param (b, "q");
    const float newQ = juce::jlimit (0.1f, 18.0f, q->convertFrom0to1 (q->getValue()) * std::pow (1.25f, w.deltaY * 4.0f));
    setParam (b, "q", newQ);
}

void SpectrumView::showBandMenu (int b)
{
    juce::PopupMenu m, types, slopes, channels;
    const auto& bp = params.bands[(size_t) b];
    for (int t = 0; t < dsp::numFilterTypes; ++t) types.addItem (100 + t, filterTypeNames()[t], true, (int) bp.type == t);
    for (int s = 0; s < dsp::numSlopes; ++s) slopes.addItem (200 + s, slopeNames()[s], true, bp.slopeIndex == s);
    m.addSectionHeader ("Banda " + juce::String (b + 1));
    m.addSubMenu ("Tipo", types);
    m.addSubMenu ("Pendenza", slopes, bp.type == dsp::FilterType::LowCut || bp.type == dsp::FilterType::HighCut);
    for (int c = 0; c < 3; ++c) channels.addItem (500 + c, channelModeNames()[c], true, (int) bp.channel == c);
    m.addSubMenu ("Canale", channels);
    m.addItem (300, "EQ dinamico", dsp::typeUsesGain (bp.type), bp.dynamic);
    m.addSeparator();
    m.addItem (400, "Elimina banda");
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
        [this, b] (int r)
        {
            if (r >= 100 && r < 100 + dsp::numFilterTypes) setParam (b, "type", (float) (r - 100));
            else if (r >= 200 && r < 200 + dsp::numSlopes) setParam (b, "slope", (float) (r - 200));
            else if (r == 300) setParam (b, "dyn", params.bands[(size_t) b].dynamic ? 0.0f : 1.0f);
            else if (r == 400) setParam (b, "on", 0.0f);
            else if (r >= 500 && r < 503) setParam (b, "ch", (float) (r - 500));
        });
}
} // namespace spectra::ui
