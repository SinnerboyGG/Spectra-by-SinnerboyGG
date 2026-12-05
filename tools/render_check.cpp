// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <juce_gui_basics/juce_gui_basics.h>

using namespace spectra;

// Rumore + risonanza forte a 400 Hz in ENTRAMBI i segnali (= conflitto atteso a 400 Hz).
static void fill (juce::AudioBuffer<float>& b, juce::Random& rng, double& phase, double sr)
{
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        phase += 2.0 * juce::MathConstants<double>::pi * 400.0 / sr;
        const float s = 0.03f * (float) std::sin (phase);
        for (int c = 0; c < b.getNumChannels(); ++c)
            b.setSample (c, i, s + 0.2f * (rng.nextFloat() * 2.0f - 1.0f));
    }
}

static float run (SpectraProcessor& p, ui::SpectrumView& view, const juce::File& png, std::function<void()> extra = {})
{
    constexpr double sr = 48000.0; constexpr int bs = 512;
    juce::AudioBuffer<float> buf (4, bs), main (2, bs), side (2, bs);
    juce::MidiBuffer midi; juce::Random rng (1); double ph1 = 0, ph2 = 0.3;
    for (int block = 0; block < 400; ++block)
    {
        fill (main, rng, ph1, sr); fill (side, rng, ph2, sr);
        for (int c = 0; c < 2; ++c) { buf.copyFrom (c, 0, main, c, 0, bs); buf.copyFrom (c + 2, 0, side, c, 0, bs); }
        p.processBlock (buf, midi);
        if (block % 4 == 3) { view.refreshNow(); if (extra) extra(); }
    }
    auto img = view.createComponentSnapshot (view.getLocalBounds());
    juce::FileOutputStream out (png); out.setPosition (0); out.truncate();
    juce::PNGImageFormat().writeImageToStream (img, out);
    // Misura: conflitto massimo attorno a 400 Hz (dati dell'analizzatore).
    float conflict = 0;
    for (int i = 0; i < SpectrumAnalyzer::numPoints; ++i)
        if (std::abs (std::log2 (SpectrumAnalyzer::pointToHz (i) / 400.0f)) < 0.25f)
            conflict = std::max (conflict, view.analysis().conflict[(size_t) i]);
    std::printf ("side status=%d  ", (int) p.getSideStatus());
    return conflict;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File dir = argc > 1 ? juce::File (argv[1]) : juce::File::getCurrentWorkingDirectory();
    SpectraProcessor p;
    p.setRateAndBufferSizeDetails (48000.0, 512); // layout di default: main 2in/2out + sidechain 2in
    jassert (p.getTotalNumInputChannels() == 4);
    p.prepareToPlay (48000.0, 512);
    ui::SpectrumView view (p);
    view.setSize (900, 420);
    // Preferenze del benvenuto in un file temporaneo (mai quello dell'utente). Per gli screenshot
    // esistenti il riquadro resta chiuso; e' verificato e fotografato in fondo.
    const auto welcomeFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("spectra_render_check.settings");
    welcomeFile.deleteFile();
    ui::WelcomePrefs::setFileOverrideForTesting (welcomeFile);
    ui::WelcomePrefs::setShowWelcome (false);

    auto set = [&] (const juce::String& id, float v) { auto* prm = p.apvts.getParameter (id); prm->setValueNotifyingHost (prm->convertTo0to1 (v)); };
    set (ids::rtaPost, 1.0f);
    const float before = run (p, view, dir.getChildFile ("e2e_1_no_cut.png"));
    set (ids::band (1, "on"), 1.0f); set (ids::band (1, "freq"), 400.0f); set (ids::band (1, "gain"), -24.0f); set (ids::band (1, "q"), 6.0f);
    const float after = run (p, view, dir.getChildFile ("e2e_2_post_cut.png"));
    set (ids::rtaPost, 0.0f);
    const float pre = run (p, view, dir.getChildFile ("e2e_3_pre_view.png"));

    // Screenshot dell'editor completo con un setup dimostrativo (incluso EQ dinamico).
    set (ids::rtaPost, 1.0f);
    set (ids::band (0, "on"), 1.0f); set (ids::band (0, "type"), 3.0f); set (ids::band (0, "freq"), 35.0f); set (ids::band (0, "slope"), 3.0f);
    set (ids::band (3, "on"), 1.0f); set (ids::band (3, "freq"), 2500.0f); set (ids::band (3, "gain"), 3.0f); set (ids::band (3, "q"), 1.2f);
    set (ids::band (3, "dyn"), 1.0f); set (ids::band (3, "thresh"), -50.0f); set (ids::band (3, "dyn_range"), -6.0f);
    set (ids::band (6, "on"), 1.0f); set (ids::band (6, "type"), 2.0f); set (ids::band (6, "freq"), 9000.0f); set (ids::band (6, "gain"), 2.5f);
    // Modalita' con latenza (oversampling 2x): readout nel footer, cambio a runtime come in un host.
    set (ids::oversampling, 1.0f);
    p.updateProcessingMode();
    {
        SpectraEditor ed (p);
        ed.setSize (1240, 720);
        ui::SpectrumView* sv = nullptr;
        for (auto* c : ed.getChildren())
            if (auto* v = dynamic_cast<ui::SpectrumView*> (c)) sv = v;
        // L'editor ha il suo analizzatore: gli passiamo i dati prima che la vista di test li consumi.
        auto feedEditor = [&] { sv->refreshNow(); ed.refreshNow(); };
        run (p, *sv, dir.getChildFile ("e2e_tmp.png"), feedEditor);
        auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 2.0f);
        juce::FileOutputStream out (dir.getChildFile ("editor.png")); out.setPosition (0); out.truncate();
        juce::PNGImageFormat().writeImageToStream (img, out);
    }

    // Mix 60 % con Low Cut ripido: la curva mostra l'interazione di fase reale vicino al taglio.
    set (ids::mix, 60.0f);
    run (p, view, dir.getChildFile ("e2e_4_mix.png"));
    std::printf ("latenza (2x): %d campioni, eq a %.0f Hz\n", p.getLatencySamples(), p.eqSampleRate.load());
    bool latOk = p.getLatencySamples() > 0 && p.eqSampleRate.load() == 96000.0;

    // Linear Phase (Medium): cambio a runtime come in un host, screenshot dell'editor completo.
    set (ids::mix, 100.0f);
    set (ids::phaseMode, 1.0f); set (ids::lpQuality, 1.0f);
    p.updateProcessingMode();
    {
        SpectraEditor ed (p);
        ed.setSize (1240, 720);
        ui::SpectrumView* sv = nullptr;
        for (auto* c : ed.getChildren())
            if (auto* v = dynamic_cast<ui::SpectrumView*> (c)) sv = v;
        run (p, *sv, dir.getChildFile ("e2e_tmp.png"), [&] { sv->refreshNow(); ed.refreshNow(); });
        auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 2.0f);
        juce::FileOutputStream out (dir.getChildFile ("editor_linear_phase.png")); out.setPosition (0); out.truncate();
        juce::PNGImageFormat().writeImageToStream (img, out);
    }
    const int lpLat = dsp::LinearPhaseLayout::latency (1, 48000.0);
    std::printf ("latenza (Linear Phase Medium): %d campioni (%.1f ms), attesi %d\n", p.getLatencySamples(),
                 1000.0 * p.getLatencySamples() / 48000.0, lpLat);
    latOk = latOk && p.getLatencySamples() == lpLat && p.linearPhaseActive.load();

    // Sidechain per banda: cassa (55 Hz, decadimento rapido, ogni 500 ms) sul sidechain, basso
    // continuo (70 Hz, sotto soglia) sul main. La banda 2 scava 50-90 Hz solo quando suona la
    // cassa: badge "SC" sul nodo, punto dinamico e meter del detector nel pannello DINAMICA.
    bool scOk = false;
    {
        SpectraProcessor ps;
        ps.setRateAndBufferSizeDetails (48000.0, 512);
        ps.prepareToPlay (48000.0, 512);
        auto setS = [&] (const juce::String& id, float v) { auto* prm = ps.apvts.getParameter (id); prm->setValueNotifyingHost (prm->convertTo0to1 (v)); };
        setS (ids::rtaPost, 1.0f);
        setS (ids::band (1, "on"), 1.0f); setS (ids::band (1, "freq"), 70.0f); setS (ids::band (1, "gain"), 2.0f); setS (ids::band (1, "q"), 1.4f);
        setS (ids::band (1, "dyn"), 1.0f); setS (ids::band (1, "dyn_src"), 1.0f); setS (ids::band (1, "thresh"), -30.0f);
        setS (ids::band (1, "dyn_range"), -9.0f); setS (ids::band (1, "attack"), 2.0f); setS (ids::band (1, "release"), 150.0f);
        setS (ids::band (5, "on"), 1.0f); setS (ids::band (5, "freq"), 3000.0f); setS (ids::band (5, "gain"), 2.0f); setS (ids::band (5, "q"), 0.9f);
        SpectraEditor ed (ps);
        ed.setSize (1240, 720);
        ui::SpectrumView* sv = nullptr;
        for (auto* c : ed.getChildren())
        {
            if (auto* v = dynamic_cast<ui::SpectrumView*> (c)) sv = v;
            // Seleziona la banda 2 (chip "2"): pannello DINAMICA con INT | SC e meter del detector.
            if (auto* tb = dynamic_cast<juce::TextButton*> (c); tb != nullptr && tb->getButtonText() == "2" && tb->onClick) tb->onClick();
        }
        constexpr double sr = 48000.0; constexpr int bs = 512;
        juce::AudioBuffer<float> buf (4, bs);
        juce::MidiBuffer midi;
        juce::Random rng (2);
        float minDelta = 0.0f;
        long t = 0;
        for (int block = 0; block < 200; ++block)
        {
            for (int i = 0; i < bs; ++i, ++t)
            {
                const double sec = (double) t / sr, kt = std::fmod (sec, 0.5);
                const float bass = 0.02f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 70.0 * sec)
                                   + 0.01f * (rng.nextFloat() * 2.0f - 1.0f);
                const float kick = 0.8f * (float) (std::exp (-kt * 18.0) * std::sin (2.0 * juce::MathConstants<double>::pi * (55.0 + 90.0 * std::exp (-kt * 40.0)) * kt));
                for (int c = 0; c < 2; ++c) { buf.setSample (c, i, bass); buf.setSample (c + 2, i, kick); }
            }
            ps.processBlock (buf, midi);
            minDelta = std::min (minDelta, ps.dynamicGainDb[1].load());
            if (block % 4 == 3) { sv->refreshNow(); ed.refreshNow(); }
            if (block == 191) break; // ~30 ms dopo il colpo di cassa a 4,0 s: guadagno al minimo
        }
        sv->refreshNow(); ed.refreshNow();
        auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 2.0f);
        juce::FileOutputStream out (dir.getChildFile ("editor_sidechain_dyn.png")); out.setPosition (0); out.truncate();
        juce::PNGImageFormat().writeImageToStream (img, out);
        // Stessa scena con la sorgente Interna: il basso e' sotto soglia, la banda resta statica.
        setS (ids::band (1, "dyn_src"), 0.0f);
        float maxIntDelta = 0.0f;
        for (int block = 0; block < 200; ++block)
        {
            for (int i = 0; i < bs; ++i, ++t)
            {
                const double sec = (double) t / sr, kt = std::fmod (sec, 0.5);
                const float bass = 0.02f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 70.0 * sec);
                const float kick = 0.8f * (float) (std::exp (-kt * 18.0) * std::sin (2.0 * juce::MathConstants<double>::pi * 55.0 * kt));
                for (int c = 0; c < 2; ++c) { buf.setSample (c, i, bass); buf.setSample (c + 2, i, kick); }
            }
            ps.processBlock (buf, midi);
            if (block > 100) maxIntDelta = std::max (maxIntDelta, std::abs (ps.dynamicGainDb[1].load()));
        }
        std::printf ("sidechain dinamico: delta minimo SC %.2f dB, delta max INT %.2f dB\n", minDelta, maxIntDelta);
        scOk = minDelta < -4.0f && maxIntDelta < 0.05f;
    }

    // Scala del display a +-24 dB (la stessa scena di e2e_2 e' a +-12, con il nodo a -24 dB sul bordo).
    set (ids::displayRange, 1.0f);
    run (p, view, dir.getChildFile ("e2e_5_range24.png"));
    const bool rangeOk = std::abs (view.getEqRangeDb() - 24.0f) < 0.01f;

    // Stereo / Mid / Side + Mono Maker + Width (Zero Latency): una banda Mid, una Side, la doppia
    // curva MID / SIDE, il marker MONO nel display e la sezione STEREO. Verifica: la somma mono
    // (L+R) del plugin non cambia con Mono Maker e Width (nessuna banda Stereo/Mid attiva).
    bool msOk = false;
    {
        SpectraProcessor pm;
        pm.setRateAndBufferSizeDetails (48000.0, 512);
        pm.prepareToPlay (48000.0, 512);
        auto setM = [&] (const juce::String& id, float v) { auto* prm = pm.apvts.getParameter (id); prm->setValueNotifyingHost (prm->convertTo0to1 (v)); };
        setM (ids::monoFreq, 150.0f); setM (ids::stereoWidth, 140.0f);
        setM (ids::band (4, "on"), 1.0f); setM (ids::band (4, "type"), 2.0f); setM (ids::band (4, "freq"), 6000.0f);
        setM (ids::band (4, "gain"), 4.0f); setM (ids::band (4, "ch"), 2.0f); // Side
        constexpr int bs = 512;
        juce::AudioBuffer<float> buf (4, bs);
        juce::MidiBuffer midi;
        juce::Random rng (7);
        double worst = 0, sideIn = 0, sideOut = 0;
        for (int block = 0; block < 60; ++block)
        {
            buf.clear();
            for (int i = 0; i < bs; ++i) { buf.setSample (0, i, 0.3f * (rng.nextFloat() * 2 - 1)); buf.setSample (1, i, 0.3f * (rng.nextFloat() * 2 - 1)); }
            juce::AudioBuffer<float> in (buf);
            pm.processBlock (buf, midi);
            for (int i = 0; i < bs; ++i)
            {
                worst = std::max (worst, (double) std::abs ((buf.getSample (0, i) + buf.getSample (1, i)) - (in.getSample (0, i) + in.getSample (1, i))));
                if (block > 10)
                {
                    sideIn += std::pow (0.5 * (in.getSample (0, i) - in.getSample (1, i)), 2.0);
                    sideOut += std::pow (0.5 * (buf.getSample (0, i) - buf.getSample (1, i)), 2.0);
                }
            }
        }
        const double sideGainDb = 10.0 * std::log10 (sideOut / sideIn);
        std::printf ("M/S: somma mono max scarto %.2g, Side %.2f dB (Width 140 %% + shelf Side)\n", worst, sideGainDb);
        msOk = worst < 1e-5 && sideGainDb > 2.0;

        setM (ids::rtaPost, 1.0f);
        setM (ids::band (1, "on"), 1.0f); setM (ids::band (1, "freq"), 90.0f); setM (ids::band (1, "gain"), 3.0f);
        setM (ids::band (1, "q"), 0.9f); setM (ids::band (1, "ch"), 1.0f); // Mid
        setM (ids::band (7, "on"), 1.0f); setM (ids::band (7, "freq"), 2500.0f); setM (ids::band (7, "gain"), -3.0f); setM (ids::band (7, "q"), 1.3f);
        SpectraEditor ed (pm);
        ed.setSize (1240, 720);
        ui::SpectrumView* sv = nullptr;
        for (auto* c : ed.getChildren())
        {
            if (auto* v = dynamic_cast<ui::SpectrumView*> (c)) sv = v;
            if (auto* tb = dynamic_cast<juce::TextButton*> (c); tb != nullptr && tb->getButtonText() == "5" && tb->onClick) tb->onClick();
        }
        run (pm, *sv, dir.getChildFile ("e2e_tmp.png"), [&] { sv->refreshNow(); ed.refreshNow(); });
        auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 2.0f);
        juce::FileOutputStream out (dir.getChildFile ("editor_mid_side.png")); out.setPosition (0); out.truncate();
        juce::PNGImageFormat().writeImageToStream (img, out);
    }

    // Benvenuto: overlay dentro l'editor, nelle due lingue, sopra la scena dimostrativa.
    bool welcomeOk = false;
    {
        welcomeFile.deleteFile(); // preferenza assente: il riquadro compare
        auto shoot = [&] (ui::WelcomeLang lang, const char* name)
        {
            SpectraEditor ed (p);
            ed.setSize (1240, 720);
            ui::SpectrumView* sv = nullptr;
            for (auto* c : ed.getChildren())
                if (auto* v = dynamic_cast<ui::SpectrumView*> (c)) sv = v;
            run (p, *sv, dir.getChildFile ("e2e_tmp.png"), [&] { sv->refreshNow(); ed.refreshNow(); });
            ed.getWelcome().chooseLanguage (lang);
            auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 2.0f);
            juce::FileOutputStream out (dir.getChildFile (name)); out.setPosition (0); out.truncate();
            juce::PNGImageFormat().writeImageToStream (img, out);
            // sopra tutti i controlli (resta sopra solo l'angolo di ridimensionamento, always-on-top)
            bool onTop = ed.getWelcome().isVisible();
            const int wi = ed.getIndexOfChildComponent (&ed.getWelcome());
            for (int i = wi + 1; i < ed.getNumChildComponents(); ++i)
                onTop = onTop && ed.getChildComponent (i)->isAlwaysOnTop();
            return onTop;
        };
        const bool shown = shoot (ui::WelcomeLang::it, "welcome_it.png") && shoot (ui::WelcomeLang::en, "welcome_en.png");
        bool hidden = false, reopened = false;
        {
            SpectraEditor ed (p);
            ed.setSize (1240, 720);
            ed.getWelcome().dontShowToggle().setToggleState (true, juce::sendNotification);
            ed.getWelcome().close();
        }
        {
            SpectraEditor ed (p);
            ed.setSize (1220, 620); // larghezza minima: il "?" non deve toccare altri controlli
            hidden = ! ed.getWelcome().isVisible();
            ed.getHelpButton().onClick(); // "?" accanto alla firma
            reopened = ed.getWelcome().isVisible() && ed.getWelcome().dontShowToggle().getToggleState()
                       && ! ui::WelcomePrefs::getShowWelcome();
            // il "?" sta nell'header, a destra del logo, senza sovrapporsi ai controlli
            const auto hb = ed.getHelpButton().getBounds();
            for (auto* c : ed.getChildren())
                if (c != &ed.getHelpButton() && c != &ed.getWelcome() && c->isVisible() && c->getBounds().intersects (hb))
                    reopened = false;
        }
        std::printf ("benvenuto: mostrato %d, nascosto dopo la spunta %d, riaperto con '?' %d\n", shown, hidden, reopened);
        welcomeOk = shown && hidden && reopened;
        welcomeFile.deleteFile();
        ui::WelcomePrefs::setFileOverrideForTesting ({});
    }

    std::printf ("conflict@400Hz  no-cut: %.2f   post+cut: %.2f   pre view: %.2f\n", before, after, pre);
    const bool ok = before > 0.3f && after < before * 0.5f && pre > after && latOk && scOk && rangeOk && msOk && welcomeOk;
    std::printf (ok ? "E2E OK\n" : "E2E FAIL\n");
    return ok ? 0 : 1;
}
