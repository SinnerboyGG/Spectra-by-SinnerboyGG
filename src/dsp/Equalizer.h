// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
// Motore EQ a zero latenza: N bande "analog-matched" in serie, EQ dinamico per banda.
// Produce solo il segnale "wet": Mix, bypass e guadagno d'uscita sono in DryWetMixer.h,
// che lavora al sample rate dell'host anche quando l'EQ gira sovracampionato.
// Calcolo interno sempre in double.
// Stereo / Mid / Side per banda: la catena resta in L/R; una banda Mid (Side) filtra
// m = (L+R)/2 (s = (L-R)/2) e somma a L e R solo la differenza introdotta dal filtro
// (L += d, R += d per il Mid; L += d, R -= d per il Side). Equivale esattamente a
// codifica -> filtro -> decodifica (L = m+s, R = m-s), ma senza errori di ricostruzione:
// con d = 0 l'uscita e' identica bit per bit all'ingresso. Le bande Stereo non cambiano.
// Stadio stereo globale (dopo le bande, solo Side): Mono Maker (passa-alto 24 dB/ott sul
// Side) e Stereo Width (S *= w). Escluso del tutto con Mono Off e Width 100 %.
// Thread audio only. Nessuna allocazione in process(). C++ puro.

#include "MatchedDesign.h"
#include <array>

namespace spectra::dsp
{
// Canale su cui lavora una banda (parametro b{i}_ch).
enum class ChannelMode : int { Stereo = 0, Mid = 1, Side = 2 };

// Mono Maker: sotto questa frequenza = Off. Pendenza fissa 24 dB/ott (Butterworth).
inline constexpr float monoMakerMinHz = 20.0f;
inline constexpr int monoMakerSlopeIndex = 3; // 24 dB/ott in slopeDbPerOct
inline constexpr double monoMakerQ = 0.70710678118654752;
inline bool monoMakerOn (float freqHz) noexcept { return freqHz >= monoMakerMinHz; }

struct BandParams
{
    bool on = false;
    FilterType type = FilterType::Bell;
    float freqHz = 1000.0f, gainDb = 0.0f, q = 0.707f;
    int slopeIndex = 1; // 12 dB/ott

    // EQ dinamico (solo Bell / Shelf): oltre la soglia il guadagno si sposta
    // verso gainDb + dynRangeDb (rapporto 2:1, knee morbido 6 dB).
    bool dynamic = false;
    float dynRangeDb = -6.0f, thresholdDb = -24.0f, attackMs = 10.0f, releaseMs = 120.0f;
    // Sorgente del detector: false = segnale del canale (Interno), true = bus sidechain
    // (filtrato sulla stessa banda). Sidechain assente o silenzioso => banda statica.
    bool sidechain = false;
    ChannelMode channel = ChannelMode::Stereo;
};

template <int NumBands>
struct EqParams
{
    std::array<BandParams, (size_t) NumBands> bands {};
    float outputGainDb = 0.0f;
    float mixPercent = 100.0f; // 0 = solo dry, 100 = solo wet
    bool bypass = false;
    // Stadio stereo globale, solo sul Side (Mid e somma mono mai toccati).
    float monoFreqHz = 0.0f;      // Mono Maker: < monoMakerMinHz = Off
    float widthPercent = 100.0f;  // Stereo Width 0-200 %
};

// La banda conta per il dominio "domain" (Mid o Side)? Le bande Stereo valgono per entrambi.
inline bool bandInDomain (const BandParams& b, ChannelMode domain) noexcept
{
    return b.channel == ChannelMode::Stereo || b.channel == domain;
}

template <int NumBands>
bool hasMidSideBands (const EqParams<NumBands>& p) noexcept
{
    for (const auto& b : p.bands) if (b.on && b.channel != ChannelMode::Stereo) return true;
    return false;
}

// Stereo Width: S' = S * w, smoothing per campione (circa 20 ms) contro lo zipper noise.
// Condiviso da Zero Latency e Linear Phase.
struct WidthSmoother
{
    double w = 1.0, target = 1.0, coef = 0.001;
    void prepare (double sr) noexcept { coef = 1.0 - std::exp (-1.0 / (0.020 * sr)); }
    void setTarget (float percent) noexcept { target = std::clamp ((double) percent * 0.01, 0.0, 2.0); }
    void snap() noexcept { w = target; }
    bool active() const noexcept { return differs (w, 1.0) || differs (target, 1.0); }
    static bool differs (double a, double b) noexcept { return a < b || a > b; } // esatto, senza -Wfloat-equal
    double next() noexcept
    {
        if (differs (w, target))
        {
            w += (target - w) * coef;
            if (std::abs (target - w) < 1e-7) w = target;
        }
        return w;
    }
};

// Variazione di guadagno dinamica (dB) dato il livello del detector (dBFS).
inline double dynamicDeltaDb (double levelDb, double thresholdDb, double rangeDb) noexcept
{
    constexpr double knee = 6.0, ratio = 2.0;
    const double over = levelDb - thresholdDb;
    double o;
    if (over <= -knee * 0.5)     o = 0.0;
    else if (over < knee * 0.5)  o = (over + knee * 0.5) * (over + knee * 0.5) / (2.0 * knee);
    else                         o = over;
    const double amount = std::min (std::abs (rangeDb), o * (1.0 - 1.0 / ratio));
    return rangeDb < 0 ? -amount : amount;
}

inline bool bandIsDynamic (const BandParams& t) noexcept { return t.on && t.dynamic && typeUsesGain (t.type); }

// Detector dell'EQ dinamico: filtro sul segnale d'ingresso (dry) centrato sulla banda, picco 0 dB.
// Bell/Notch -> passa-banda, Low Shelf -> passa-basso, High Shelf -> passa-alto.
// Condiviso da Zero Latency (Equalizer) e Linear Phase (LinearPhaseEngine).
inline SvfCoeffs detectorFilter (FilterType type, double f, double q, double sr) noexcept
{
    const double g = std::tan (pi * std::clamp (f, 10.0, 0.49 * sr) / sr), k = 1.0 / std::max (q, 0.1);
    if (type == FilterType::LowShelf)  return SvfCoeffs::fromGK (g, 1.41421356, 0, 0, 1);
    if (type == FilterType::HighShelf) return SvfCoeffs::fromGK (g, 1.41421356, 1, -1.41421356, -1);
    return SvfCoeffs::fromGK (g, k, 0, k, 0);
}

// Ingresso del detector di una banda: Interno (canale) o Sidechain. Cambio di sorgente
// senza click: dissolvenza di 5 ms tra i due segnali del detector (l'inviluppo continua a
// girare) e, per 30 ms, smoothing del delta dinamico (costante di tempo 5 ms, poi rilasciato
// con continuita'), qualunque sia l'attacco. Fuori dai cambi di sorgente il delta non e'
// toccato: la dinamica in modalita' Interno resta identica a prima. Condiviso da Zero Latency
// e Linear Phase. Sidechain richiesto ma assente (sc == nullptr): nessuna energia, la banda
// torna al guadagno statico con il proprio release.
struct DetectorInput
{
    static constexpr int maxChannels = 2;
    std::array<SvfState, maxChannels> dry {}, side {};
    double srcMix = 0, step = 1.0 / 240.0; // 0 = Interno, 1 = Sidechain
    double rate = 48000.0, smoothed = 0;
    int glide = 0, glideLen = 1440;
    bool want = false;
    ChannelMode domain = ChannelMode::Stereo;

    void prepare (double sr) noexcept
    {
        rate = sr;
        step = 1.0 / std::max (1.0, 0.005 * sr);
        glideLen = std::max (1, (int) (0.030 * sr));
    }
    void reset (bool sidechain) noexcept
    {
        for (auto& s : dry) s.reset();
        for (auto& s : side) s.reset();
        srcMix = sidechain ? 1.0 : 0.0;
        want = sidechain;
        glide = 0;
        smoothed = 0;
    }

    // Delta dinamico (dB) da usare, chiamato ogni n campioni (un sotto-blocco).
    double smoothDelta (double delta, int n) noexcept
    {
        if (glide <= 0) return smoothed = delta;
        const double k0 = 1.0 - std::exp (-(double) n / (0.005 * rate));
        const double frac = (double) glide / (double) glideLen;              // 1 -> 0
        const double release = std::clamp ((0.5 - frac) * 2.0, 0.0, 1.0);    // seconda meta': k -> 1
        smoothed += (delta - smoothed) * (k0 + (1.0 - k0) * release);
        glide -= n;
        return smoothed;
    }

    // Livello rettificato del campione i. Detector interno: banda Stereo = picco tra i canali
    // (link stereo); banda Mid / Side = Mid / Side del segnale (ingresso mono: Mid = segnale,
    // Side = nulla). Sidechain: sempre link stereo del bus intero, qualunque sia il canale.
    template <typename T, typename S>
    double next (const SvfCoeffs& c, bool wantSidechain, const T* const* ch, int numCh,
                 const S* const* sc, int scCh, int i, ChannelMode dom = ChannelMode::Stereo) noexcept
    {
        if (wantSidechain != want) { want = wantSidechain; glide = glideLen; }
        if (dom != domain) { domain = dom; for (auto& s : dry) s.reset(); } // nuovo segnale: stato pulito
        const double target = wantSidechain ? 1.0 : 0.0;
        if (srcMix < target || srcMix > target)
        {
            // La sorgente che entra parte da uno stato pulito (peso nullo all'inizio).
            if (srcMix <= 0.0) for (auto& s : side) s.reset();
            if (srcMix >= 1.0) for (auto& s : dry) s.reset();
            srcMix = srcMix < target ? std::min (srcMix + step, target) : std::max (srcMix - step, target);
        }
        double mDry = 0, mSide = 0;
        if (srcMix < 1.0)
        {
            if (dom == ChannelMode::Stereo)
                for (int k = 0; k < std::min (numCh, maxChannels); ++k)
                    mDry = std::max (mDry, std::abs (dry[(size_t) k].process (c, (double) ch[k][i])));
            else if (numCh > 0)
            {
                const double l = (double) ch[0][i], r = numCh > 1 ? (double) ch[1][i] : 0.0;
                const double v = numCh < 2 ? (dom == ChannelMode::Mid ? l : 0.0)
                                           : 0.5 * (dom == ChannelMode::Mid ? l + r : l - r);
                mDry = std::abs (dry[0].process (c, v));
            }
        }
        if (srcMix > 0.0 && sc != nullptr)
            for (int k = 0; k < std::min (scCh, maxChannels); ++k)
                mSide = std::max (mSide, std::abs (side[(size_t) k].process (c, (double) sc[k][i])));
        return mDry + srcMix * (mSide - mDry);
    }
};

template <int NumBands>
class Equalizer
{
public:
    static constexpr int maxChannels = 2;
    static constexpr int subBlock = 16; // ricalcolo coefficienti ogni 16 campioni (~0.3 ms @48k)

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        smoothCoef = 1.0 - std::exp (-double (subBlock) / (0.020 * sr)); // 20 ms
        rampStep = 1.0 / (0.010 * sr);                                       // 10 ms
        for (auto& b : bands) b.detIn.prepare (sr);
        width.prepare (sr);
        snapToTargets();
        reset();
    }

    void reset() noexcept
    {
        for (auto& b : bands)
        {
            for (auto& ch : b.state) for (auto& s : ch) s.reset();
            b.env = 0; b.dynDelta = 0;
        }
        for (auto& s : monoState) s.reset();
        for (int i = 0; i < NumBands; ++i)
            bands[(size_t) i].detIn.reset (target.bands[(size_t) i].sidechain);
    }

    double getSampleRate() const noexcept { return sr; }

    // true se l'EQ e' esattamente l'identita' (bande spente o neutre, nessuna dinamica
    // in corso): il mixer puo' allora usare il dry ritardato al posto del wet.
    // Ingresso mono (ultimo process()): bande Side e stadio stereo non hanno effetto.
    bool isIdentity() const noexcept
    {
        const bool mono = lastNumCh < 2;
        for (int i = 0; i < NumBands; ++i)
        {
            const auto& b = bands[(size_t) i];
            const auto& t = target.bands[(size_t) i];
            const bool silent = b.mix <= 0.0 && b.mixTarget <= 0.0;
            const bool neutral = b.numSections == 0 && ! isDynamic (t);
            const bool noEffect = mono && b.channel == ChannelMode::Side && t.channel == ChannelMode::Side;
            if (! silent && ! neutral && ! noEffect) return false;
        }
        return mono || ! stereoStageActive();
    }

    void setParams (const EqParams<NumBands>& p) noexcept { target = p; width.setTarget (p.widthPercent); }

    // Guadagno dinamico attuale della banda (dB, relativo al guadagno statico).
    double dynamicDeltaDb (int band) const noexcept { return bands[(size_t) band].dynDelta; }
    // Livello attuale del detector della banda (dBFS), da confrontare con la soglia (meter UI).
    double detectorLevelDb (int band) const noexcept { return 20.0 * std::log10 (std::max (bands[(size_t) band].env, 1e-6)); }

    // true se almeno una banda dinamica legge il sidechain (o sta ancora sfumando da/verso di
    // esso): il chiamante prepara il sidechain (es. sovracampionato) solo in questo caso.
    bool usesSidechain() const noexcept
    {
        for (int i = 0; i < NumBands; ++i)
        {
            const auto& t = target.bands[(size_t) i];
            if (isDynamic (t) && (t.sidechain || bands[(size_t) i].detIn.srcMix > 0.0)) return true;
        }
        return false;
    }

    // Elabora in-place (float o double): solo le bande, nessun mix/bypass/guadagno.
    // sc (opzionale): sidechain allineato campione per campione a ch (stesso sample rate),
    // usato SOLO dai detector delle bande in modalita' Sidechain; mai nell'uscita.
    template <typename T, typename S = double>
    void process (T* const* ch, int numCh, int numSamples, const S* const* sc = nullptr, int scCh = 0) noexcept
    {
        numCh = std::min (numCh, maxChannels);
        lastNumCh = numCh;
        if (sc == nullptr) scCh = 0;
        for (int start = 0; start < numSamples; start += subBlock)
        {
            const int n = std::min (subBlock, numSamples - start);
            runDetectors (ch, numCh, sc, scCh, start, n);
            updateBands();

            const bool stereoStage = numCh == 2 && stereoStageActive();
            for (int i = start; i < start + n; ++i)
            {
                for (auto& b : bands) b.mix = approach (b.mix, b.mixTarget, rampStep);

                double x[maxChannels] = {};
                for (int c = 0; c < numCh; ++c) x[c] = (double) ch[c][i];
                for (auto& b : bands)
                {
                    if (b.mix <= 0.0 || b.numSections == 0) continue;
                    if (b.channel == ChannelMode::Stereo || (numCh < 2 && b.channel == ChannelMode::Mid))
                    {
                        // Stereo (o Mid su ingresso mono: il Mid e' il segnale intero).
                        for (int c = 0; c < numCh; ++c)
                        {
                            double y = x[c];
                            auto& st = b.state[(size_t) c];
                            for (int s = 0; s < b.numSections; ++s)
                                y = st[(size_t) s].process (b.coeffs[(size_t) s], y);
                            x[c] += b.mix * (y - x[c]);
                        }
                    }
                    else if (numCh == 2) // Mid o Side (su ingresso mono una banda Side non ha effetto)
                    {
                        const bool mid = b.channel == ChannelMode::Mid;
                        const double u = 0.5 * (mid ? x[0] + x[1] : x[0] - x[1]);
                        double y = u;
                        auto& st = b.state[0];
                        for (int s = 0; s < b.numSections; ++s)
                            y = st[(size_t) s].process (b.coeffs[(size_t) s], y);
                        const double d = b.mix * (y - u);
                        x[0] += d;
                        x[1] += mid ? d : -d;
                    }
                }
                if (stereoStage) processStereoStage (x[0], x[1]);
                for (int c = 0; c < numCh; ++c) ch[c][i] = (T) x[c];
            }
        }
    }

    // Risposta complessiva (dB) per la UI, Mix e guadagno d'uscita inclusi.
    // dynDeltas (opzionale): guadagni dinamici attuali.
    // Con Mix < 100 % il dry (fase zero) si somma al wet (fase minima): la curva reale e'
    // |(1-m) + m*H(e^jw)|, non la media dei moduli (vedi mixedMagnitude).
    // domain: Mid = bande Stereo + Mid (senza bande M/S e' la risposta di tutte le bande),
    // Side = bande Stereo + Side.
    static double responseDb (const EqParams<NumBands>& p, double freqHz, double sampleRate, const float* dynDeltas = nullptr,
                              ChannelMode domain = ChannelMode::Mid)
    {
        const double w = 2.0 * pi * std::min (freqHz, 0.4999 * sampleRate) / sampleRate;
        std::complex<double> h (1.0, 0.0);
        for (int i = 0; i < NumBands; ++i)
            if (bandInDomain (p.bands[(size_t) i], domain))
                h *= bandResponse (p.bands[(size_t) i], w, sampleRate, dynDeltas != nullptr ? dynDeltas[i] : 0.0f);
        const double mag = mixedMagnitude (h, p.mixPercent * 0.01);
        return 20.0 * std::log10 (std::max (mag, 1e-9)) + p.outputGainDb;
    }

    // Modulo dell'uscita dry/wet a fase minima (Zero Latency): |(1-m) + m*H|.
    static double mixedMagnitude (std::complex<double> h, double mix) noexcept
    {
        mix = std::clamp (mix, 0.0, 1.0);
        return std::abs ((1.0 - mix) + mix * h);
    }

    // Linear Phase: fase zero, modulo dal prototipo ANALOGICO ideale (cio' che realizza il
    // kernel FIR). Il dry e il wet sono in fase: la curva del Mix e' |(1-m) + m*|H||.
    static double responseDbLinearPhase (const EqParams<NumBands>& p, double freqHz, double sampleRate, const float* dynDeltas = nullptr,
                                         ChannelMode domain = ChannelMode::Mid)
    {
        double h = 1.0;
        for (int i = 0; i < NumBands; ++i)
            if (bandInDomain (p.bands[(size_t) i], domain))
                h *= bandAnalogMagnitude (p.bands[(size_t) i], freqHz, sampleRate, dynDeltas != nullptr ? dynDeltas[i] : 0.0f);
        const double m = std::clamp ((double) p.mixPercent * 0.01, 0.0, 1.0);
        return 20.0 * std::log10 (std::max ((1.0 - m) + m * h, 1e-9)) + p.outputGainDb;
    }

    static double bandAnalogMagnitude (const BandParams& b, double freqHz, double sampleRate, float dynDelta = 0.0f)
    {
        if (! b.on) return 1.0;
        const double g = b.gainDb + (b.dynamic && typeUsesGain (b.type) ? dynDelta : 0.0f);
        return analogBand (b.type, b.q, g, b.slopeIndex).magnitude (freqHz / analogCentre (b.freqHz, sampleRate));
    }

    // Stesso limite di designBand(): la frequenza caratteristica resta sotto Nyquist.
    static double analogCentre (double freqHz, double sampleRate) noexcept { return std::clamp (freqHz, 5.0, 0.499 * sampleRate); }

    static std::complex<double> bandResponse (const BandParams& b, double w, double sampleRate, float dynDelta = 0.0f)
    {
        if (! b.on) return { 1.0, 0.0 };
        const double g = b.gainDb + (b.dynamic && typeUsesGain (b.type) ? dynDelta : 0.0f);
        return designBand (b.type, b.freqHz, b.q, g, b.slopeIndex, sampleRate).response (w);
    }

    static double bandMagnitude (const BandParams& b, double w, double sampleRate, float dynDelta = 0.0f)
    {
        if (! b.on) return 1.0;
        const double g = b.gainDb + (b.dynamic && typeUsesGain (b.type) ? dynDelta : 0.0f);
        return designBand (b.type, b.freqHz, b.q, g, b.slopeIndex, sampleRate).magnitude (w);
    }

private:
    struct Band
    {
        FilterType type = FilterType::Bell;
        ChannelMode channel = ChannelMode::Stereo;
        int slope = 1;
        double logF = std::log (1000.0), gain = 0, logQ = 0;
        double mix = 0, mixTarget = 0;
        int numSections = 0;
        std::array<SvfCoeffs, maxSections> coeffs {};
        std::array<std::array<SvfState, maxSections>, maxChannels> state {};
        double appliedGain = 1e9;
        bool dirty = true;
        // Detector dinamico
        SvfCoeffs detCoeffs;
        DetectorInput detIn;
        double env = 0, dynDelta = 0;
    };

    static double approach (double v, double t, double step) noexcept
    {
        return v < t ? std::min (v + step, t) : std::max (v - step, t);
    }

    static bool smooth (double& v, double t, double coef, double eps) noexcept
    {
        if (std::abs (t - v) < eps) { const bool changed = std::abs (t - v) > 0.0; v = t; return changed; }
        v += (t - v) * coef;
        return true;
    }

    static bool isDynamic (const BandParams& t) noexcept { return bandIsDynamic (t); }
    static SvfCoeffs makeDetector (FilterType type, double f, double q, double sr) noexcept { return detectorFilter (type, f, q, sr); }

    template <typename T, typename S>
    void runDetectors (T* const* ch, int numCh, const S* const* sc, int scCh, int start, int n) noexcept
    {
        for (int bi = 0; bi < NumBands; ++bi)
        {
            auto& b = bands[(size_t) bi];
            const auto& t = target.bands[(size_t) bi];
            if (! isDynamic (t)) { b.dynDelta = 0; b.env = 0; b.detIn.reset (t.sidechain); continue; }

            const double atk = std::exp (-1.0 / (std::max (0.05, (double) t.attackMs) * 0.001 * sr));
            const double rel = std::exp (-1.0 / (std::max (1.0, (double) t.releaseMs) * 0.001 * sr));
            for (int i = start; i < start + n; ++i)
            {
                const double m = b.detIn.next (b.detCoeffs, t.sidechain, ch, numCh, sc, scCh, i, b.channel);
                b.env = m > b.env ? m + atk * (b.env - m) : m + rel * (b.env - m);
            }
            const double levelDb = 20.0 * std::log10 (std::max (b.env, 1e-12));
            b.dynDelta = b.detIn.smoothDelta (dsp::dynamicDeltaDb (levelDb, t.thresholdDb, t.dynRangeDb), n);
        }
    }

    void snapToTargets()
    {
        for (int i = 0; i < NumBands; ++i)
        {
            auto& b = bands[(size_t) i];
            const auto& t = target.bands[(size_t) i];
            b.type = t.type; b.slope = t.slopeIndex; b.channel = t.channel;
            b.logF = std::log (t.freqHz); b.gain = t.gainDb; b.logQ = std::log (t.q);
            b.mix = b.mixTarget = t.on ? 1.0 : 0.0;
            b.dirty = true;
        }
        monoLogF = std::log (std::max ((double) target.monoFreqHz, (double) monoMakerMinHz));
        monoMix = monoMixTarget = monoMakerOn (target.monoFreqHz) ? 1.0 : 0.0;
        monoDirty = true;
        width.snap();
        updateBands();
    }

    void updateBands() noexcept
    {
        for (int i = 0; i < NumBands; ++i)
        {
            auto& b = bands[(size_t) i];
            const auto& t = target.bands[(size_t) i];

            // Cambio di topologia (tipo, pendenza o canale): dissolvenza a "dry", switch, ritorno.
            if (t.type != b.type || t.slopeIndex != b.slope || t.channel != b.channel)
            {
                b.mixTarget = 0.0;
                if (b.mix <= 0.0)
                {
                    b.type = t.type; b.slope = t.slopeIndex; b.channel = t.channel;
                    for (auto& ch : b.state) for (auto& s : ch) s.reset();
                    b.dirty = true;
                }
            }
            else
            {
                b.mixTarget = t.on ? 1.0 : 0.0;
            }

            if (b.mix <= 0.0 && b.mixTarget <= 0.0) // banda spenta: salta i calcoli, aggancia i target
            {
                b.logF = std::log ((double) t.freqHz); b.gain = t.gainDb; b.logQ = std::log ((double) t.q);
                b.dirty = true;
                continue;
            }

            bool changed = b.dirty;
            changed |= smooth (b.logF, std::log ((double) t.freqHz), smoothCoef, 1e-4);
            changed |= smooth (b.gain, (double) t.gainDb, smoothCoef, 1e-3);
            changed |= smooth (b.logQ, std::log ((double) t.q), smoothCoef, 1e-4);

            const double effGain = b.gain + (isDynamic (t) ? b.dynDelta : 0.0);
            if (std::abs (effGain - b.appliedGain) > 0.005) changed = true;

            if (changed)
            {
                const double f = std::exp (b.logF), q = std::exp (b.logQ);
                const auto d = designBand (b.type, f, q, effGain, b.slope, sr);
                if (b.numSections == 0 && d.numSections > 0) // da identita' a filtro: stato pulito
                    for (auto& ch : b.state) for (auto& st : ch) st.reset();
                b.numSections = d.numSections;
                for (int s = 0; s < d.numSections; ++s) b.coeffs[(size_t) s] = d.sections[(size_t) s].toSvf();
                b.detCoeffs = makeDetector (b.type, f, q, sr);
                b.appliedGain = effGain;
                b.dirty = false;
            }
        }
        updateMonoMaker();
    }

    // Mono Maker: passa-alto Butterworth 24 dB/ott (progetto analog-matched) sul solo Side.
    // Frequenza con smoothing logaritmico (20 ms); accensione e Off con dissolvenza (10 ms).
    void updateMonoMaker() noexcept
    {
        const bool on = monoMakerOn (target.monoFreqHz);
        monoMixTarget = on ? 1.0 : 0.0;
        if (monoMix <= 0.0 && monoMixTarget <= 0.0) // escluso: stato pulito per la prossima accensione
        {
            monoLogF = std::log (std::max ((double) target.monoFreqHz, (double) monoMakerMinHz));
            if (monoSections > 0) for (auto& s : monoState) s.reset();
            monoSections = 0;
            monoDirty = true;
            return;
        }
        bool changed = monoDirty;
        if (on) changed |= smooth (monoLogF, std::log ((double) target.monoFreqHz), smoothCoef, 1e-4);
        if (! changed) return;
        const auto d = designBand (FilterType::LowCut, std::exp (monoLogF), monoMakerQ, 0.0, monoMakerSlopeIndex, sr);
        monoSections = d.numSections;
        for (int s = 0; s < d.numSections; ++s) monoCoeffs[(size_t) s] = d.sections[(size_t) s].toSvf();
        monoDirty = false;
    }

    bool stereoStageActive() const noexcept { return monoMix > 0.0 || monoMixTarget > 0.0 || width.active(); }

    // Solo Side: s' = w * MonoMaker (s); L = m + s', R = m - s'. Il Mid non viene toccato:
    // con L = R l'uscita e' identica all'ingresso, con Width 0 % L e R sono identici.
    void processStereoStage (double& l, double& r) noexcept
    {
        monoMix = approach (monoMix, monoMixTarget, rampStep);
        const double w = width.next();
        const double m = 0.5 * (l + r), s = 0.5 * (l - r);
        double s2 = s;
        if (monoMix > 0.0 && monoSections > 0)
        {
            double y = s;
            for (int k = 0; k < monoSections; ++k) y = monoState[(size_t) k].process (monoCoeffs[(size_t) k], y);
            s2 = s + monoMix * (y - s);
        }
        s2 *= w;
        l = m + s2;
        r = m - s2;
    }

    double sr = 48000.0, smoothCoef = 0.1, rampStep = 0.002;
    EqParams<NumBands> target {};
    std::array<Band, (size_t) NumBands> bands {};
    // Stadio stereo globale (Mono Maker + Width)
    std::array<SvfCoeffs, maxSections> monoCoeffs {};
    std::array<SvfState, maxSections> monoState {};
    int monoSections = 0;
    double monoLogF = std::log (120.0), monoMix = 0, monoMixTarget = 0;
    bool monoDirty = true;
    WidthSmoother width;
    int lastNumCh = maxChannels;
};
} // namespace spectra::dsp
