// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
// Test d'integrazione sul processor reale (JUCE, oversampling vero, Linear Phase), senza GUI.
// Verificano in OGNI modalita' (Zero Latency 1x/2x/4x, Linear Phase): latenza dichiarata, null
// test bit-exact del dry ritardato (Mix 0 %, bypass, bypass dell'host, bande neutre), fedelta',
// allineamento dry/wet, cambio di modalita' a runtime (anche con il kernel calcolato in background).
#include "PluginProcessor.h"
#include "gui/WelcomeOverlay.h"
#include <cstdio>
#include <random>
#include <thread>

using namespace spectra;
static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; std::printf ("FAIL %s:%d: ", __FILE__, __LINE__); std::printf (__VA_ARGS__); std::printf ("\n"); } } while (0)

static void set (SpectraProcessor& p, const juce::String& id, float v)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

static void resetParams (SpectraProcessor& p)
{
    for (auto* prm : p.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm))
            r->setValueNotifyingHost (r->getDefaultValue());
}

// Elabora x (stereo, identico sui due canali, sidechain silenzioso) a blocchi di bs campioni.
template <typename T>
static std::vector<T> run (SpectraProcessor& p, const std::vector<T>& x, int bs, bool hostBypass = false)
{
    std::vector<T> y (x.size());
    juce::AudioBuffer<T> buf (4, bs);
    juce::MidiBuffer midi;
    for (size_t start = 0; start < x.size(); start += (size_t) bs)
    {
        const int n = (int) std::min ((size_t) bs, x.size() - start);
        buf.setSize (4, n, false, false, true);
        buf.clear();
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i) buf.setSample (c, i, x[start + (size_t) i]);
        hostBypass ? p.processBlockBypassed (buf, midi) : p.processBlock (buf, midi);
        for (int i = 0; i < n; ++i)
        {
            y[start + (size_t) i] = buf.getSample (0, i);
            CHECK (buf.getSample (1, i) == buf.getSample (0, i), "canali diversi");
            if (buf.getSample (1, i) != buf.getSample (0, i)) return y;
        }
    }
    return y;
}

// Modalita' 0, 1, 2 = Zero Latency con oversampling 1x/2x/4x; 3 = Linear Phase (qualita' lpQ).
constexpr int numModes = 4, lpMode = 3;
static const char* modeName (int m) { static const char* n[] = { "ZL 1x", "ZL 2x", "ZL 4x", "Linear Phase" }; return n[m]; }

static void setMode (SpectraProcessor& p, int mode, int lpQ = 0)
{
    set (p, ids::phaseMode, mode == lpMode ? 1.0f : 0.0f);
    set (p, ids::lpQuality, (float) lpQ);
    if (mode != lpMode) set (p, ids::oversampling, (float) mode);
}

static void prepare (SpectraProcessor& p, double sr, int bs, int mode, int lpQ = 0)
{
    setMode (p, mode, lpQ);
    p.setNonRealtime (mode == lpMode); // LP: kernel sincroni, test deterministici
    p.setRateAndBufferSizeDetails (sr, bs);
    p.prepareToPlay (sr, bs);
}

static double hostRateFactor (int mode) { return mode == lpMode ? 1.0 : oversamplingFactors[mode]; }

static void extremeEq (SpectraProcessor& p)
{
    set (p, ids::band (0, "on"), 1); set (p, ids::band (0, "freq"), 300); set (p, ids::band (0, "gain"), 18); set (p, ids::band (0, "q"), 3);
    set (p, ids::band (1, "on"), 1); set (p, ids::band (1, "type"), 3); set (p, ids::band (1, "freq"), 120); set (p, ids::band (1, "slope"), 5);
    set (p, ids::band (2, "on"), 1); set (p, ids::band (2, "type"), 2); set (p, ids::band (2, "freq"), 6000); set (p, ids::band (2, "gain"), -9);
    set (p, ids::band (2, "dyn"), 1); set (p, ids::band (2, "thresh"), -60);
    // Mid / Side e stadio stereo attivi: Mix 0 % e bypass restano bit-exact anche cosi'.
    set (p, ids::band (3, "on"), 1); set (p, ids::band (3, "freq"), 2000); set (p, ids::band (3, "gain"), 12); set (p, ids::band (3, "ch"), 1);
    set (p, ids::band (4, "on"), 1); set (p, ids::band (4, "freq"), 9000); set (p, ids::band (4, "gain"), -12); set (p, ids::band (4, "ch"), 2);
    set (p, ids::monoFreq, 200); set (p, ids::stereoWidth, 180);
}

template <typename T>
static int countMismatches (const std::vector<T>& x, const std::vector<T>& y, int delay)
{
    int bad = 0;
    for (size_t i = 0; i < y.size(); ++i)
        if (y[i] != (i >= (size_t) delay ? x[i - (size_t) delay] : T (0))) ++bad;
    return bad;
}

static std::complex<double> dft (const std::vector<float>& h, double f, double sr)
{
    std::complex<double> s (0, 0);
    for (size_t n = 0; n < h.size(); ++n) s += (double) h[n] * std::polar (1.0, -2.0 * dsp::pi * f * (double) n / sr);
    return s;
}

static double db (double m) { return 20.0 * std::log10 (std::max (m, 1e-12)); }

// Elabora main + sidechain (mono, copiati su entrambi i canali) a blocchi di bs campioni.
// deltas (opzionale): guadagno dinamico della banda 0 riportato alla UI dopo ogni blocco.
static std::vector<float> runSide (SpectraProcessor& p, const std::vector<float>& x, const std::vector<float>& sc, int bs,
                                   std::vector<float>* deltas = nullptr)
{
    std::vector<float> y (x.size());
    juce::AudioBuffer<float> buf (4, bs);
    juce::MidiBuffer midi;
    for (size_t start = 0; start < x.size(); start += (size_t) bs)
    {
        const int n = (int) std::min ((size_t) bs, x.size() - start);
        buf.setSize (4, n, false, false, true);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i) { buf.setSample (c, i, x[start + (size_t) i]); buf.setSample (c + 2, i, sc[start + (size_t) i]); }
        p.processBlock (buf, midi);
        for (int i = 0; i < n; ++i) y[start + (size_t) i] = buf.getSample (0, i);
        if (deltas != nullptr) deltas->push_back (p.dynamicGainDb[0].load());
    }
    return y;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit; // message manager per i parametri
    std::mt19937 rng (3);
    std::normal_distribution<float> nd (0.0f, 0.25f);
    std::vector<float> noise (30000);
    for (auto& v : noise) v = nd (rng);
    std::vector<double> noiseD (noise.begin(), noise.end());

    // 1) Latenza e null test in ogni modalita'.
    int latency[numModes] {};
    for (int os = 0; os < numModes; ++os)
    {
        SpectraProcessor p;
        prepare (p, 44100.0, 512, os);
        latency[os] = p.getLatencySamples();
        std::printf ("%s: latenza %d campioni (%.2f ms @ 44,1 kHz), coda %.3f s\n", modeName (os), latency[os],
                     1000.0 * latency[os] / 44100.0, p.getTailLengthSeconds());
        CHECK (os == 0 ? latency[os] == 0 : latency[os] > 0, "%s: latenza %d", modeName (os), latency[os]);
        CHECK (p.eqSampleRate.load() == 44100.0 * hostRateFactor (os), "%s: eqSampleRate %g", modeName (os), p.eqSampleRate.load());
        CHECK ((os == lpMode) == (p.getTailLengthSeconds() > 0.0) && (os == lpMode) == p.linearPhaseActive.load(), "%s: coda/flag LP", modeName (os));

        struct Case { const char* name; std::function<void()> setup; bool hostBypass; };
        const Case cases[] = {
            { "mix 0",         [&] { extremeEq (p); set (p, ids::mix, 0); }, false },
            { "bypass",        [&] { extremeEq (p); set (p, ids::bypass, 1); set (p, ids::outGain, 12); }, false },
            { "bypass host",   [&] { extremeEq (p); set (p, ids::outGain, -6); }, true },
            { "bande neutre",  [&] { set (p, ids::band (4, "on"), 1); set (p, ids::band (4, "gain"), 0); }, false },
        };
        for (const auto& c : cases)
            for (int bs : { 512, 64, 1500 }) // 1500 > maxBlockSize: elaborato a pezzi
            {
                resetParams (p);
                setMode (p, os);
                c.setup();
                p.prepareToPlay (44100.0, 512);
                const int bad = countMismatches (noise, run (p, noise, bs, c.hostBypass), latency[os]);
                CHECK (bad == 0, "%s, %s, blocco %d: %d campioni diversi dal dry ritardato", modeName (os), c.name, bs, bad);
            }
        // Anche a 64 bit.
        resetParams (p);
        setMode (p, os);
        extremeEq (p); set (p, ids::mix, 0);
        p.prepareToPlay (44100.0, 512);
        CHECK (countMismatches (noiseD, run (p, noiseD, 512), latency[os]) == 0, "%s: null test double", modeName (os));
    }

    // 2) Fedelta' a 44,1 kHz: con 2x entro 0,2 dB dall'analogico fino a 20 kHz, in Linear Phase
    //    entro 0,02 dB (senza oversampling questa campana sbaglia di quasi 1 dB vicino a Nyquist).
    for (int os : { 0, 1, lpMode })
    {
        SpectraProcessor p;
        set (p, ids::band (0, "on"), 1); set (p, ids::band (0, "freq"), 16000); set (p, ids::band (0, "gain"), -9); set (p, ids::band (0, "q"), 2);
        prepare (p, 44100.0, 512, os);
        std::vector<float> imp (16384, 0.0f); imp[0] = 1.0f;
        const auto h = run (p, imp, 512);
        double worst = 0, worstF = 0;
        for (double f = 20; f <= 20000; f *= 1.02)
        {
            const double e = std::abs (db (std::abs (dft (h, f, 44100.0))) - db (dsp::analogMagnitude (dsp::FilterType::Bell, f, 16000, 2, -9, 1)));
            if (e > worst) { worst = e; worstF = f; }
        }
        std::printf ("%s: errore max vs analogico %.3f dB @ %.0f Hz\n", modeName (os), worst, worstF);
        if (os == 1)           CHECK (worst < 0.2, "2x: errore %.3f dB @ %.0f Hz", worst, worstF);
        else if (os == lpMode) CHECK (worst < 0.02, "LP: errore %.3f dB @ %.0f Hz", worst, worstF);
        else                   CHECK (worst > 0.5, "1x: errore atteso vicino a Nyquist, misurato %.3f dB", worst);
    }

    // 3) Allineamento dry/wet: con Mix 50 % la risposta misurata coincide con la curva del
    //    display (|(1-m) + m*H|, in LP |(1-m) + m*|H||). Un disallineamento anche di 1 campione
    //    creerebbe un comb.
    for (int os = 0; os < numModes; ++os)
    {
        SpectraProcessor p;
        set (p, ids::band (0, "on"), 1); set (p, ids::band (0, "freq"), 1000); set (p, ids::band (0, "gain"), 9); set (p, ids::band (0, "q"), 0.8f);
        set (p, ids::band (1, "on"), 1); set (p, ids::band (1, "type"), 3); set (p, ids::band (1, "freq"), 150); set (p, ids::band (1, "slope"), 3);
        set (p, ids::mix, 50); set (p, ids::outGain, -2);
        prepare (p, 44100.0, 512, os);
        std::vector<float> imp (16384, 0.0f); imp[0] = 1.0f;
        const auto h = run (p, imp, 512);
        const auto ep = p.params.snapshot();
        double worst = 0, worstF = 0;
        for (double f = 30; f <= 18000; f *= 1.05)
        {
            const double ui = os == lpMode ? dsp::Equalizer<numBands>::responseDbLinearPhase (ep, f, p.eqSampleRate.load())
                                           : dsp::Equalizer<numBands>::responseDb (ep, f, p.eqSampleRate.load());
            const double e = std::abs (db (std::abs (dft (h, f, 44100.0))) - ui);
            if (e > worst) { worst = e; worstF = f; }
        }
        CHECK (worst < 0.05, "%s: mix 50%% scarto display/misura %.3f dB @ %.0f Hz (dry non allineato?)", modeName (os), worst, worstF);
    }

    // 4) Cambio di modalita' a runtime (ZL -> 4x -> 2x -> LP Medium -> LP High -> ZL), come in
    //    un host: latenza aggiornata, dry riallineato. Prima con i kernel calcolati in modo
    //    sincrono (bounce offline), poi in tempo reale con il thread di lavoro.
    for (bool realtime : { false, true })
    {
        SpectraProcessor p;
        prepare (p, 48000.0, 256, 0);
        p.setNonRealtime (! realtime);
        extremeEq (p); set (p, ids::mix, 0);
        struct Step { int mode, q; };
        for (const auto st : { Step { 2, 0 }, Step { 1, 0 }, Step { lpMode, 1 }, Step { lpMode, 2 }, Step { 0, 0 } })
        {
            setMode (p, st.mode, st.q);
            p.updateProcessingMode(); // in un host lo chiama l'AsyncUpdater
            const int lat = p.getLatencySamples();
            const int expectLat = st.mode == lpMode ? dsp::LinearPhaseLayout::latency (st.q, 48000.0)
                                                    : (st.mode == 0 ? 0 : -1);
            CHECK (expectLat < 0 || lat == expectLat, "switch %s q%d: latenza %d", modeName (st.mode), st.q, lat);
            // Dissolvenza + switch (in tempo reale si aspetta il kernel dal worker).
            for (int i = 0; i < 200 && (p.activeLatencySamples.load() != lat || p.linearPhaseActive.load() != (st.mode == lpMode)
                                        || p.eqSampleRate.load() != 48000.0 * hostRateFactor (st.mode)); ++i)
            {
                run (p, std::vector<float> (2048, 0.0f), 256);
                if (realtime) std::this_thread::sleep_for (std::chrono::milliseconds (5));
            }
            run (p, noise, 256);
            CHECK (p.activeLatencySamples.load() == lat && p.eqSampleRate.load() == 48000.0 * hostRateFactor (st.mode)
                   && p.linearPhaseActive.load() == (st.mode == lpMode),
                   "switch %s (%s): modalita' non attivata", modeName (st.mode), realtime ? "tempo reale" : "offline");
            const auto y = run (p, noise, 256);
            int bad = 0;
            for (size_t i = (size_t) lat; i < y.size(); ++i) if (y[i] != noise[i - (size_t) lat]) ++bad;
            // I primi lat campioni vengono dalla coda del blocco precedente: si confronta da lat in poi.
            CHECK (bad == 0, "switch %s q%d: %d campioni non allineati", modeName (st.mode), st.q, bad);
        }
    }

    // 5) Linear Phase in tempo reale: un cambio di guadagno arriva dal thread di lavoro
    //    (crossfade), senza ricalcoli sul thread audio.
    {
        SpectraProcessor p;
        set (p, ids::band (0, "on"), 1); set (p, ids::band (0, "freq"), 1000); set (p, ids::band (0, "gain"), 0);
        prepare (p, 48000.0, 512, lpMode, 1);
        p.setNonRealtime (false);
        set (p, ids::band (0, "gain"), -12);
        // 85 periodi esatti in 4096 campioni: seno continuo ripetendo il blocco.
        std::vector<float> x (4096);
        const double fs = 85.0 * 48000.0 / 4096.0;
        for (size_t i = 0; i < x.size(); ++i) x[i] = 0.25f * (float) std::sin (2.0 * dsp::pi * fs * (double) i / 48000.0);
        const double expect = db (0.25) + dsp::Equalizer<numBands>::responseDbLinearPhase (p.params.snapshot(), fs, 48000.0);
        double level = 0;
        for (int i = 0; i < 300; ++i)
        {
            const auto y = run (p, x, 512);
            float pk = 0; for (float v : y) pk = std::max (pk, std::abs (v));
            level = db (pk);
            if (i > 2 && std::abs (level - expect) < 0.02) break;
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        CHECK (std::abs (level - expect) < 0.02, "LP tempo reale: livello %.2f dB, attesi %.2f dB", level, expect);
    }

    // 6) Sidechain per banda, in ogni modalita' (ZL 1x/2x/4x con sidechain sovracampionato,
    //    Linear Phase): a) il sidechain non entra mai nell'uscita (main muto => uscita zero,
    //    mentre la banda si muove davvero); b) allineamento: un transiente sul sidechain muove
    //    il guadagno nello stesso istante (+-1 sotto-blocco) dello stesso segnale come interno.
    {
        std::vector<float> burst (40000, 0.0f);
        for (size_t i = 16000; i < 30000; ++i) burst[i] = 0.5f * (float) std::sin (2.0 * dsp::pi * 1000.0 * (double) i / 48000.0);
        const std::vector<float> silence (burst.size(), 0.0f);
        auto firstBelow = [] (const std::vector<float>& d) { for (size_t i = 0; i < d.size(); ++i) if (d[i] < -1.0f) return (long) i; return -1L; };
        for (int os = 0; os < numModes; ++os)
        {
            auto setup = [&] (SpectraProcessor& p, bool sc)
            {
                set (p, ids::band (0, "on"), 1); set (p, ids::band (0, "freq"), 1000); set (p, ids::band (0, "gain"), 6);
                set (p, ids::band (0, "dyn"), 1); set (p, ids::band (0, "thresh"), -40); set (p, ids::band (0, "dyn_range"), -12);
                set (p, ids::band (0, "attack"), 2); set (p, ids::band (0, "release"), 50);
                set (p, ids::band (0, "dyn_src"), sc ? 1.0f : 0.0f);
                prepare (p, 48000.0, 16, os, 0);
            };
            {
                SpectraProcessor p; setup (p, true);
                std::vector<float> loud (burst.size());
                for (size_t i = 0; i < loud.size(); ++i) loud[i] = noise[i % noise.size()] * 3.0f;
                const auto y = runSide (p, silence, loud, 512);
                float peak = 0; for (float v : y) peak = std::max (peak, std::abs (v));
                CHECK (peak == 0.0f && p.dynamicGainDb[0].load() < -3.0f, "%s: sidechain nell'uscita (picco %g) o detector fermo (%.2f)",
                       modeName (os), (double) peak, (double) p.dynamicGainDb[0].load());
            }
            std::vector<float> dInt, dSc;
            { SpectraProcessor p; setup (p, false); runSide (p, burst, silence, 16, &dInt); }
            { SpectraProcessor p; setup (p, true);  runSide (p, silence, burst, 16, &dSc); }
            const long a = firstBelow (dInt), c = firstBelow (dSc);
            CHECK (a > 0 && c > 0 && std::abs (a - c) <= 1, "%s allineamento sidechain: INT al blocco %ld, SC al blocco %ld", modeName (os), a, c);
        }
    }

    // 7) Benvenuto: preferenza GLOBALE in un file utente (non nello stato del plugin), letta e
    //    scritta solo sul thread UI. Overlay senza editor ne' finestre (gira anche headless).
    {
        using namespace spectra::ui;
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("spectra_welcome_test");
        dir.deleteRecursively();
        const auto file = dir.getChildFile ("Spectra.settings");
        WelcomePrefs::setFileOverrideForTesting (file);
        CHECK (WelcomePrefs::getFile() == file, "override del file preferenze");
        {
            WelcomePrefs::setFileOverrideForTesting ({});
            const auto def = WelcomePrefs::getFile();
            CHECK (def.getFileName() == "Spectra.settings" && def.getParentDirectory().getFileName() == "SinnerboyGG",
                   "file preferenze predefinito: %s", def.getFullPathName().toRawUTF8());
            WelcomePrefs::setFileOverrideForTesting (file);
        }
        auto readKey = [&] (const char* key) { juce::PropertiesFile pf (file, {}); return pf.getValue (key); };

        // a) Preferenza assente: il riquadro compare; aprirlo non scrive nulla.
        {
            WelcomeOverlay w;
            w.setSize (1240, 720);
            w.showIfWanted();
            CHECK (w.isVisible() && ! w.dontShowToggle().getToggleState(), "senza preferenza il benvenuto deve comparire");
            CHECK (! file.exists(), "l'apertura non deve scrivere il file");
            auto img = w.createComponentSnapshot (w.getLocalBounds()); // disegno headless senza errori
            CHECK (img.isValid(), "snapshot del benvenuto");
            w.close(); // chiusura senza spunta
            CHECK (! w.isVisible(), "Inizia/X chiude il riquadro");
        }
        // b) Chiuso senza spunta: ricompare alla prossima apertura.
        {
            WelcomeOverlay w;
            w.showIfWanted();
            CHECK (w.isVisible(), "chiuso senza spunta: deve ricomparire");
            w.dontShowToggle().setToggleState (true, juce::sendNotification);
            w.close();
        }
        // c) Spuntato e chiuso: il file contiene showWelcome=0 e alla riapertura non compare.
        CHECK (readKey (WelcomePrefs::keyShow) == "0", "showWelcome nel file: '%s'", readKey (WelcomePrefs::keyShow).toRawUTF8());
        {
            WelcomeOverlay w;
            w.showIfWanted();
            CHECK (! w.isVisible(), "con 'Non mostrare piu'' non deve comparire");
            // Pulsante "?": riapre, la checkbox mostra lo stato attuale, la preferenza non cambia.
            w.open();
            CHECK (w.isVisible() && w.dontShowToggle().getToggleState(), "riapertura con '?'");
            CHECK (readKey (WelcomePrefs::keyShow) == "0", "riaprire non deve modificare la preferenza");
            w.close();
            CHECK (! WelcomePrefs::getShowWelcome(), "preferenza invariata dopo la chiusura");
        }
        // d) Nessun accesso al file fuori dal thread UI (letture = default, scritture ignorate),
        //    e l'audio non lo tocca mai.
        file.deleteFile();
        {
            bool showRead = false;
            std::thread t ([&]
            {
                WelcomePrefs::setShowWelcome (false);
                WelcomePrefs::setLanguage (WelcomeLang::it);
                showRead = WelcomePrefs::getShowWelcome();
            });
            t.join();
            CHECK (showRead && ! file.exists(), "accesso al file preferenze da un thread non UI");
            SpectraProcessor p;
            p.setRateAndBufferSizeDetails (48000.0, 512);
            p.prepareToPlay (48000.0, 512);
            std::vector<float> x (48000, 0.1f);
            run (p, x, 512);
            CHECK (! file.exists(), "l'elaborazione audio non deve toccare il file preferenze");
        }
        // e) Lingua: con la preferenza assente quella del sistema; il cambio aggiorna subito il
        //    testo e viene ricordato alla riapertura.
        CHECK (WelcomePrefs::languageFromSystem ("it-IT") == WelcomeLang::it && WelcomePrefs::languageFromSystem ("it") == WelcomeLang::it
               && WelcomePrefs::languageFromSystem ("en-US") == WelcomeLang::en && WelcomePrefs::languageFromSystem ("de-DE") == WelcomeLang::en,
               "lingua dal sistema");
        {
            WelcomeOverlay w;
            w.showIfWanted();
            const auto sys = WelcomePrefs::languageFromSystem (juce::SystemStats::getDisplayLanguage());
            CHECK (w.getLanguage() == sys, "lingua iniziale = lingua di sistema");
            w.chooseLanguage (WelcomeLang::it);
            CHECK (w.getPlainText().startsWith ("Benvenuto in Spectra") && w.getPlainText().contains ("Non mostrare pi"), "testo italiano");
            w.chooseLanguage (WelcomeLang::en);
            CHECK (w.getPlainText().startsWith ("Welcome to Spectra") && w.getPlainText().contains ("Don't show again")
                   && w.getPlainText().contains ("Get started"), "testo inglese");
            CHECK (readKey (WelcomePrefs::keyLang) == "en", "welcomeLang salvato");
            w.chooseLanguage (WelcomeLang::it);
        }
        {
            WelcomeOverlay w;
            w.showIfWanted();
            CHECK (w.getLanguage() == WelcomeLang::it && readKey (WelcomePrefs::keyLang) == "it", "lingua ricordata alla riapertura");
            CHECK (w.isVisible(), "la sola scelta della lingua non nasconde il benvenuto");
        }
        WelcomePrefs::setFileOverrideForTesting ({});
        dir.deleteRecursively();
    }

    std::printf (failures == 0 ? "All plugin tests passed\n" : "%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
