// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#include "Parameters.h"

namespace spectra
{
juce::StringArray filterTypeNames()
{
    return { "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut", "Notch" };
}

juce::StringArray phaseModeNames()    { return { "Zero Latency", "Linear Phase" }; }
juce::StringArray lpQualityNames()    { return { "Low", "Medium", "High", "Max" }; }
juce::StringArray oversamplingNames() { return { "Off", "2x", "4x" }; }
juce::StringArray dynSourceNames()    { return { "Internal", "Sidechain" }; }
juce::StringArray displayRangeNames() { return { "12 dB", "24 dB" }; }
juce::StringArray channelModeNames()  { return { "Stereo", "Mid", "Side" }; }

juce::StringArray slopeNames()
{
    juce::StringArray s;
    for (int v : dsp::slopeDbPerOct) s.add (juce::String (v) + " dB/oct");
    return s;
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;
    // versionHint: 1 = set iniziale, 2 = aggiunti con 12 bande/pendenze/dinamica,
    // 3 = Mix e modalita' di elaborazione, 4 = sidechain per banda e scala del display,
    // 5 = canale Stereo/Mid/Side per banda, 6 = Mono Maker e Stereo Width (mai cambiarli).
    constexpr int v1 = 1, v2 = 2, v3 = 3, v4 = 4, v5 = 5, v6 = 6;
    const float defFreq[numBands] = { 30, 60, 120, 250, 500, 1000, 2000, 3500, 6000, 9000, 12000, 16000 };

    NormalisableRange<float> freqRange (20.0f, 20000.0f);
    freqRange.setSkewForCentre (1000.0f);
    NormalisableRange<float> qRange (0.1f, 18.0f);
    qRange.setSkewForCentre (1.0f);

    auto hz = AudioParameterFloatAttributes().withLabel ("Hz")
        .withStringFromValueFunction ([] (float f, int) { return f >= 1000.0f ? String (f / 1000.0f, 2) + " kHz" : String (roundToInt (f)) + " Hz"; });
    auto db = AudioParameterFloatAttributes().withLabel ("dB")
        .withStringFromValueFunction ([] (float g, int) { return String (g, 1) + " dB"; });
    auto qAttr = AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float q, int) { return String (q, 2); });

    auto ms = AudioParameterFloatAttributes().withLabel ("ms")
        .withStringFromValueFunction ([] (float t, int) { return t < 10.0f ? String (t, 1) + " ms" : String (roundToInt (t)) + " ms"; });
    NormalisableRange<float> atkRange (0.1f, 200.0f); atkRange.setSkewForCentre (10.0f);
    NormalisableRange<float> relRange (5.0f, 2000.0f); relRange.setSkewForCentre (120.0f);

    for (int i = 0; i < numBands; ++i)
    {
        const int v = i < 6 ? v1 : v2; // bande 1-6 appartengono al set iniziale
        const String n = "Band " + String (i + 1) + " ";
        auto group = std::make_unique<AudioProcessorParameterGroup> ("band" + String (i + 1), n.trim(), "|");
        group->addChild (std::make_unique<AudioParameterBool>   (ParameterID { ids::band (i, "on"), v }, n + "On", false));
        group->addChild (std::make_unique<AudioParameterChoice> (ParameterID { ids::band (i, "type"), v }, n + "Type", filterTypeNames(), 0));
        group->addChild (std::make_unique<AudioParameterFloat>  (ParameterID { ids::band (i, "freq"), v }, n + "Freq", freqRange, defFreq[i], hz));
        group->addChild (std::make_unique<AudioParameterFloat>  (ParameterID { ids::band (i, "gain"), v }, n + "Gain", NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f, db));
        group->addChild (std::make_unique<AudioParameterFloat>  (ParameterID { ids::band (i, "q"), v }, n + "Q", qRange, 0.707f, qAttr));
        group->addChild (std::make_unique<AudioParameterChoice> (ParameterID { ids::band (i, "slope"), v2 }, n + "Slope", slopeNames(), 1));
        group->addChild (std::make_unique<AudioParameterBool>   (ParameterID { ids::band (i, "dyn"), v2 }, n + "Dynamic", false));
        group->addChild (std::make_unique<AudioParameterFloat>  (ParameterID { ids::band (i, "dyn_range"), v2 }, n + "Dyn Range", NormalisableRange<float> (-24.0f, 24.0f, 0.01f), -6.0f, db));
        group->addChild (std::make_unique<AudioParameterFloat>  (ParameterID { ids::band (i, "thresh"), v2 }, n + "Threshold", NormalisableRange<float> (-80.0f, 0.0f, 0.1f), -30.0f, db));
        group->addChild (std::make_unique<AudioParameterFloat>  (ParameterID { ids::band (i, "attack"), v2 }, n + "Attack", atkRange, 10.0f, ms));
        group->addChild (std::make_unique<AudioParameterFloat>  (ParameterID { ids::band (i, "release"), v2 }, n + "Release", relRange, 120.0f, ms));
        layout.add (std::move (group));
    }

    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ids::outGain, v1 }, "Output Gain", NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f, db));
    layout.add (std::make_unique<AudioParameterBool>  (ParameterID { ids::bypass, v1 }, "Bypass", false));
    // Parametri di sola visualizzazione: non automatizzabili (non sporcano le corsie automazione).
    layout.add (std::make_unique<AudioParameterBool>  (ParameterID { ids::rtaPost, v1 }, "RTA Post", true,
                    AudioParameterBoolAttributes().withAutomatable (false)));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ids::sensitivity, v1 }, "Conflict Sensitivity",
                    NormalisableRange<float> (0.0f, 100.0f, 1.0f), 50.0f,
                    AudioParameterFloatAttributes().withLabel ("%").withAutomatable (false)));

    // Mix dry/wet: automatizzabile (non cambia la latenza).
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ids::mix, v3 }, "Mix",
                    NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
                    AudioParameterFloatAttributes().withLabel ("%")
                        .withStringFromValueFunction ([] (float m, int) { return String (roundToInt (m)) + " %"; })));
    // Cambiano la latenza dichiarata: NON automatizzabili (molte DAW aggiornano la
    // compensazione solo a trasporto fermo).
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ids::phaseMode, v3 }, "Phase Mode", phaseModeNames(), 0,
                    AudioParameterChoiceAttributes().withAutomatable (false)));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ids::lpQuality, v3 }, "Linear Phase Quality", lpQualityNames(), 1,
                    AudioParameterChoiceAttributes().withAutomatable (false)));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ids::oversampling, v3 }, "Oversampling", oversamplingNames(), 0,
                    AudioParameterChoiceAttributes().withAutomatable (false)));

    // versionHint 4. Aggiunti in coda (l'ordine dei parametri esistenti non cambia).
    // Sorgente del detector dinamico per banda: automatizzabile (il cambio e' senza click).
    for (int i = 0; i < numBands; ++i)
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ids::band (i, "dyn_src"), v4 },
                        "Band " + String (i + 1) + " Dyn Source", dynSourceNames(), (int) DynSource::internal));
    // Scala dB del display: solo visualizzazione, salvata nello stato come rta_post.
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ids::displayRange, v4 }, "Display Range", displayRangeNames(), 0,
                    AudioParameterChoiceAttributes().withAutomatable (false)));

    // versionHint 5: canale della banda. Automatizzabile: il cambio passa per una breve
    // dissolvenza (come il cambio di tipo), senza click.
    for (int i = 0; i < numBands; ++i)
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ids::band (i, "ch"), v5 },
                        "Band " + String (i + 1) + " Channel", channelModeNames(), (int) dsp::ChannelMode::Stereo));

    // versionHint 6: stadio stereo globale, solo sul Side (somma mono invariata).
    NormalisableRange<float> monoRange (0.0f, 500.0f);
    monoRange.setSkewForCentre (120.0f);
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ids::monoFreq, v6 }, "Mono Maker", monoRange, 0.0f,
                    AudioParameterFloatAttributes().withLabel ("Hz")
                        .withStringFromValueFunction ([] (float f, int) { return dsp::monoMakerOn (f) ? String (roundToInt (f)) + " Hz" : String ("Off"); })
                        .withValueFromStringFunction ([] (const String& t) { return t.trim().equalsIgnoreCase ("off") ? 0.0f : t.getFloatValue(); })));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ids::stereoWidth, v6 }, "Stereo Width",
                    NormalisableRange<float> (0.0f, 200.0f, 0.1f), 100.0f,
                    AudioParameterFloatAttributes().withLabel ("%")
                        .withStringFromValueFunction ([] (float w, int) { return String (roundToInt (w)) + " %"; })));
    return layout;
}

ParamRefs::ParamRefs (juce::AudioProcessorValueTreeState& s)
{
    auto get = [&s] (const juce::String& id) { auto* p = s.getRawParameterValue (id); jassert (p != nullptr); return p; };
    for (int i = 0; i < numBands; ++i)
        bands[(size_t) i] = { get (ids::band (i, "on")), get (ids::band (i, "type")), get (ids::band (i, "freq")),
                              get (ids::band (i, "gain")), get (ids::band (i, "q")), get (ids::band (i, "slope")),
                              get (ids::band (i, "dyn")), get (ids::band (i, "dyn_range")), get (ids::band (i, "thresh")),
                              get (ids::band (i, "attack")), get (ids::band (i, "release")), get (ids::band (i, "dyn_src")),
                              get (ids::band (i, "ch")) };
    outGain = get (ids::outGain);
    bypass = get (ids::bypass);
    rtaPost = get (ids::rtaPost);
    sensitivity = get (ids::sensitivity);
    mix = get (ids::mix);
    phaseMode = get (ids::phaseMode);
    lpQuality = get (ids::lpQuality);
    oversampling = get (ids::oversampling);
    displayRange = get (ids::displayRange);
    monoFreq = get (ids::monoFreq);
    stereoWidth = get (ids::stereoWidth);
}

EqParamsN ParamRefs::snapshot() const noexcept
{
    EqParamsN p;
    for (int i = 0; i < numBands; ++i)
    {
        const auto& r = bands[(size_t) i];
        auto& b = p.bands[(size_t) i];
        b.on = r.on->load() > 0.5f;
        b.type = (dsp::FilterType) juce::roundToInt (r.type->load());
        b.freqHz = r.freq->load(); b.gainDb = r.gain->load(); b.q = r.q->load();
        b.slopeIndex = juce::roundToInt (r.slope->load());
        b.dynamic = r.dyn->load() > 0.5f;
        b.dynRangeDb = r.dynRange->load(); b.thresholdDb = r.thresh->load();
        b.attackMs = r.attack->load(); b.releaseMs = r.release->load();
        b.sidechain = juce::roundToInt (r.dynSrc->load()) == (int) DynSource::sidechain;
        b.channel = (dsp::ChannelMode) juce::jlimit (0, 2, juce::roundToInt (r.channel->load()));
    }
    p.monoFreqHz = monoFreq->load();
    p.widthPercent = stereoWidth->load();
    p.outputGainDb = outGain->load();
    p.mixPercent = mix->load();
    p.bypass = bypass->load() > 0.5f;
    return p;
}
} // namespace spectra
