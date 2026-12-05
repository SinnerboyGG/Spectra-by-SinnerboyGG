// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#include "PluginEditor.h"
#include "Version.h"

namespace spectra
{
using namespace ui;

void SpectraEditor::setupKnob (Knob& k, const juce::String& name, bool textBox)
{
    k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    k.slider.setTextBoxStyle (textBox ? juce::Slider::TextBoxBelow : juce::Slider::NoTextBox, false, 76, 16);
    k.slider.setPopupDisplayEnabled (! textBox, true, this);
    k.label.setText (name.toUpperCase(), juce::dontSendNotification);
    k.label.setJustificationType (juce::Justification::centred);
    k.label.setFont (juce::FontOptions (10.5f, juce::Font::bold).withKerningFactor (0.08f));
    k.label.setColour (juce::Label::textColourId, colours::dim);
    addAndMakeVisible (k.slider);
    addAndMakeVisible (k.label);
}

SpectraEditor::SpectraEditor (SpectraProcessor& p)
    : AudioProcessorEditor (p), proc (p), spectrum (p)
{
    setLookAndFeel (&lnf);
    addAndMakeVisible (spectrum);
    spectrum.onBandSelected = [this] (int b) { selectBand (b); };

    // --- Header ---
    for (auto* b : { &preButton, &postButton })
    {
        b->setRadioGroupId (2);
        b->setClickingTogglesState (false);
        addAndMakeVisible (b);
    }
    preButton.setTooltip ("RTA sul segnale in ingresso (prima dell'EQ)");
    postButton.setTooltip ("RTA dopo l'EQ: tagliando, il rosso dei conflitti cala in tempo reale");
    preButton.onClick  = [this] { setRtaPost (false); };
    postButton.onClick = [this] { setRtaPost (true); };

    bypassButton.setClickingTogglesState (true);
    bypassButton.setColour (juce::TextButton::buttonOnColourId, colours::conflict.darker (0.2f));
    addAndMakeVisible (bypassButton);
    bypassAtt = std::make_unique<ButtonAtt> (p.apvts, ids::bypass, bypassButton);

    setupKnob (sens, "Sensitivity", false);
    setupKnob (mix, "Mix", false);
    setupKnob (out, "Output", false);
    mix.slider.setTooltip ("Mix dry/wet. Il display mostra la curva reale del mix (con l'interazione di fase)");
    mix.att = std::make_unique<SliderAtt> (p.apvts, ids::mix, mix.slider);

    // Modalita' di elaborazione
    for (auto* b : { &zeroLatButton, &linPhaseButton })
    {
        b->setRadioGroupId (3);
        b->setClickingTogglesState (false);
        addAndMakeVisible (b);
    }
    zeroLatButton.setTooltip ("Zero Latency: fase minima, nessuna latenza (con oversampling: latenza minima dichiarata)");
    linPhaseButton.setTooltip ("Linear Phase: nessuna rotazione di fase, risposta identica all'analogico fino a Nyquist. "
                               "Latenza dichiarata alla DAW (compensata automaticamente)");
    auto setPhaseMode = [this] (PhaseMode m)
    {
        auto* prm = proc.apvts.getParameter (ids::phaseMode);
        prm->beginChangeGesture(); prm->setValueNotifyingHost (prm->convertTo0to1 ((float) m)); prm->endChangeGesture();
    };
    zeroLatButton.onClick  = [setPhaseMode] { setPhaseMode (PhaseMode::zeroLatency); };
    linPhaseButton.onClick = [setPhaseMode] { setPhaseMode (PhaseMode::linearPhase); };
    juce::StringArray osItems, qItems;
    for (auto& n : oversamplingNames()) osItems.add ("OS " + n);
    for (auto& n : lpQualityNames()) qItems.add ("LP " + n);
    oversamplingBox.addItemList (osItems, 1);
    qualityBox.addItemList (qItems, 1);
    oversamplingBox.setTooltip ("Oversampling (solo Zero Latency): risposta fedele all'analogico fino a 20 kHz, "
                                "filtri FIR a fase lineare. Aggiunge una piccola latenza, compensata dalla DAW");
    qualityBox.setTooltip ("Qualita' Linear Phase: piu' alta = kernel piu' lungo, maggiore risoluzione alle basse "
                           "frequenze e piu' latenza (Low ~27 ms, Medium ~48 ms, High ~91 ms, Max ~176 ms)");
    addAndMakeVisible (oversamplingBox);
    addAndMakeVisible (qualityBox);
    oversamplingAtt = std::make_unique<ComboAtt> (p.apvts, ids::oversampling, oversamplingBox);
    qualityAtt = std::make_unique<ComboAtt> (p.apvts, ids::lpQuality, qualityBox);
    sens.slider.setColour (juce::Slider::rotarySliderFillColourId, colours::conflict);
    sens.slider.setTooltip ("Sensibilita' del rilevamento conflitti");
    sens.att = std::make_unique<SliderAtt> (p.apvts, ids::sensitivity, sens.slider);

    // Sezione STEREO: lavora solo sul Side, la somma mono resta identica.
    setupKnob (monoKnob, "Mono", false);
    setupKnob (widthKnob, "Width", false);
    monoKnob.slider.setTooltip ("Mono Maker: rende mono tutto cio' che sta sotto la frequenza scelta (passa-alto "
                                "24 dB/ott sul solo Side; in Linear Phase a fase lineare). Al minimo: Off");
    widthKnob.slider.setTooltip ("Stereo Width: 0 % = mono, 100 % = invariato, 200 % = Side raddoppiato. "
                                 "Solo il Side cambia: compatibilita' mono perfetta, nessun ritardo o decorrelatore");
    monoKnob.slider.setColour (juce::Slider::rotarySliderFillColourId, colours::sideCurve);
    widthKnob.slider.setColour (juce::Slider::rotarySliderFillColourId, colours::sideCurve);
    widthKnob.slider.setDoubleClickReturnValue (true, 100.0);
    monoKnob.slider.setDoubleClickReturnValue (true, 0.0);
    monoKnob.att = std::make_unique<SliderAtt> (p.apvts, ids::monoFreq, monoKnob.slider);
    widthKnob.att = std::make_unique<SliderAtt> (p.apvts, ids::stereoWidth, widthKnob.slider);
    out.att  = std::make_unique<SliderAtt> (p.apvts, ids::outGain, out.slider);

    sideLabel.setFont (juce::FontOptions (11.5f));
    addAndMakeVisible (sideLabel);

    // --- Pannello banda ---
    for (int i = 0; i < numBands; ++i)
    {
        auto& c = chips[(size_t) i];
        c.setButtonText (juce::String (i + 1));
        c.setRadioGroupId (1);
        c.setColour (juce::TextButton::buttonOnColourId, colours::band (i).darker (0.15f));
        c.onClick = [this, i] { selectBand (i); };
        addAndMakeVisible (c);
    }
    bandOn.setClickingTogglesState (true);
    dynOn.setClickingTogglesState (true);
    dynOn.setTooltip ("EQ dinamico: il guadagno si muove verso Range quando il segnale della banda supera la soglia");
    bandType.addItemList (filterTypeNames(), 1);
    bandSlope.addItemList (slopeNames(), 1);
    for (juce::Component* c : { (juce::Component*) &bandOn, (juce::Component*) &dynOn, (juce::Component*) &bandType, (juce::Component*) &bandSlope })
        addAndMakeVisible (c);

    // Sorgente del detector: INT (segnale del canale) | SC (bus sidechain, stessa banda).
    for (auto* b : { &srcInt, &srcSc })
    {
        b->setRadioGroupId (4);
        b->setClickingTogglesState (false);
        addAndMakeVisible (b);
    }
    srcInt.setConnectedEdges (juce::Button::ConnectedOnRight);
    srcSc.setConnectedEdges (juce::Button::ConnectedOnLeft);
    srcInt.setTooltip ("Detector interno: la dinamica reagisce al segnale del canale, nella banda");
    srcSc.setTooltip ("Detector sul sidechain: la dinamica reagisce al segnale del bus sidechain, filtrato sulla "
                      "stessa banda (es. il basso si abbassa tra 50 e 90 Hz quando suona la cassa). "
                      "Il sidechain non finisce mai nell'uscita");
    // Canale della banda: Stereo | Mid | Side.
    for (auto* b : { &chSt, &chMid, &chSide })
    {
        b->setRadioGroupId (5);
        b->setClickingTogglesState (false);
        addAndMakeVisible (b);
    }
    chSt.setConnectedEdges (juce::Button::ConnectedOnRight);
    chMid.setConnectedEdges (juce::Button::ConnectedOnRight | juce::Button::ConnectedOnLeft);
    chSide.setConnectedEdges (juce::Button::ConnectedOnLeft);
    chSt.setTooltip ("Stereo: la banda lavora su L e R");
    chMid.setTooltip ("Mid: la banda lavora solo sul centro (L+R)/2. Il detector interno ascolta il Mid");
    chSide.setTooltip ("Side: la banda lavora solo sui lati (L-R)/2. Il detector interno ascolta il Side. "
                       "Su ingresso mono non ha effetto");
    chSt.onClick   = [this] { setChannel (dsp::ChannelMode::Stereo); };
    chMid.onClick  = [this] { setChannel (dsp::ChannelMode::Mid); };
    chSide.onClick = [this] { setChannel (dsp::ChannelMode::Side); };

    srcInt.onClick = [this] { setDynSource (DynSource::internal); };
    srcSc.onClick  = [this] { setDynSource (DynSource::sidechain); };
    scWarning.setFont (juce::FontOptions (10.5f, juce::Font::bold));
    scWarning.setJustificationType (juce::Justification::centredRight);
    scWarning.setColour (juce::Label::textColourId, colours::conflict.brighter (0.2f));
    addAndMakeVisible (scWarning);
    detMeter.setTooltip ("Livello del detector (canale o sidechain) rispetto alla soglia (linea bianca)");
    addAndMakeVisible (detMeter);

    setupKnob (freq, "Freq");   setupKnob (gain, "Gain");     setupKnob (q, "Q");
    setupKnob (thresh, "Threshold"); setupKnob (range, "Range"); setupKnob (attack, "Attack"); setupKnob (release, "Release");

    selectBand (0);

    // Ridimensionabile; dimensione salvata nello stato del plugin (riaperture coerenti tra DAW).
    setResizable (true, true);
    setResizeLimits (minWidth, 620, 2400, 1500);
    setSize (std::max (minWidth, proc.editorWidth.load()), std::max (620, proc.editorHeight.load()));

    helpButton.setTooltip ("Guida rapida");
    helpButton.onClick = [this] { welcome.open(); };
    addAndMakeVisible (helpButton);
    // Benvenuto: ultimo figlio (sopra tutto, angolo di ridimensionamento incluso). Preferenza
    // globale letta qui, sul thread UI, all'apertura dell'editor.
    addChildComponent (welcome);
    welcome.setBounds (getLocalBounds());
    welcome.showIfWanted();
    startTimerHz (15);
}

SpectraEditor::~SpectraEditor() { setLookAndFeel (nullptr); }

void SpectraEditor::setRtaPost (bool post)
{
    auto* prm = proc.apvts.getParameter (ids::rtaPost);
    prm->beginChangeGesture();
    prm->setValueNotifyingHost (post ? 1.0f : 0.0f);
    prm->endChangeGesture();
}

void SpectraEditor::setDynSource (DynSource s)
{
    auto* prm = proc.apvts.getParameter (ids::band (selected, "dyn_src"));
    prm->beginChangeGesture();
    prm->setValueNotifyingHost (prm->convertTo0to1 ((float) s));
    prm->endChangeGesture();
}

void SpectraEditor::setChannel (dsp::ChannelMode m)
{
    auto* prm = proc.apvts.getParameter (ids::band (selected, "ch"));
    prm->beginChangeGesture();
    prm->setValueNotifyingHost (prm->convertTo0to1 ((float) m));
    prm->endChangeGesture();
}

void SpectraEditor::DetectorMeter::paint (juce::Graphics& g)
{
    constexpr float lo = -80.0f, hi = 0.0f; // stessa escursione del parametro Threshold
    auto r = getLocalBounds().toFloat();
    auto yFor = [&] (float db) { return juce::jmap (juce::jlimit (lo, hi, db), lo, hi, r.getBottom(), r.getY()); };
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (r, 2.0f);
    if (active)
    {
        const bool over = levelDb > thresholdDb;
        auto bar = r.reduced (1.0f).withTop (yFor (levelDb));
        g.setColour ((over ? colour.brighter (0.3f) : colour.withAlpha (0.55f)));
        g.fillRect (bar);
    }
    g.setColour (juce::Colours::white.withAlpha (active ? 0.9f : 0.35f));
    g.fillRect (juce::Rectangle<float> (r.getX() - 1.0f, yFor (thresholdDb) - 0.75f, r.getWidth() + 2.0f, 1.5f));
}

void SpectraEditor::selectBand (int b)
{
    selected = b;
    chips[(size_t) b].setToggleState (true, juce::dontSendNotification);
    spectrum.setSelectedBand (b);
    // Riattacco dei controlli alla banda selezionata (prima distruggo i vecchi attachment).
    onAtt.reset(); dynAtt.reset(); typeAtt.reset(); slopeAtt.reset();
    for (auto* k : { &freq, &gain, &q, &thresh, &range, &attack, &release }) k->att.reset();

    auto& s = proc.apvts;
    onAtt    = std::make_unique<ButtonAtt> (s, ids::band (b, "on"), bandOn);
    dynAtt   = std::make_unique<ButtonAtt> (s, ids::band (b, "dyn"), dynOn);
    typeAtt  = std::make_unique<ComboAtt>  (s, ids::band (b, "type"), bandType);
    slopeAtt = std::make_unique<ComboAtt>  (s, ids::band (b, "slope"), bandSlope);
    freq.att    = std::make_unique<SliderAtt> (s, ids::band (b, "freq"), freq.slider);
    gain.att    = std::make_unique<SliderAtt> (s, ids::band (b, "gain"), gain.slider);
    q.att       = std::make_unique<SliderAtt> (s, ids::band (b, "q"), q.slider);
    thresh.att  = std::make_unique<SliderAtt> (s, ids::band (b, "thresh"), thresh.slider);
    range.att   = std::make_unique<SliderAtt> (s, ids::band (b, "dyn_range"), range.slider);
    attack.att  = std::make_unique<SliderAtt> (s, ids::band (b, "attack"), attack.slider);
    release.att = std::make_unique<SliderAtt> (s, ids::band (b, "release"), release.slider);

    const auto c = colours::band (b);
    for (auto* k : { &freq, &gain, &q, &thresh, &range, &attack, &release })
        k->slider.setColour (juce::Slider::rotarySliderFillColourId, c);
    for (auto* btn : { &bandOn, &dynOn })
        btn->setColour (juce::TextButton::buttonOnColourId, c.darker (0.2f));
    srcInt.setColour (juce::TextButton::buttonOnColourId, c.darker (0.2f));
    for (auto* btn : { &chSt, &chMid, &chSide })
        btn->setColour (juce::TextButton::buttonOnColourId, c.darker (0.2f));
    srcSc.setColour (juce::TextButton::buttonOnColourId, colours::side.darker (0.35f));
    detMeter.colour = c;
    repaint();
}

void SpectraEditor::timerCallback()
{
    const bool post = proc.params.rtaPost->load() > 0.5f;
    preButton.setToggleState (! post, juce::dontSendNotification);
    postButton.setToggleState (post, juce::dontSendNotification);

    using S = SpectraProcessor::SideStatus;
    const auto st = proc.getSideStatus();
    const char* txt = st == S::active ? "SIDECHAIN  attivo" : st == S::silent ? "SIDECHAIN  silenzio"
                    : st == S::mirrorsMain ? "SIDECHAIN  = main (non instradato?)" : "SIDECHAIN  non connesso";
    sideLabel.setText (txt, juce::dontSendNotification);

    const bool lp = juce::roundToInt (proc.params.phaseMode->load()) == (int) PhaseMode::linearPhase;
    zeroLatButton.setToggleState (! lp, juce::dontSendNotification);
    linPhaseButton.setToggleState (lp, juce::dontSendNotification);
    oversamplingBox.setEnabled (! lp); // in Linear Phase l'oversampling e' disattivato
    qualityBox.setEnabled (lp);
    if (proc.getLatencySamples() != shownLatency)
    {
        shownLatency = proc.getLatencySamples();
        repaint (footer);
    }
    sideLabel.setColour (juce::Label::textColourId, st == S::active ? colours::side : colours::dim);

    // Chip: piene se la banda e' attiva.
    for (int i = 0; i < numBands; ++i)
    {
        const bool on = proc.params.bands[(size_t) i].on->load() > 0.5f;
        chips[(size_t) i].setColour (juce::TextButton::buttonColourId, on ? colours::band (i).withAlpha (0.35f) : colours::panel);
        chips[(size_t) i].setColour (juce::TextButton::textColourOffId, on ? colours::text : colours::dim.withAlpha (0.6f));
    }

    const auto type = (dsp::FilterType) bandType.getSelectedItemIndex();
    const bool usesGain = dsp::typeUsesGain (type);
    const bool isCut = type == dsp::FilterType::LowCut || type == dsp::FilterType::HighCut;
    gain.slider.setEnabled (usesGain);
    bandSlope.setEnabled (isCut);
    dynOn.setEnabled (usesGain);
    const bool dynActive = usesGain && dynOn.getToggleState();
    for (auto* k : { &thresh, &range, &attack, &release }) k->slider.setEnabled (dynActive);

    // Sorgente del detector della banda selezionata. SC resta selezionabile anche senza
    // sidechain, ma lo dice: senza routing la banda resta statica.
    const auto& br = proc.params.bands[(size_t) selected];
    const bool sc = juce::roundToInt (br.dynSrc->load()) == (int) DynSource::sidechain;
    srcInt.setToggleState (! sc, juce::dontSendNotification);
    srcSc.setToggleState (sc, juce::dontSendNotification);
    srcInt.setEnabled (dynActive);
    srcSc.setEnabled (dynActive);
    juce::String warn;
    if (dynActive && sc)
        warn = st == S::notConnected ? "SC: sidechain non connesso"
             : st == S::silent       ? "SC: sidechain in silenzio"
             : st == S::mirrorsMain  ? "SC = main: agisce come INT" : "";
    scWarning.setText (warn, juce::dontSendNotification);

    // Canale della banda selezionata. Ingresso mono: Side senza effetto (S in grigio).
    const auto chMode = (dsp::ChannelMode) juce::jlimit (0, 2, juce::roundToInt (br.channel->load()));
    chSt.setToggleState (chMode == dsp::ChannelMode::Stereo, juce::dontSendNotification);
    chMid.setToggleState (chMode == dsp::ChannelMode::Mid, juce::dontSendNotification);
    chSide.setToggleState (chMode == dsp::ChannelMode::Side, juce::dontSendNotification);
    const bool mono = monoInput();
    chSide.setAlpha (mono ? 0.45f : 1.0f);

    // Sezione STEREO: inattiva (grigia) su ingresso mono; i valori nell'etichetta.
    monoKnob.slider.setEnabled (! mono);
    widthKnob.slider.setEnabled (! mono);
    const float mf = proc.params.monoFreq->load();
    monoKnob.label.setText (dsp::monoMakerOn (mf) ? "MONO " + juce::String (juce::roundToInt (mf)) + " Hz" : juce::String ("MONO Off"),
                            juce::dontSendNotification);
    widthKnob.label.setText ("WIDTH " + juce::String (juce::roundToInt (proc.params.stereoWidth->load())) + "%",
                             juce::dontSendNotification);

    detMeter.active = dynActive;
    detMeter.levelDb = proc.detectorLevelDb[(size_t) selected].load (std::memory_order_relaxed);
    detMeter.thresholdDb = br.thresh->load();
    detMeter.repaint();
}

void SpectraEditor::paint (juce::Graphics& g)
{
    // Sfondo: gradiente profondo + bagliore viola in alto
    g.setGradientFill (juce::ColourGradient (colours::bgTop, 0, 0, colours::bgBottom, 0, (float) getHeight(), false));
    g.fillAll();
    juce::ColourGradient glow (colours::accent.withAlpha (0.16f), (float) getWidth() * 0.25f, 0,
                               colours::accent.withAlpha (0.0f), (float) getWidth() * 0.25f, (float) getHeight() * 0.6f, true);
    g.setGradientFill (glow);
    g.fillAll();

    drawGlassPanel (g, header.toFloat().reduced (8, 6), 12.0f);
    drawLogo (g, logoArea());

    // Sezione STEREO nell'header.
    {
        auto sa = stereoArea.toFloat();
        g.setColour (juce::Colours::white.withAlpha (0.04f));
        g.fillRoundedRectangle (sa, 8.0f);
        g.setColour (colours::sideCurve.withAlpha (monoInput() ? 0.15f : 0.35f));
        g.drawRoundedRectangle (sa.reduced (0.5f), 8.0f, 1.0f);
        g.setColour (colours::dim);
        g.setFont (juce::FontOptions (9.0f, juce::Font::bold).withKerningFactor (0.15f));
        g.drawText (monoInput() ? "STEREO (ingresso mono)" : "STEREO", sa.removeFromTop (13.0f).translated (0, 2), juce::Justification::centred);
    }

    drawGlassPanel (g, bandPanel.toFloat(), 12.0f);
    drawGlassPanel (g, dynPanel.toFloat(), 12.0f);

    // Titolo della banda selezionata
    const auto c = colours::band (selected);
    auto t = bandPanel.reduced (14, 8).removeFromTop (16).toFloat();
    g.setColour (c);
    g.fillEllipse (t.getX(), t.getCentreY() - 4, 8, 8);
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (11.5f, juce::Font::bold).withKerningFactor (0.1f));
    g.drawText ("BANDA " + juce::String (selected + 1), t.withTrimmedLeft (14), juce::Justification::centredLeft);
    auto dt = dynPanel.reduced (14, 8).removeFromTop (16).toFloat();
    g.setColour (colours::dim);
    g.drawText ("DINAMICA", dt, juce::Justification::centredLeft);

    // Footer
    g.setColour (colours::dim.withAlpha (0.8f));
    g.setFont (juce::FontOptions (10.5f));
    g.drawText ("Doppio click: nuova banda  |  Click destro: menu  |  Rotella: Q  |  Shift: fine",
                footer, juce::Justification::centred);
    const int lat = std::max (0, proc.getLatencySamples());
    const auto latText = lat == 0 ? juce::String ("latenza 0 ms")
        : "latenza " + juce::String (1000.0 * lat / proc.currentSampleRate.load(), 2) + " ms (" + juce::String (lat) + " campioni)";
    g.drawText (juce::String ("Spectra by SinnerboyGG  v") + version::full + "  |  " + latText,
                footer.reduced (14, 0).withTrimmedRight (16), juce::Justification::centredRight);
}

void SpectraEditor::resized()
{
    proc.editorWidth = getWidth();
    proc.editorHeight = getHeight();

    auto r = getLocalBounds();
    welcome.setBounds (r);
    header = r.removeFromTop (72);
    footer = r.removeFromBottom (24);
    auto bottom = r.removeFromBottom (170).reduced (8, 4);
    spectrum.setBounds (r.reduced (8, 2));

    // Header (destra): PRE|POST, Sensitivity, Output, Bypass
    auto h = header.reduced (22, 16);
    bypassButton.setBounds (h.removeFromRight (90).withSizeKeepingCentre (90, 30));
    h.removeFromRight (14);
    for (auto* k : { &out, &mix })
    {
        auto a = h.removeFromRight (62);
        k->label.setBounds (a.removeFromBottom (12).expanded (8, 0));
        k->slider.setBounds (a.withSizeKeepingCentre (30, 30));
        h.removeFromRight (6);
    }
    h.removeFromRight (4);
    // Sezione STEREO (Mono Maker, Width), vicino a Mix e Output.
    stereoArea = h.removeFromRight (156).withY (header.getY() + 8).withHeight (header.getHeight() - 16);
    {
        auto sa = stereoArea.reduced (4, 0);
        sa.removeFromTop (13);
        for (auto* k : { &monoKnob, &widthKnob })
        {
            auto a = sa.removeFromLeft (sa.getWidth() / (k == &monoKnob ? 2 : 1));
            k->label.setBounds (a.removeFromBottom (13));
            k->slider.setBounds (a.withSizeKeepingCentre (28, 28));
        }
    }
    h.removeFromRight (10);
    {
        auto a = h.removeFromRight (62);
        sens.label.setBounds (a.removeFromBottom (12).expanded (8, 0));
        sens.slider.setBounds (a.withSizeKeepingCentre (30, 30));
    }
    h.removeFromRight (10);
    auto seg = h.removeFromRight (128).withSizeKeepingCentre (128, 28);
    preButton.setBounds (seg.removeFromLeft (64));
    postButton.setBounds (seg);

    // Modalita': segmentato in alto, Oversampling e Qualita' LP sotto.
    h.removeFromRight (14);
    auto modeArea = h.removeFromRight (200).withSizeKeepingCentre (200, 40);
    auto modeTop = modeArea.removeFromTop (19);
    zeroLatButton.setBounds (modeTop.removeFromLeft (100));
    linPhaseButton.setBounds (modeTop);
    modeArea.removeFromTop (3);
    oversamplingBox.setBounds (modeArea.removeFromLeft (96));
    modeArea.removeFromLeft (8);
    qualityBox.setBounds (modeArea);

    // Pannello banda + pannello dinamica
    bandPanel = bottom.removeFromLeft ((int) (bottom.getWidth() * 0.58f));
    bottom.removeFromLeft (8);
    dynPanel = bottom;

    auto bp = bandPanel.reduced (14, 8);
    bp.removeFromTop (20);
    auto chipArea = bp.removeFromLeft (6 * 30);
    auto row1 = chipArea.removeFromTop (chipArea.getHeight() / 2), row2 = chipArea;
    for (int i = 0; i < numBands; ++i)
    {
        auto& row = i < 6 ? row1 : row2;
        chips[(size_t) i].setBounds (row.removeFromLeft (30).withSizeKeepingCentre (26, 26));
    }
    bp.removeFromLeft (14);
    auto col = bp.removeFromLeft (120);
    const int ch = col.getHeight() / 4;
    bandOn.setBounds (col.removeFromTop (ch).withSizeKeepingCentre (110, 26));
    bandType.setBounds (col.removeFromTop (ch).withSizeKeepingCentre (116, 26));
    bandSlope.setBounds (col.removeFromTop (ch).withSizeKeepingCentre (116, 26));
    {
        auto chSeg = col.withSizeKeepingCentre (116, 24);
        const int bw = chSeg.getWidth() / 3;
        chSt.setBounds (chSeg.removeFromLeft (bw));
        chMid.setBounds (chSeg.removeFromLeft (bw));
        chSide.setBounds (chSeg);
    }
    bp.removeFromLeft (6);
    const int kw = bp.getWidth() / 3;
    for (auto* k : { &freq, &gain, &q })
    {
        auto a = bp.removeFromLeft (kw);
        k->label.setBounds (a.removeFromTop (14));
        k->slider.setBounds (a);
    }

    auto dp = dynPanel.reduced (14, 8);
    dp.removeFromTop (20);
    scWarning.setBounds (dynPanel.reduced (14, 8).removeFromTop (16).withTrimmedLeft (90));
    {
        auto left = dp.removeFromLeft (96);
        const int lh = left.getHeight() / 2;
        dynOn.setBounds (left.removeFromTop (lh).withSizeKeepingCentre (92, 28));
        auto srcSeg = left.withSizeKeepingCentre (92, 24);
        srcInt.setBounds (srcSeg.removeFromLeft (46));
        srcSc.setBounds (srcSeg);
    }
    dp.removeFromLeft (6);
    const int dw = dp.getWidth() / 4;
    for (auto* k : { &thresh, &range, &attack, &release })
    {
        auto a = dp.removeFromLeft (dw);
        k->label.setBounds (a.removeFromTop (14));
        if (k == &thresh) // meter del detector accanto alla manopola della soglia
            detMeter.setBounds (a.removeFromLeft (8).reduced (0, 6).translated (4, 0));
        k->slider.setBounds (a);
    }

    sideLabel.setBounds (footer.reduced (16, 0).removeFromLeft (260));

    // "?" piccolo e rotondo accanto alla firma "by SinnerboyGG", sopra la sua fine: cosi' non
    // tocca i controlli dell'header anche alla larghezza minima.
    const auto la = logoArea();
    helpButton.setBounds (juce::roundToInt (logoSignatureRight (la) - 18.0f), juce::roundToInt (la.getY() + 1.0f), 18, 18);
}
} // namespace spectra
