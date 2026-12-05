// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
// Test DSP senza framework: compilano in pochi secondi, nessuna dipendenza JUCE.
#include "dsp/Equalizer.h"
#include "dsp/DryWetMixer.h"
#include "dsp/LinearPhaseEngine.h"
#include <memory>
#include <mutex>
#include <thread>
#include <random>
#include <cstdio>
#include "reference/LinearPhaseEngine.h"
#include <vector>

using namespace spectra::dsp;
static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; std::printf ("FAIL %s:%d: ", __FILE__, __LINE__); std::printf (__VA_ARGS__); std::printf ("\n"); } } while (0)

constexpr int N = 4;

// Catena completa come nel plugin: EQ (wet) + DryWetMixer (Mix, bypass, guadagno, dry ritardato).
// delay simula la latenza di una modalita' (il wet qui non e' ritardato: conta solo il dry).
static std::vector<double> runChain (const EqParams<N>& p, std::vector<double> x, double sr, int delay = 0, int block = 64)
{
    Equalizer<N> eq;
    eq.setParams (p);
    eq.prepare (sr);
    DryWetMixer mixer;
    const MixParams mp { p.mixPercent * 0.01, p.outputGainDb, p.bypass };
    mixer.prepare (sr, std::max (delay, 1), mp);
    mixer.setDelay (delay);
    std::vector<double> dry (x);
    for (size_t start = 0; start < x.size(); start += (size_t) block)
    {
        const int n = (int) std::min ((size_t) block, x.size() - start);
        double* wet[] = { x.data() + start };
        const double* d[] = { dry.data() + start };
        eq.process (wet, 1, n);
        mixer.process (d, wet, 1, n, mp, eq.isIdentity());
    }
    return x;
}

static std::vector<double> impulseResponse (const EqParams<N>& p, int len, double sr)
{
    std::vector<double> buf ((size_t) len, 0.0);
    buf[0] = 1.0;
    return runChain (p, buf, sr);
}

static std::complex<double> measured (const std::vector<double>& h, double f, double sr)
{
    std::complex<double> s (0, 0);
    for (size_t n = 0; n < h.size(); ++n) s += h[n] * std::polar (1.0, -2.0 * pi * f * (double) n / sr);
    return s;
}

static double measuredDb (const std::vector<double>& h, double f, double sr)
{
    double re = 0, im = 0;
    for (size_t n = 0; n < h.size(); ++n)
    {
        const double w = 2.0 * pi * f * (double) n / sr;
        re += h[n] * std::cos (w);
        im -= h[n] * std::sin (w);
    }
    return 10.0 * std::log10 (re * re + im * im);
}

static EqParams<N> single (BandParams b) { EqParams<N> p; p.bands[0] = b; p.bands[0].on = true; return p; }
static double db (double m) { return 20.0 * std::log10 (m); }


// --- Linear Phase -------------------------------------------------------------------------
using Lp = LinearPhaseEngine<N>;

static std::unique_ptr<Lp> makeLp (const EqParams<N>& p, int quality, double sr)
{
    auto lp = std::make_unique<Lp>();
    lp->prepare (sr, quality, p);
    lp->setOffline (true); // kernel sincroni: test deterministici
    return lp;
}

static std::vector<double> runLp (Lp& lp, std::vector<double> x, int block = 64)
{
    for (size_t start = 0; start < x.size(); start += (size_t) block)
    {
        const int n = (int) std::min ((size_t) block, x.size() - start);
        double* ch[] = { x.data() + start };
        lp.process (ch, 1, n);
    }
    return x;
}

// Catena Linear Phase completa: motore + mixer con il dry ritardato della latenza.
static std::vector<double> runChainLp (const EqParams<N>& p, std::vector<double> x, int quality, double sr, int block = 64)
{
    auto lp = makeLp (p, quality, sr);
    DryWetMixer mixer;
    const MixParams mp { p.mixPercent * 0.01, p.outputGainDb, p.bypass };
    mixer.prepare (sr, lp->getLatency(), mp);
    mixer.setDelay (lp->getLatency());
    std::vector<double> dry (x);
    for (size_t start = 0; start < x.size(); start += (size_t) block)
    {
        const int n = (int) std::min ((size_t) block, x.size() - start);
        double* wet[] = { x.data() + start };
        const double* d[] = { dry.data() + start };
        lp->setParams (p);
        lp->process (wet, 1, n);
        mixer.process (d, wet, 1, n, mp, lp->isIdentity());
    }
    return x;
}

static double sineLevelDb (const std::vector<double>& y, size_t from, size_t to)
{
    double peak = 0;
    for (size_t i = from; i < to; ++i) peak = std::max (peak, std::abs (y[i]));
    return 20.0 * std::log10 (std::max (peak, 1e-12));
}

static std::vector<double> sine (double f, double amp, size_t len, double sr)
{
    std::vector<double> x (len);
    for (size_t i = 0; i < len; ++i) x[i] = amp * std::sin (2.0 * pi * f * (double) i / sr);
    return x;
}

// --- Sidechain per banda -----------------------------------------------------------------
// Elabora x (mono) con il sidechain sc (mono, o nessuno se vuoto) in blocchi; switchAt >= 0:
// a quel campione la sorgente della banda 0 passa a "toSidechain" (anche a meta' blocco).
template <typename Engine>
static std::vector<double> runSc (Engine& e, EqParams<N> p, std::vector<double> x, const std::vector<double>& sc, int block,
                                  std::vector<double>* deltas = nullptr, long switchAt = -1, bool toSidechain = false)
{
    for (size_t start = 0; start < x.size();)
    {
        size_t n = std::min ((size_t) block, x.size() - start);
        if (switchAt > (long) start && switchAt < (long) (start + n)) n = (size_t) switchAt - start; // spezza il blocco
        if (switchAt >= 0 && (long) start >= switchAt) p.bands[0].sidechain = toSidechain;
        e.setParams (p);
        double* ch[] = { x.data() + start };
        const double* s[] = { sc.empty() ? nullptr : sc.data() + start };
        e.process (ch, 1, (int) n, sc.empty() ? nullptr : s, sc.empty() ? 0 : 1);
        if (deltas != nullptr) deltas->push_back (e.dynamicDeltaDb (0));
        start += n;
    }
    return x;
}

static std::vector<double> noiseSignal (double amp, size_t len, unsigned seed)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<double> u (-amp, amp);
    std::vector<double> x (len);
    for (auto& v : x) v = u (rng);
    return x;
}

// --- Stereo / Mid / Side, Mono Maker, Width ------------------------------------------------
namespace s3 = spectra::dsp_s3;

// Parametri equivalenti per il motore di riferimento della sessione 3 (senza canale ne' stadio stereo).
static s3::EqParams<N> toS3 (const EqParams<N>& p)
{
    s3::EqParams<N> q;
    q.outputGainDb = p.outputGainDb; q.mixPercent = p.mixPercent; q.bypass = p.bypass;
    for (int i = 0; i < N; ++i)
    {
        const auto& a = p.bands[(size_t) i];
        auto& b = q.bands[(size_t) i];
        b.on = a.on; b.type = a.type; b.freqHz = a.freqHz; b.gainDb = a.gainDb; b.q = a.q; b.slopeIndex = a.slopeIndex;
        b.dynamic = a.dynamic; b.dynRangeDb = a.dynRangeDb; b.thresholdDb = a.thresholdDb;
        b.attackMs = a.attackMs; b.releaseMs = a.releaseMs; b.sidechain = a.sidechain;
    }
    return q;
}

template <typename T> struct StereoBuf { std::vector<T> l, r; };

// Elabora un segnale stereo a blocchi: p1 nella prima meta', p2 nella seconda (automazione).
// sc (opzionale): sidechain stereo (stesso segnale sui due canali).
template <typename Engine, typename P, typename T>
static void runStereo (Engine& e, const P& p1, const P& p2, StereoBuf<T>& x, const std::vector<double>* sc = nullptr, int block = 64)
{
    const size_t len = x.l.size();
    for (size_t start = 0; start < len; start += (size_t) block)
    {
        const int n = (int) std::min ((size_t) block, len - start);
        e.setParams (start < len / 2 ? p1 : p2);
        T* ch[] = { x.l.data() + start, x.r.data() + start };
        if (sc != nullptr)
        {
            const double* s[] = { sc->data() + start, sc->data() + start };
            e.process (ch, 2, n, s, 2);
        }
        else
        {
            e.process (ch, 2, n);
        }
    }
}

template <typename Engine, typename P, typename T>
static StereoBuf<T> stereo (Engine& e, const P& p, StereoBuf<T> x, int block = 64) { runStereo (e, p, p, x, nullptr, block); return x; }

static StereoBuf<double> stereoNoise (double amp, size_t len, unsigned seed)
{
    return { noiseSignal (amp, len, seed), noiseSignal (amp, len, seed + 1000) };
}
static StereoBuf<double> midSignal (const std::vector<double>& x) { return { x, x }; }
static StereoBuf<double> sideSignal (const std::vector<double>& x)
{
    StereoBuf<double> s { x, x };
    for (auto& v : s.r) v = -v;
    return s;
}
static std::vector<double> sideOf (const StereoBuf<double>& x)
{
    std::vector<double> s (x.l.size());
    for (size_t i = 0; i < s.size(); ++i) s[i] = 0.5 * (x.l[i] - x.r[i]);
    return s;
}
// Identita' campione per campione (== : +0 e -0 sono lo stesso campione).
template <typename T>
static bool sameBits (const std::vector<T>& a, const std::vector<T>& b)
{
    return a.size() == b.size() && std::equal (a.begin(), a.end(), b.begin());
}
static double maxAbsDiff (const std::vector<double>& a, const std::vector<double>& b, size_t offB = 0)
{
    double m = 0;
    for (size_t i = 0; i + offB < b.size() && i < a.size(); ++i) m = std::max (m, std::abs (a[i] - b[i + offB]));
    return m;
}

int main()
{
    // 1) Bande spente o neutre (gain 0) => identita' bit-exact.
    for (bool on : { false, true })
    {
        EqParams<N> p; p.bands[0].on = on;
        auto h = impulseResponse (p, 256, 48000.0);
        CHECK (h[0] == 1.0, "identity h[0]=%g", h[0]);
        for (size_t i = 1; i < h.size(); ++i) CHECK (h[i] == 0.0, "identity h[%zu]=%g", i, h[i]);
    }

    // 2) Ogni tipo e pendenza: zero latenza + risposta UI == risposta misurata (struttura SVF esatta).
    const double freqs[] = { 30, 100, 440, 1000, 3000, 9000, 16000 };
    for (int t = 0; t < numFilterTypes; ++t)
        for (int sl : { 0, 1, 3, 7 })
        {
            const auto p = single ({ true, (FilterType) t, 1000.0f, 9.0f, 1.5f, sl });
            auto h = impulseResponse (p, 1 << 15, 48000.0);
            CHECK (std::abs (h[0]) > 1e-9 || t == (int) FilterType::HighCut, "type %d: h[0]=%g (latenza?)", t, h[0]);
            for (double f : freqs)
            {
                const double ui = Equalizer<N>::responseDb (p, f, 48000.0), me = measuredDb (h, f, 48000.0);
                if (ui > -80.0) CHECK (std::abs (ui - me) < 0.05, "type %d slope %d f=%g: ui=%.3f measured=%.3f", t, sl, f, ui, me);
            }
        }

    // 3) Fedelta' analogica fino a Nyquist (niente "cramping"), anche a 44.1 kHz.
    struct Case { FilterType t; double f0, q, g; int slope; double sr, tol; };
    const Case cases[] = {
        { FilterType::Bell,      1000, 1.0,  12, 1, 44100, 0.05 },
        { FilterType::Bell,     16000, 2.0,  -9, 1, 44100, 0.9  },  // bilineare classica: > 6 dB
        { FilterType::Bell,     12000, 0.7,   6, 1, 48000, 0.6  },
        { FilterType::HighShelf, 10000, 0.7,  6, 1, 44100, 0.3  },
        { FilterType::LowShelf,    80, 0.7, -8, 1, 44100, 0.05 },
        { FilterType::LowCut,      80, 0.7,  0, 5, 48000, 0.2  },
        { FilterType::HighCut,   8000, 0.7,  0, 3, 48000, 2.0  },  // errore solo sotto i -25 dB, vicino a Nyquist
    };
    for (const auto& c : cases)
    {
        const auto d = designBand (c.t, c.f0, c.q, c.g, c.slope, c.sr);
        double worst = 0, worstF = 0;
        for (double f = 20; f < 0.95 * c.sr / 2; f *= 1.02)
        {
            const double a = db (analogMagnitude (c.t, f, c.f0, c.q, c.g, c.slope));
            if (a < -30) continue; // banda attenuata: irrilevante
            const double e = std::abs (db (d.magnitude (2 * pi * f / c.sr)) - a);
            if (e > worst) { worst = e; worstF = f; }
        }
        CHECK (worst < c.tol, "analog match type %d f0=%g: errore max %.3f dB @ %.0f Hz", (int) c.t, c.f0, worst, worstF);
    }

    // 4) Pendenze: Low Cut 48 dB/ott => ~-48 dB un'ottava sotto, -3 dB alla frequenza di taglio.
    {
        const auto d = designBand (FilterType::LowCut, 200, 0.7071, 0, 5, 48000);
        const double atFc = db (d.magnitude (2 * pi * 200 / 48000)), oct = db (d.magnitude (2 * pi * 100 / 48000));
        CHECK (std::abs (atFc + 3.01) < 0.2, "lowcut @fc = %.2f dB", atFc);
        CHECK (oct < -44 && oct > -50, "lowcut 1 ott sotto = %.2f dB", oct);
    }

    // 5) Bypass => uscita identica all'ingresso anche con EQ estremo.
    {
        auto p = single ({ true, FilterType::Bell, 200.0f, 18.0f, 4.0f });
        p.bypass = true; p.outputGainDb = 12.0f;
        auto h = impulseResponse (p, 512, 48000.0);
        CHECK (h[0] == 1.0, "bypass h[0]=%g", h[0]);
        for (size_t i = 1; i < h.size(); ++i) CHECK (h[i] == 0.0, "bypass h[%zu]=%g", i, h[i]);
    }

    // 6) EQ dinamico: sinusoide 1 kHz a -6 dBFS, soglia -40, range -12 => ~-12 dB a regime.
    {
        BandParams b { true, FilterType::Bell, 1000.0f, 0.0f, 1.0f };
        b.dynamic = true; b.thresholdDb = -40.0f; b.dynRangeDb = -12.0f; b.attackMs = 5; b.releaseMs = 50;
        Equalizer<N> eq; eq.setParams (single (b)); eq.prepare (48000.0);
        std::vector<double> x (48000);
        for (size_t i = 0; i < x.size(); ++i) x[i] = 0.5 * std::sin (2 * pi * 1000.0 * (double) i / 48000.0);
        auto y = x; double* ch[] = { y.data() };
        eq.process (ch, 1, (int) y.size());
        double ex = 0, ey = 0;
        for (size_t i = 24000; i < x.size(); ++i) { ex += x[i] * x[i]; ey += y[i] * y[i]; }
        const double change = 10 * std::log10 (ey / ex);
        CHECK (std::abs (change + 12.0) < 0.7, "dinamico: variazione %.2f dB (atteso -12)", change);
        CHECK (std::abs (eq.dynamicDeltaDb (0) + 12.0) < 0.5, "dinamico: delta riportato %.2f", eq.dynamicDeltaDb (0));
    }

    // 7) Null test: Mix 0 %, bypass, bande neutre => uscita IDENTICA all'ingresso ritardato,
    //    campione per campione, per ogni latenza (0 = Zero Latency, altre = modalita' con latenza).
    {
        std::mt19937 rng (7);
        std::normal_distribution<double> nd (0.0, 0.3);
        std::vector<double> x (20000);
        for (auto& v : x) v = nd (rng);
        auto extreme = single ({ true, FilterType::Bell, 300.0f, 18.0f, 3.0f });
        extreme.bands[1] = { true, FilterType::LowCut, 120.0f, 0.0f, 0.7f, 5 };
        extreme.bands[2] = { true, FilterType::HighShelf, 6000.0f, -9.0f, 0.7f };
        extreme.bands[2].dynamic = true; extreme.bands[2].thresholdDb = -60.0f;
        auto mix0 = extreme; mix0.mixPercent = 0.0f;
        auto byp = extreme; byp.bypass = true; byp.outputGainDb = 12.0f;
        EqParams<N> neutral; neutral.bands[0].on = true; neutral.bands[3] = { true, FilterType::Bell, 2000.0f, 0.0f, 4.0f };
        struct NullCase { const char* name; EqParams<N> p; };
        for (int delay : { 0, 1, 37, 161, 403 })
            for (const auto& c : { NullCase { "mix 0", mix0 }, NullCase { "bypass", byp }, NullCase { "neutre", neutral } })
                for (int block : { 1, 64, 517 })
                {
                    const auto y = runChain (c.p, x, 48000.0, delay, block);
                    int bad = 0;
                    for (size_t i = 0; i < y.size(); ++i)
                        if (y[i] != (i >= (size_t) delay ? x[i - (size_t) delay] : 0.0)) ++bad;
                    CHECK (bad == 0, "null test %s, ritardo %d, blocco %d: %d campioni diversi", c.name, delay, block, bad);
                }
    }

    // 8) Mix: la curva del display (|(1-m) + m*H|, interazione di fase inclusa) coincide con
    //    la risposta misurata, ed e' diversa dalla semplice media dei moduli.
    for (float mix : { 25.0f, 50.0f, 80.0f })
    {
        auto p = single ({ true, FilterType::Bell, 1000.0f, 12.0f, 0.7f });
        p.bands[1] = { true, FilterType::LowCut, 200.0f, 0.0f, 0.7f, 3 };
        p.mixPercent = mix; p.outputGainDb = -3.0f;
        const auto h = impulseResponse (p, 1 << 15, 48000.0);
        for (double f : { 60.0, 150.0, 220.0, 700.0, 1000.0, 3000.0, 12000.0 })
        {
            const double ui = Equalizer<N>::responseDb (p, f, 48000.0), me = db (std::abs (measured (h, f, 48000.0)));
            CHECK (std::abs (ui - me) < 0.05, "mix %.0f%% f=%g: ui=%.3f misurato=%.3f", mix, f, ui, me);
        }
        // Al taglio del Low Cut (fase ~ -180 gradi a 200 Hz per 24 dB/ott) la somma dry+wet si cancella parzialmente.
        const double m = mix * 0.01;
        auto full = p; full.mixPercent = 100.0f;
        const double wetMag = std::pow (10.0, (Equalizer<N>::responseDb (full, 200.0, 48000.0) + 3.0) / 20.0);
        const double naive = db ((1 - m) + m * wetMag) - 3.0;
        const double real = Equalizer<N>::responseDb (p, 200.0, 48000.0);
        CHECK (std::abs (real - naive) > 0.5, "mix %.0f%%: curva reale %.2f dB troppo vicina alla media %.2f dB", mix, real, naive);
    }

    // 9) Base dell'oversampling 2x: a 88,2 kHz i filtri seguono l'analogico entro 0,2 dB fino a 20 kHz
    //    (a 44,1 kHz senza oversampling l'errore arriva a ~0,8 dB vicino a Nyquist).
    {
        const Case osCases[] = {
            { FilterType::Bell,      16000, 2.0,  -9, 1, 88200, 0.2 },
            { FilterType::Bell,      12000, 0.7,   6, 1, 88200, 0.25 }, // campana larga: 0,21 dB a 19,96 kHz
            { FilterType::HighShelf, 10000, 0.7,   6, 1, 88200, 0.2 },
            { FilterType::Bell,      19000, 4.0,  12, 1, 88200, 0.2 },
        };
        for (const auto& c : osCases)
        {
            const auto d = designBand (c.t, c.f0, c.q, c.g, c.slope, c.sr);
            double worst = 0, worstF = 0;
            for (double f = 20; f <= 20000; f *= 1.01)
            {
                const double e = std::abs (db (d.magnitude (2 * pi * f / c.sr)) - db (analogMagnitude (c.t, f, c.f0, c.q, c.g, c.slope)));
                if (e > worst) { worst = e; worstF = f; }
            }
            CHECK (worst < c.tol, "2x: type %d f0=%g errore max %.3f dB @ %.0f Hz", (int) c.t, c.f0, worst, worstF);
        }
    }


    // 10) FFT reale: inverse(forward(x)) == x e coincidenza con la DFT diretta.
    {
        RealFft f; f.prepare (64);
        std::mt19937 rng (11);
        std::normal_distribution<double> nd;
        std::vector<double> x (64), re (33), im (33), y (64);
        for (auto& v : x) v = nd (rng);
        f.forward (x.data(), re.data(), im.data());
        double err = 0;
        for (int k = 0; k <= 32; ++k)
        {
            std::complex<double> d (0, 0);
            for (int n = 0; n < 64; ++n) d += x[(size_t) n] * std::polar (1.0, -2.0 * pi * k * n / 64.0);
            err = std::max (err, std::abs (d - std::complex<double> (re[(size_t) k], im[(size_t) k])));
        }
        f.inverse (re.data(), im.data(), y.data());
        for (int n = 0; n < 64; ++n) err = std::max (err, std::abs (y[(size_t) n] - x[(size_t) n]));
        CHECK (err < 1e-12, "FFT: errore %g", err);
    }

    // 11) Linear Phase: latenza dichiarata = ritardo reale; bande neutre = impulso ritardato.
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (int q = 0; q < LinearPhaseLayout::numQualities; ++q)
        {
            EqParams<N> neutral; neutral.bands[0] = { true, FilterType::Bell, 1000.0f, 0.0f, 1.0f };
            auto lp = makeLp (neutral, q, sr);
            const int lat = lp->getLatency();
            CHECK (lat == LinearPhaseLayout::latency (q, sr), "LP q%d: latenza %d", q, lat);
            CHECK (lp->isIdentity(), "LP q%d: bande neutre non riconosciute come identita'", q);
            std::vector<double> imp ((size_t) lat * 2 + 64, 0.0); imp[0] = 1.0;
            const auto h = runLp (*lp, imp, 128);
            double off = 0;
            for (size_t i = 0; i < h.size(); ++i) if ((int) i != lat) off = std::max (off, std::abs (h[i]));
            CHECK (std::abs (h[(size_t) lat] - 1.0) < 1e-12 && off < 1e-12, "LP q%d sr %g: impulso h[lat]=%.15f, resto %g", q, sr, h[(size_t) lat], off);
        }
    std::printf ("Linear Phase @ 48 kHz: latenza Low %.1f ms, Medium %.1f ms, High %.1f ms, Max %.1f ms\n",
                 1000.0 * LinearPhaseLayout::latency (0, 48000) / 48000, 1000.0 * LinearPhaseLayout::latency (1, 48000) / 48000,
                 1000.0 * LinearPhaseLayout::latency (2, 48000) / 48000, 1000.0 * LinearPhaseLayout::latency (3, 48000) / 48000);

    // 12) Kernel: simmetrico attorno al centro (fase lineare esatta), nullo fuori dalla sua lunghezza.
    EqParams<N> lpEq = single ({ true, FilterType::Bell, 1000.0f, 12.0f, 1.0f });
    lpEq.bands[1] = { true, FilterType::LowCut, 60.0f, 0.0f, 0.7f, 3 };
    lpEq.bands[2] = { true, FilterType::HighShelf, 8000.0f, -6.0f, 0.7f };
    lpEq.bands[3] = { true, FilterType::Bell, 16000.0f, -9.0f, 2.0f };
    for (int q = 0; q < LinearPhaseLayout::numQualities; ++q)
    {
        auto lp = makeLp (lpEq, q, 48000.0);
        const int lat = lp->getLatency(), c = LinearPhaseLayout::kernelCentre (q, 48000.0);
        std::vector<double> imp ((size_t) lat * 2 + 64, 0.0); imp[0] = 1.0;
        const auto h = runLp (*lp, imp, 100);
        double peak = 0, asym = 0, outside = 0;
        for (double v : h) peak = std::max (peak, std::abs (v));
        for (int m = 1; m <= c; ++m) asym = std::max (asym, std::abs (h[(size_t) (lat + m)] - h[(size_t) (lat - m)]));
        for (size_t i = 0; i < h.size(); ++i)
            if (std::abs ((int) i - lat) > c) outside = std::max (outside, std::abs (h[i]));
        CHECK (asym < 1e-12 * peak, "LP q%d: kernel non simmetrico (%g)", q, asym / peak);
        CHECK (outside < 1e-12 * peak, "LP q%d: energia fuori dal kernel (%g)", q, outside / peak);
    }

    // 13) Fedelta' Linear Phase: risposta misurata vs prototipo analogico ideale (anche vicino
    //     a Nyquist, dove la fase minima non arriva senza oversampling) e fase lineare pura.
    {
        struct LpCase { FilterType t; double f0, q, g; int slope; double sr; int quality; double fMin, tol; };
        const LpCase lpCases[] = {
            { FilterType::Bell,      1000, 1.0,  12, 1, 48000, 1,   40, 0.02 },
            { FilterType::Bell,     16000, 2.0,  -9, 1, 44100, 1,   40, 0.02 }, // fase minima: ~0,8 dB qui
            { FilterType::HighShelf, 10000, 0.7,  6, 1, 44100, 0,   40, 0.02 },
            { FilterType::Bell,       200, 4.0,   9, 1, 48000, 1,   20, 0.15 }, // Medium: campana stretta in basso
            { FilterType::Bell,       200, 4.0,   9, 1, 48000, 2,   20, 0.01 },
            { FilterType::Bell,       500, 4.0,   9, 1, 48000, 1,   20, 0.01 },
            { FilterType::LowShelf,    80, 0.7, -8, 1, 48000, 1,   20, 0.01 },
            { FilterType::LowCut,      80, 0.7,  0, 5, 48000, 2,   20, 0.2  }, // 48 dB/ott fino a -60 dB: serve High
            { FilterType::HighCut,   8000, 0.7,  0, 3, 48000, 1,   20, 0.01 },
            { FilterType::Bell,        60, 2.0,   6, 1, 48000, 0,   20, 1.2  }, // Low: risoluzione limitata in basso
            { FilterType::Bell,        60, 2.0,   6, 1, 48000, 3,   20, 0.01 }, // Max: risolve anche qui
        };
        for (const auto& c : lpCases)
        {
            const auto p = single ({ true, c.t, (float) c.f0, (float) c.g, (float) c.q, c.slope });
            auto lp = makeLp (p, c.quality, c.sr);
            const int lat = lp->getLatency();
            std::vector<double> imp ((size_t) lat * 2 + 64, 0.0); imp[0] = 1.0;
            const auto h = runLp (*lp, imp, 512);
            double worst = 0, worstF = 0, worstPh = 0;
            for (double f = c.fMin; f <= 20000; f *= 1.02)
            {
                const double a = Equalizer<N>::responseDbLinearPhase (p, f, c.sr);
                if (a < -60) continue;
                const auto H = measured (h, f, c.sr) * std::polar (1.0, 2.0 * pi * f * lat / c.sr); // toglie il ritardo puro
                const double e = std::abs (db (std::abs (H)) - a);
                if (e > worst) { worst = e; worstF = f; }
                worstPh = std::max (worstPh, std::abs (std::arg (H)));
            }
            CHECK (worst < c.tol, "LP fedelta' type %d f0=%g q%d: errore %.3f dB @ %.0f Hz", (int) c.t, c.f0, c.quality, worst, worstF);
            CHECK (worstPh < 1e-6, "LP fase type %d f0=%g: scarto di fase %g rad", (int) c.t, c.f0, worstPh);
        }
    }

    // 14) Linear Phase + Mix: la curva del display |(1-m) + m*|H|| coincide con la misura
    //     (dry e wet allineati: nessun comb); null test bit-exact come in Zero Latency.
    {
        auto p = lpEq; p.mixPercent = 40.0f; p.outputGainDb = -2.0f;
        const int lat = LinearPhaseLayout::latency (1, 48000.0);
        std::vector<double> imp ((size_t) lat * 2 + 64, 0.0); imp[0] = 1.0;
        const auto h = runChainLp (p, imp, 1, 48000.0);
        double worst = 0, worstF = 0;
        for (double f = 40; f <= 20000; f *= 1.03)
        {
            const double e = std::abs (db (std::abs (measured (h, f, 48000.0))) - Equalizer<N>::responseDbLinearPhase (p, f, 48000.0));
            if (e > worst) { worst = e; worstF = f; }
        }
        CHECK (worst < 0.05, "LP mix 40%%: scarto display/misura %.3f dB @ %.0f Hz", worst, worstF);

        std::mt19937 rng (5);
        std::normal_distribution<double> nd (0.0, 0.3);
        std::vector<double> x (12000);
        for (auto& v : x) v = nd (rng);
        auto mix0 = lpEq; mix0.mixPercent = 0.0f; mix0.bands[2].dynamic = true; mix0.bands[2].thresholdDb = -60.0f;
        auto byp = lpEq; byp.bypass = true; byp.outputGainDb = 9.0f;
        EqParams<N> neutral; neutral.bands[3] = { true, FilterType::HighShelf, 3000.0f, 0.0f, 0.7f };
        for (const auto* c : { &mix0, &byp, &neutral })
            for (int block : { 1, 64, 517 })
            {
                const auto y = runChainLp (*c, x, 0, 48000.0, block);
                const int L = LinearPhaseLayout::latency (0, 48000.0);
                int bad = 0;
                for (size_t i = 0; i < y.size(); ++i) if (y[i] != (i >= (size_t) L ? x[i - (size_t) L] : 0.0)) ++bad;
                CHECK (bad == 0, "LP null test, blocco %d: %d campioni diversi dal dry ritardato", block, bad);
            }
    }

    // 15) Cambio di parametri (bounce offline, kernel sincrono): crossfade senza click e
    //     nuovo guadagno esatto a regime.
    {
        const double sr = 48000.0;
        auto p0 = single ({ true, FilterType::Bell, 1000.0f, 0.0f, 1.0f }), p1 = p0;
        p1.bands[0].gainDb = 6.0f;
        auto lp = makeLp (p0, 0, sr);
        const auto x = sine (1000.0, 0.25, 48000, sr);
        std::vector<double> y (x);
        double maxStep = 0;
        for (size_t start = 0; start < y.size(); start += 128)
        {
            lp->setParams (start < 24000 ? p0 : p1);
            double* ch[] = { y.data() + start };
            lp->process (ch, 1, 128);
        }
        for (size_t i = 1; i < y.size(); ++i) maxStep = std::max (maxStep, std::abs (y[i] - y[i - 1]));
        const double before = sineLevelDb (y, 16000, 24000), after = sineLevelDb (y, 40000, 48000);
        CHECK (std::abs (before - db (0.25)) < 0.01 && std::abs (after - before - 6.0) < 0.02,
               "LP cambio guadagno: prima %.3f dB, dopo %.3f dB", before, after);
        // Pendenza massima di un seno a 1 kHz di ampiezza 0,5: 2*pi*f/sr*0,5 = 0,065.
        CHECK (maxStep < 0.07, "LP cambio guadagno: salto di %.3f (click?)", maxStep);
    }

    // 16) EQ dinamico in Linear Phase: esatto a riposo, a range pieno e a meta' range al centro.
    {
        const double sr = 48000.0;
        BandParams b { true, FilterType::Bell, 1000.0f, 0.0f, 1.0f };
        b.dynamic = true; b.dynRangeDb = -12.0f; b.thresholdDb = -40.0f; b.attackMs = 1.0f; b.releaseMs = 50.0f;
        const auto p = single (b);
        struct DynCase { double inDb, expectDelta; };
        for (const auto& c : { DynCase { -70.0, 0.0 }, DynCase { -6.0, -12.0 }, DynCase { -28.0, -6.0 } })
        {
            auto lp = makeLp (p, 1, sr);
            const auto y = runLp (*lp, sine (1000.0, std::pow (10.0, c.inDb / 20.0), 60000, sr));
            const double outDb = sineLevelDb (y, 50000, 60000);
            CHECK (std::abs (outDb - (c.inDb + c.expectDelta)) < 0.25, "LP dinamico in %.0f dB: uscita %.2f dB, attesi %.2f",
                   c.inDb, outDb, c.inDb + c.expectDelta);
            CHECK (std::abs (lp->dynamicDeltaDb (0) - c.expectDelta) < 0.25, "LP dinamico: delta UI %.2f", lp->dynamicDeltaDb (0));
        }
        // Lookahead: il guadagno scende PRIMA che il transiente arrivi in uscita (allineato all'attacco).
        auto lp = makeLp (p, 1, sr);
        std::vector<double> x (40000, 0.0);
        const auto burst = sine (1000.0, 0.5, 20000, sr);
        std::copy (burst.begin(), burst.end(), x.begin() + 20000);
        const auto y = runLp (*lp, x);
        const size_t arrive = 20000 + (size_t) lp->getLatency();
        CHECK (sineLevelDb (y, arrive + 480, arrive + 960) < -6.0 - 11.0, "LP dinamico: lookahead non allineato (%.2f dB)",
               sineLevelDb (y, arrive + 480, arrive + 960));
    }

    // 17) Thread di lavoro (tempo reale): il nuovo kernel arriva in background, senza toccare il thread audio.
    {
        const double sr = 48000.0;
        auto p = single ({ true, FilterType::Bell, 1000.0f, 0.0f, 1.0f });
        std::mutex m;
        EqParams<N> shared = p;
        Lp lp;
        lp.prepare (sr, 1, p, [&] { std::lock_guard<std::mutex> lk (m); return shared; });
        { std::lock_guard<std::mutex> lk (m); shared.bands[0].gainDb = -9.0f; }
        // 85 periodi esatti in 4096 campioni: ripetendo il blocco il seno e' continuo.
        const double fs = 85.0 * sr / 4096.0;
        const auto x = sine (fs, 0.25, 4096, sr);
        auto pNew = p; pNew.bands[0].gainDb = -9.0f;
        const double expect = db (0.25) + Equalizer<N>::responseDbLinearPhase (pNew, fs, sr);
        double level = 0;
        for (int iter = 0; iter < 400; ++iter)
        {
            auto y = x;
            double* ch[] = { y.data() };
            lp.setParams (shared);
            lp.process (ch, 1, (int) y.size());
            level = sineLevelDb (y, 0, 4096);
            if (iter > 2 && std::abs (level - expect) < 0.02) break;
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        CHECK (std::abs (level - expect) < 0.02, "LP worker: kernel non aggiornato (%.2f dB)", level);
        // Cambio di qualita' preparato dal worker, poi attivato: nuova latenza.
        lp.requestQuality (3);
        bool ready = false;
        for (int iter = 0; iter < 400 && ! ready; ++iter)
        {
            ready = lp.pollReadyFor (3);
            if (! ready) std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        CHECK (ready, "LP worker: kernel per la qualita' Max non pronto");
        lp.activate (3);
        CHECK (lp.getLatency() == LinearPhaseLayout::latency (3, sr) && lp.getActiveQuality() == 3, "LP: attivazione Max fallita");
    }

    // 18) Sidechain per banda (Zero Latency e Linear Phase): sinusoide 1 kHz sotto soglia sul
    //     main, rumore forte sul sidechain. Sorgente Sidechain => ~range; Interno => statica.
    {
        const double sr = 48000.0;
        BandParams b { true, FilterType::Bell, 1000.0f, 0.0f, 1.0f };
        b.dynamic = true; b.thresholdDb = -40.0f; b.dynRangeDb = -12.0f; b.attackMs = 5.0f; b.releaseMs = 50.0f;
        const auto x = sine (1000.0, std::pow (10.0, -50.0 / 20.0), 48000, sr);
        const auto sc = noiseSignal (0.9, 48000, 11);
        for (bool lp : { false, true })
            for (bool useSc : { false, true })
            {
                auto p = single (b);
                p.bands[0].sidechain = useSc;
                std::vector<double> y;
                if (lp) { auto e = makeLp (p, 1, sr); y = runSc (*e, p, x, sc, 64); }
                else    { Equalizer<N> e; e.setParams (p); e.prepare (sr); y = runSc (e, p, x, sc, 64); }
                const size_t lat = lp ? (size_t) LinearPhaseLayout::latency (1, sr) : 0;
                const double change = sineLevelDb (y, 30000, 48000) - sineLevelDb (x, 30000 - lat, 48000 - lat);
                if (useSc) CHECK (change < -11.0 && change > -12.5, "%s SC: variazione %.2f dB (attesa ~-12)", lp ? "LP" : "ZL", change);
                else       CHECK (std::abs (change) < 0.1, "%s INT: variazione %.2f dB (attesa 0)", lp ? "LP" : "ZL", change);
            }
    }

    // 19) Sidechain assente (nullptr) o silenzioso: la banda resta statica (identita' bit-exact
    //     con guadagno 0) e, se il sidechain sparisce, non rimane alcun delta.
    {
        const double sr = 48000.0;
        BandParams b { true, FilterType::Bell, 1000.0f, 0.0f, 1.0f };
        b.dynamic = true; b.thresholdDb = -60.0f; b.dynRangeDb = -12.0f; b.attackMs = 1.0f; b.releaseMs = 30.0f;
        b.sidechain = true;
        const auto p = single (b);
        const auto x = sine (1000.0, 0.5, 24000, sr); // forte: in Interno attenuerebbe
        for (bool silent : { false, true })
        {
            Equalizer<N> e; e.setParams (p); e.prepare (sr);
            const auto y = runSc (e, p, x, silent ? std::vector<double> (x.size(), 0.0) : std::vector<double>(), 64);
            int bad = 0;
            for (size_t i = 0; i < x.size(); ++i) bad += y[i] != x[i];
            CHECK (bad == 0 && e.dynamicDeltaDb (0) == 0.0, "ZL sidechain %s: %d campioni diversi, delta %.3f",
                   silent ? "silenzioso" : "assente", bad, e.dynamicDeltaDb (0));
            auto lp = makeLp (p, 0, sr);
            runSc (*lp, p, x, silent ? std::vector<double> (x.size(), 0.0) : std::vector<double>(), 64);
            CHECK (lp->dynamicDeltaDb (0) == 0.0, "LP sidechain %s: delta %.3f", silent ? "silenzioso" : "assente", lp->dynamicDeltaDb (0));
        }
        // Sidechain forte, poi scollegato: il delta torna a zero (release), nessun residuo.
        Equalizer<N> e; e.setParams (p); e.prepare (sr);
        runSc (e, p, x, noiseSignal (0.9, x.size(), 5), 64);
        CHECK (e.dynamicDeltaDb (0) < -6.0, "ZL: sidechain forte senza effetto (%.2f)", e.dynamicDeltaDb (0));
        runSc (e, p, x, {}, 64);
        CHECK (std::abs (e.dynamicDeltaDb (0)) < 1e-3, "ZL: delta residuo %.4f dB dopo lo scollegamento", e.dynamicDeltaDb (0));
    }

    // 20) Cambio di sorgente a meta' blocco (anche con l'attacco minimo): nessuna discontinuita'.
    //     Main forte (Interno = -12 dB), sidechain muto (Sidechain = 0 dB): la derivata
    //     dell'uscita resta entro quella della sinusoide a piena ampiezza.
    {
        const double sr = 48000.0, amp = 0.5;
        BandParams b { true, FilterType::Bell, 1000.0f, 0.0f, 1.0f };
        b.dynamic = true; b.thresholdDb = -40.0f; b.dynRangeDb = -12.0f; b.attackMs = 0.1f; b.releaseMs = 5.0f;
        const auto x = sine (1000.0, amp, 24000, sr);
        const std::vector<double> silentSc (x.size(), 0.0);
        const double maxSlope = amp * 2.0 * pi * 1000.0 / sr * 1.02;
        for (bool lp : { false, true })
            for (bool toSc : { true, false })
            {
                auto p = single (b);
                p.bands[0].sidechain = ! toSc;
                std::vector<double> y;
                if (lp) { auto e = makeLp (p, 0, sr); y = runSc (*e, p, x, silentSc, 50, nullptr, 12007, toSc); }
                else    { Equalizer<N> e; e.setParams (p); e.prepare (sr); y = runSc (e, p, x, silentSc, 50, nullptr, 12007, toSc); }
                double worst = 0;
                for (size_t i = 6000; i < y.size(); ++i) worst = std::max (worst, std::abs (y[i] - y[i - 1]));
                CHECK (worst < maxSlope, "%s cambio sorgente %s: salto %.4f (limite %.4f)", lp ? "LP" : "ZL",
                       toSc ? "INT->SC" : "SC->INT", worst, maxSlope);
                // E il cambio ha davvero effetto (verso SC: guadagno statico; verso INT: -12 dB).
                const double endDb = sineLevelDb (y, 20000, 24000) - db (amp);
                CHECK (toSc ? std::abs (endDb) < 0.2 : std::abs (endDb + 12.0) < 0.6, "%s cambio sorgente: livello finale %.2f dB",
                       lp ? "LP" : "ZL", endDb);
            }
    }

    // 21) Allineamento in Linear Phase: un transiente sul sidechain muove il guadagno nello
    //     stesso istante (+-1 sotto-blocco) dello stesso segnale come sorgente interna.
    //     (Zero Latency con oversampling: vedi plugin_tests, serve l'oversampler di JUCE.)
    {
        const double sr = 48000.0;
        BandParams b { true, FilterType::Bell, 1000.0f, 0.0f, 1.0f };
        b.dynamic = true; b.thresholdDb = -40.0f; b.dynRangeDb = -12.0f; b.attackMs = 2.0f; b.releaseMs = 50.0f;
        std::vector<double> burst (30000, 0.0);
        const auto s1 = sine (1000.0, 0.5, 10000, sr);
        std::copy (s1.begin(), s1.end(), burst.begin() + 12000);
        auto firstBelow = [] (const std::vector<double>& d) { for (size_t i = 0; i < d.size(); ++i) if (d[i] < -1.0) return (long) i; return -1L; };
        std::vector<double> dInt, dSc;
        auto pInt = single (b), pSc = single (b);
        pSc.bands[0].sidechain = true;
        auto e1 = makeLp (pInt, 1, sr); runSc (*e1, pInt, burst, {}, 16, &dInt);
        auto e2 = makeLp (pSc, 1, sr); runSc (*e2, pSc, std::vector<double> (burst.size(), 0.0), burst, 16, &dSc);
        const long a = firstBelow (dInt), c = firstBelow (dSc);
        CHECK (a > 0 && c > 0 && std::abs (a - c) <= 1, "LP allineamento sidechain: INT al blocco %ld, SC al blocco %ld", a, c);
        // Stesso test in Zero Latency (senza oversampling).
        dInt.clear(); dSc.clear();
        Equalizer<N> z1; z1.setParams (pInt); z1.prepare (sr); runSc (z1, pInt, burst, {}, 16, &dInt);
        Equalizer<N> z2; z2.setParams (pSc); z2.prepare (sr); runSc (z2, pSc, std::vector<double> (burst.size(), 0.0), burst, 16, &dSc);
        CHECK (firstBelow (dInt) > 0 && std::abs (firstBelow (dInt) - firstBelow (dSc)) <= 1,
               "ZL allineamento sidechain: INT al blocco %ld, SC al blocco %ld", firstBelow (dInt), firstBelow (dSc));
    }

    // 22) Il sidechain non entra MAI nell'uscita: main muto + sidechain forte + banda dinamica in
    //     modalita' Sidechain (che si muove davvero) => uscita esattamente zero.
    {
        const double sr = 48000.0;
        BandParams b { true, FilterType::Bell, 1000.0f, 6.0f, 1.0f };
        b.dynamic = true; b.thresholdDb = -50.0f; b.dynRangeDb = -12.0f; b.attackMs = 1.0f; b.releaseMs = 30.0f; b.sidechain = true;
        const auto p = single (b);
        const auto sc = noiseSignal (0.9, 20000, 21);
        const std::vector<double> silence (sc.size(), 0.0);
        Equalizer<N> e; e.setParams (p); e.prepare (sr);
        auto y = runSc (e, p, silence, sc, 64);
        double peak = 0; for (double v : y) peak = std::max (peak, std::abs (v));
        CHECK (peak == 0.0 && e.dynamicDeltaDb (0) < -6.0, "ZL: sidechain nell'uscita (picco %g) o detector fermo (%.2f)", peak, e.dynamicDeltaDb (0));
        auto lp = makeLp (p, 0, sr);
        y = runSc (*lp, p, silence, sc, 64);
        peak = 0; for (double v : y) peak = std::max (peak, std::abs (v));
        CHECK (peak == 0.0 && lp->dynamicDeltaDb (0) < -6.0, "LP: sidechain nell'uscita (picco %g) o detector fermo (%.2f)", peak, lp->dynamicDeltaDb (0));
    }

    // 23) NULL TEST rispetto alla sessione 3: con tutte le bande Stereo, Mono Maker Off e Width
    //     100 % l'uscita e' identica bit per bit al motore senza M/S (ZL a 48k e ai rate
    //     sovracampionati 96k/192k, float e double, dinamica interna e sidechain, automazione).
    {
        EqParams<N> p1;
        p1.bands[0] = { true, FilterType::LowCut, 40.0f, 0.0f, 0.707f, 3 };
        p1.bands[1] = { true, FilterType::Bell, 220.0f, 4.0f, 1.2f, 1 };
        p1.bands[1].dynamic = true; p1.bands[1].thresholdDb = -30.0f; p1.bands[1].dynRangeDb = -6.0f; p1.bands[1].attackMs = 2.0f;
        p1.bands[2] = { true, FilterType::HighShelf, 7000.0f, 3.0f, 0.8f, 1 };
        p1.bands[2].dynamic = true; p1.bands[2].sidechain = true; p1.bands[2].thresholdDb = -40.0f; p1.bands[2].dynRangeDb = -9.0f;
        p1.bands[3] = { true, FilterType::Notch, 3000.0f, 0.0f, 4.0f, 1 };
        auto p2 = p1; // automazione a meta': guadagno, frequenza e cambio di tipo
        p2.bands[1].gainDb = -5.0f; p2.bands[1].freqHz = 300.0f; p2.bands[3].type = FilterType::Bell; p2.bands[3].gainDb = 6.0f;
        const auto sc = noiseSignal (0.5, 24000, 77);
        for (double sr : { 48000.0, 96000.0, 192000.0 })
        {
            const auto x = stereoNoise (0.4, 24000, 31);
            auto a = x, b = x;
            Equalizer<N> e; e.setParams (p1); e.prepare (sr);
            s3::Equalizer<N> r; r.setParams (toS3 (p1)); r.prepare (sr);
            runStereo (e, p1, p2, a, &sc);
            runStereo (r, toS3 (p1), toS3 (p2), b, &sc);
            CHECK (sameBits (a.l, b.l) && sameBits (a.r, b.r), "null test ZL @%.0f: uscita diversa dalla sessione 3 (max %g)",
                   sr, std::max (maxAbsDiff (a.l, b.l), maxAbsDiff (a.r, b.r)));
        }
        {
            StereoBuf<float> xf { std::vector<float> (12000), std::vector<float> (12000) };
            const auto x = stereoNoise (0.4, 12000, 9);
            for (size_t i = 0; i < 12000; ++i) { xf.l[i] = (float) x.l[i]; xf.r[i] = (float) x.r[i]; }
            auto a = xf, b = xf;
            Equalizer<N> e; e.setParams (p1); e.prepare (48000.0);
            s3::Equalizer<N> r; r.setParams (toS3 (p1)); r.prepare (48000.0);
            runStereo (e, p1, p2, a);
            runStereo (r, toS3 (p1), toS3 (p2), b);
            CHECK (sameBits (a.l, b.l) && sameBits (a.r, b.r), "null test ZL float: uscita diversa dalla sessione 3");
        }
        {
            const auto x = stereoNoise (0.4, 30000, 13);
            auto a = x, b = x;
            Lp e; e.prepare (48000.0, 0, p1); e.setOffline (true);
            s3::LinearPhaseEngine<N> r; r.prepare (48000.0, 0, toS3 (p1)); r.setOffline (true);
            runStereo (e, p1, p2, a, &sc);
            runStereo (r, toS3 (p1), toS3 (p2), b, &sc);
            const double diff = std::max (maxAbsDiff (a.l, b.l), maxAbsDiff (a.r, b.r));
            CHECK (diff < 1e-10, "null test LP: differenza %g (%.1f dB) rispetto alla sessione 3", diff, db (std::max (diff, 1e-300)));
        }
    }

    // 24) Ricostruzione M/S: una banda Mid o Side neutra (gain 0) lascia l'uscita identica all'ingresso.
    for (auto ch : { ChannelMode::Mid, ChannelMode::Side })
    {
        BandParams b { true, FilterType::Bell, 1000.0f, 0.0f, 1.0f };
        b.channel = ch;
        const auto p = single (b);
        const auto x = stereoNoise (0.5, 8000, 41);
        Equalizer<N> e; e.setParams (p); e.prepare (48000.0);
        const auto y = stereo (e, p, x);
        CHECK (sameBits (y.l, x.l) && sameBits (y.r, x.r), "ricostruzione M/S: banda %d neutra non trasparente", (int) ch);
    }

    // 25) Mid / Side: con L = R una banda Mid +6 dB alza di 6 dB e una banda Side non fa nulla;
    //     con L = -R il contrario. ZL e LP.
    for (bool lp : { false, true })
        for (auto ch : { ChannelMode::Mid, ChannelMode::Side })
            for (bool sigMid : { true, false })
            {
                const double sr = 48000.0;
                BandParams b { true, FilterType::Bell, 1000.0f, 6.0f, 1.0f };
                b.channel = ch;
                const auto p = single (b);
                const auto s = sine (1000.0, 0.25, 30000, sr);
                const auto x = sigMid ? midSignal (s) : sideSignal (s);
                StereoBuf<double> y;
                if (lp) { auto e = makeLp (p, 1, sr); y = stereo (*e, p, x); }
                else    { Equalizer<N> e; e.setParams (p); e.prepare (sr); y = stereo (e, p, x); }
                const bool hit = (ch == ChannelMode::Mid) == sigMid;
                const double lvl = sineLevelDb (y.l, 20000, 30000) - db (0.25);
                if (hit) CHECK (std::abs (lvl - 6.0) < 0.05, "%s banda %s su segnale %s: %.3f dB (attesi +6)", lp ? "LP" : "ZL",
                                ch == ChannelMode::Mid ? "Mid" : "Side", sigMid ? "Mid" : "Side", lvl);
                else if (! lp) CHECK (sameBits (y.l, x.l) && sameBits (y.r, x.r), "ZL banda %s su segnale %s: uscita modificata",
                                      ch == ChannelMode::Mid ? "Mid" : "Side", sigMid ? "Mid" : "Side");
                else CHECK (std::abs (lvl) < 0.01, "LP banda %s su segnale %s: %.3f dB (attesi 0)",
                            ch == ChannelMode::Mid ? "Mid" : "Side", sigMid ? "Mid" : "Side", lvl);
                // La relazione tra i canali resta quella dell'ingresso (Mid: L = R, Side: L = -R).
                double rel = 0;
                for (size_t i = 20000; i < 30000; ++i) rel = std::max (rel, std::abs (y.l[i] - (sigMid ? y.r[i] : -y.r[i])));
                CHECK (rel < 1e-12, "%s: canali non coerenti (%g)", lp ? "LP" : "ZL", rel);
            }

    // 26) Risposte Mid e Side: display == misura (ZL e LP), LP == ZL in modulo.
    {
        const double sr = 48000.0;
        EqParams<N> p;
        p.bands[0] = { true, FilterType::Bell, 1000.0f, 6.0f, 1.0f }; p.bands[0].channel = ChannelMode::Mid;
        p.bands[1] = { true, FilterType::HighShelf, 5000.0f, -4.0f, 0.7f }; p.bands[1].channel = ChannelMode::Side;
        p.bands[2] = { true, FilterType::Bell, 200.0f, 3.0f, 1.4f };
        auto lp = makeLp (p, 2, sr);
        const int lat = lp->getLatency();
        for (auto dom : { ChannelMode::Mid, ChannelMode::Side })
        {
            std::vector<double> imp ((size_t) lat * 2 + 64, 0.0); imp[0] = 0.5;
            const auto x = dom == ChannelMode::Mid ? midSignal (imp) : sideSignal (imp);
            Equalizer<N> e; e.setParams (p); e.prepare (sr);
            auto yz = stereo (e, p, x);
            lp->reset();
            auto yl = stereo (*lp, p, x);
            double wz = 0, wl = 0, wx = 0;
            for (double f = 30; f <= 12000; f *= 1.05)
            {
                const double mz = db (2.0 * std::abs (measured (yz.l, f, sr))), ml = db (2.0 * std::abs (measured (yl.l, f, sr)));
                wz = std::max (wz, std::abs (mz - Equalizer<N>::responseDb (p, f, sr, nullptr, dom)));
                wl = std::max (wl, std::abs (ml - Equalizer<N>::responseDbLinearPhase (p, f, sr, nullptr, dom)));
                wx = std::max (wx, std::abs (ml - mz));
            }
            const char* nm = dom == ChannelMode::Mid ? "Mid" : "Side";
            CHECK (wz < 0.05, "ZL %s: display/misura %.3f dB", nm, wz);
            CHECK (wl < 0.05, "LP %s: display/misura %.3f dB", nm, wl);
            CHECK (wx < 0.1, "LP vs ZL %s: scarto %.3f dB", nm, wx);
        }
    }

    // 27) Ingresso mono: banda Side, Mono Maker e Width non cambiano nulla (ZL e LP, catena completa).
    {
        const double sr = 48000.0;
        BandParams b { true, FilterType::Bell, 1000.0f, 9.0f, 1.0f };
        b.channel = ChannelMode::Side;
        auto p = single (b);
        p.monoFreqHz = 150.0f; p.widthPercent = 180.0f;
        const auto x = noiseSignal (0.5, 20000, 3);
        const auto y = runChain (p, x, sr);
        CHECK (sameBits (y, x), "ZL mono: banda Side / stadio stereo hanno modificato il segnale");
        const auto yl = runChainLp (p, x, 0, sr);
        const int lat = LinearPhaseLayout::latency (0, sr);
        bool same = true;
        for (size_t i = 0; i + (size_t) lat < x.size(); ++i) same = same && yl[i + (size_t) lat] == x[i];
        CHECK (same, "LP mono: banda Side / stadio stereo hanno modificato il segnale");
        // Una banda Mid su ingresso mono lavora sul segnale intero (= banda Stereo).
        auto pm = single ({ true, FilterType::Bell, 1000.0f, 9.0f, 1.0f });
        auto ps = pm; ps.bands[0].channel = ChannelMode::Mid;
        CHECK (sameBits (runChain (pm, x, sr), runChain (ps, x, sr)), "ZL mono: banda Mid diversa da Stereo");
    }

    // 28) Dinamica: il detector interno di una banda Side reagisce solo al contenuto Side (e viceversa).
    for (bool lp : { false, true })
        for (bool sigMid : { true, false })
        {
            const double sr = 48000.0;
            BandParams b { true, FilterType::Bell, 1000.0f, 0.0f, 1.0f };
            b.channel = ChannelMode::Side; b.dynamic = true; b.thresholdDb = -40.0f; b.dynRangeDb = -12.0f;
            b.attackMs = 1.0f; b.releaseMs = 50.0f;
            const auto p = single (b);
            const auto s = sine (1000.0, 0.5, 24000, sr);
            const auto x = sigMid ? midSignal (s) : sideSignal (s);
            double delta;
            if (lp) { auto e = makeLp (p, 0, sr); stereo (*e, p, x); delta = e->dynamicDeltaDb (0); }
            else    { Equalizer<N> e; e.setParams (p); e.prepare (sr); stereo (e, p, x); delta = e.dynamicDeltaDb (0); }
            if (sigMid) CHECK (std::abs (delta) < 1e-6, "%s: banda Side dinamica reagisce al Mid (%.2f dB)", lp ? "LP" : "ZL", delta);
            else        CHECK (delta < -6.0, "%s: banda Side dinamica ferma sul Side (%.2f dB)", lp ? "LP" : "ZL", delta);
        }

    // 29) Cambio di canale senza click (ZL: dissolvenza come per il tipo; LP: crossfade dei kernel).
    for (bool lp : { false, true })
    {
        const double sr = 48000.0;
        BandParams b { true, FilterType::Bell, 1000.0f, 12.0f, 1.0f };
        auto p1 = single (b), p2 = p1;
        p2.bands[0].channel = ChannelMode::Side;
        const auto s = sine (1000.0, 0.1, 40000, sr);
        StereoBuf<double> x { s, s };
        for (auto& v : x.r) v *= 0.2; // Mid e Side insieme
        if (lp) { auto e = makeLp (p1, 0, sr); runStereo (*e, p1, p2, x); }
        else    { Equalizer<N> e; e.setParams (p1); e.prepare (sr); runStereo (e, p1, p2, x); }
        double steady = 0, worst = 0;
        for (size_t i = 10001; i < 18000; ++i) steady = std::max (steady, std::abs (x.l[i] - x.l[i - 1]));
        for (size_t i = 10001; i < x.l.size(); ++i) worst = std::max (worst, std::abs (x.l[i] - x.l[i - 1]));
        CHECK (worst <= steady * 1.02, "%s cambio Stereo -> Side: salto %.4f (regime %.4f)", lp ? "LP" : "ZL", worst, steady);
    }

    // 30) Mono Maker 150 Hz: Side 50 Hz attenuato di oltre 30 dB, Side 1 kHz invariato
    //     (0,1 dB), Mid identico bit per bit. ZL (anche ai rate sovracampionati) e LP.
    for (int mode = 0; mode < 3; ++mode) // 0 = ZL 48k, 1 = ZL 192k (OS 4x), 2 = LP
    {
        const double sr = mode == 1 ? 192000.0 : 48000.0;
        const char* nm = mode == 0 ? "ZL" : mode == 1 ? "ZL 192k" : "LP";
        EqParams<N> p; p.monoFreqHz = 150.0f;
        auto run = [&] (const StereoBuf<double>& x)
        {
            if (mode == 2) { auto e = makeLp (p, 2, sr); return stereo (*e, p, x); }
            Equalizer<N> e; e.setParams (p); e.prepare (sr); return stereo (e, p, x);
        };
        const size_t len = (size_t) (sr * 0.8);
        const auto lo = sideOf (run (sideSignal (sine (50.0, 0.5, len, sr))));
        const auto hi = sideOf (run (sideSignal (sine (1000.0, 0.5, len, sr))));
        const double aLo = sineLevelDb (lo, len / 2, len) - db (0.5), aHi = sineLevelDb (hi, len / 2, len) - db (0.5);
        CHECK (aLo < -30.0, "%s Mono Maker: Side 50 Hz %.2f dB (attesi < -30)", nm, aLo);
        CHECK (std::abs (aHi) < 0.1, "%s Mono Maker: Side 1 kHz %.3f dB (attesi 0)", nm, aHi);
        if (mode < 2)
        {
            const auto m = midSignal (noiseSignal (0.5, 20000, 8));
            const auto y = run (m);
            CHECK (sameBits (y.l, m.l) && sameBits (y.r, m.r), "%s Mono Maker: il Mid e' cambiato", nm);
        }
    }

    // 31) Width: 200 % = Side +6,02 dB con Mid identico; 0 % = L e R identici. ZL e LP.
    for (bool lp : { false, true })
    {
        const double sr = 48000.0;
        auto run = [&] (float w, const StereoBuf<double>& x)
        {
            EqParams<N> p; p.widthPercent = w;
            if (lp) { auto e = makeLp (p, 0, sr); return stereo (*e, p, x); }
            Equalizer<N> e; e.setParams (p); e.prepare (sr); return stereo (e, p, x);
        };
        const auto s = noiseSignal (0.3, 12000, 17);
        const auto ys = sideOf (run (200.0f, sideSignal (s)));
        const auto xs = sideOf (sideSignal (s));
        const size_t off = lp ? (size_t) LinearPhaseLayout::latency (0, sr) : 0;
        double err = 0;
        for (size_t i = 0; i + off < ys.size(); ++i) err = std::max (err, std::abs (ys[i + off] - 2.0 * xs[i]));
        CHECK (err < (lp ? 1e-9 : 0.0) || (! lp && err == 0.0), "%s Width 200 %%: Side non raddoppiato (%g)", lp ? "LP" : "ZL", err);
        if (! lp)
        {
            const auto m = midSignal (s);
            const auto ym = run (200.0f, m);
            CHECK (sameBits (ym.l, m.l) && sameBits (ym.r, m.r), "ZL Width 200 %%: il Mid e' cambiato");
        }
        const auto y0 = run (0.0f, stereoNoise (0.4, 12000, 23));
        CHECK (sameBits (y0.l, y0.r), "%s Width 0 %%: L e R diversi", lp ? "LP" : "ZL");
    }

    // 32) Somma mono (L+R) invariata da Width e Mono Maker, anche con automazione (entro 1e-12).
    for (bool lp : { false, true })
    {
        const double sr = 48000.0;
        EqParams<N> p1, p2;
        p1.monoFreqHz = 150.0f; p1.widthPercent = 170.0f;
        p2.monoFreqHz = 320.0f; p2.widthPercent = 0.0f;
        const auto x = stereoNoise (0.5, 30000, 29);
        auto y = x;
        if (lp) { auto e = makeLp (p1, 0, sr); runStereo (*e, p1, p2, y); }
        else    { Equalizer<N> e; e.setParams (p1); e.prepare (sr); runStereo (e, p1, p2, y); }
        const size_t off = lp ? (size_t) LinearPhaseLayout::latency (0, sr) : 0;
        double err = 0;
        for (size_t i = 0; i + off < x.l.size(); ++i) err = std::max (err, std::abs ((y.l[i + off] + y.r[i + off]) - (x.l[i] + x.r[i])));
        CHECK (err < 1e-12, "%s: somma mono cambiata da Width/Mono Maker (%g)", lp ? "LP" : "ZL", err);
    }

    // 33) LP: Mono Maker a fase lineare (risposta del Side simmetrica) e stesso modulo di ZL.
    {
        const double sr = 48000.0;
        EqParams<N> p; p.monoFreqHz = 150.0f;
        auto lp = makeLp (p, 2, sr);
        const int lat = lp->getLatency();
        std::vector<double> imp ((size_t) lat * 2 + 64, 0.0); imp[0] = 1.0;
        const auto hl = sideOf (stereo (*lp, p, sideSignal (imp)));
        double peak = 0, asym = 0;
        for (double v : hl) peak = std::max (peak, std::abs (v));
        for (int k = 1; k < lat - 256; ++k) asym = std::max (asym, std::abs (hl[(size_t) (lat + k)] - hl[(size_t) (lat - k)]));
        CHECK (asym < 1e-12 * std::max (peak, 1.0), "LP Mono Maker: risposta del Side non simmetrica (%g)", asym);
        Equalizer<N> e; e.setParams (p); e.prepare (sr);
        const auto hz = sideOf (stereo (e, p, sideSignal (imp)));
        double worst = 0, worstF = 0;
        for (double f = 40; f <= 2000; f *= 1.05)
        {
            const double a = db (std::abs (measured (hz, f, sr))), b = db (std::abs (measured (hl, f, sr)));
            if (a < -40.0) continue;
            if (std::abs (a - b) > worst) { worst = std::abs (a - b); worstF = f; }
        }
        CHECK (worst < 0.2, "LP vs ZL Mono Maker: scarto %.3f dB @ %.0f Hz", worst, worstF);
    }

    std::printf (failures == 0 ? "All DSP tests passed\n" : "%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
