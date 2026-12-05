// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
// Stadio finale, sempre al sample rate dell'host:
//   dry ritardato (linea di ritardo = latenza dichiarata) -> Mix dry/wet -> guadagno d'uscita,
//   con bypass morbido. Il dry passa SEMPRE nella stessa linea di ritardo, anche in bypass:
//   la latenza resta identica in ogni stato (niente salti di allineamento ne' comb).
//
// Garanzie (verificate dai test): con Mix 0 %, in bypass oppure con EQ identita' (bande
// neutre) e guadagno 0 dB, l'uscita e' IDENTICA bit per bit all'ingresso ritardato.
//
// prepare() alloca (fuori dal thread audio); process() non alloca e non usa lock. C++ puro.

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace spectra::dsp
{
struct MixParams
{
    double mix = 1.0;         // 0 = solo dry, 1 = solo wet
    double outputGainDb = 0.0;
    bool bypass = false;
};

class DryWetMixer
{
public:
    static constexpr int maxChannels = 2;

    // maxDelaySamples: latenza massima che potra' essere richiesta con setDelay().
    void prepare (double sampleRate, int maxDelaySamples, const MixParams& initial)
    {
        int size = 1;
        while (size < maxDelaySamples + 1) size <<= 1;
        for (auto& r : ring) r.assign ((size_t) size, 0.0);
        mask = size - 1;
        maxDelay = maxDelaySamples;
        rampStep = 1.0 / (0.010 * sampleRate);          // 10 ms (bypass, EQ identita')
        smoothCoef = 1.0 - std::exp (-1.0 / (0.020 * sampleRate)); // 20 ms (Mix, guadagno)
        fadeStep = 1.0 / (0.005 * sampleRate);          // 5 ms (cambio modalita')
        delay = std::min (delay, maxDelay);
        bypassAmt = initial.bypass ? 0.0 : 1.0;
        mix = std::clamp (initial.mix, 0.0, 1.0);
        gain = dbToGain (initial.outputGainDb);
        wetSel = 1.0;
        fade = fadeTarget = 1.0;
        reset();
    }

    void reset() noexcept
    {
        for (auto& r : ring) std::fill (r.begin(), r.end(), 0.0);
        writePos = 0;
        primed = false; // il primo blocco dopo un reset parte gia' sui target (niente rampe)
    }

    // Da chiamare solo a riposo (prepare) o a uscita silenziata (vedi fadeOut): azzera la linea.
    void setDelay (int samples) noexcept
    {
        delay = std::clamp (samples, 0, maxDelay);
        reset();
    }
    int getDelay() const noexcept { return delay; }

    // Dissolvenza dell'intera uscita, per i cambi di modalita' (nuova latenza, filtri azzerati).
    void fadeOut() noexcept { fadeTarget = 0.0; }
    void fadeIn() noexcept  { fadeTarget = 1.0; }
    bool isSilent() const noexcept { return fade <= 0.0 && fadeTarget <= 0.0; }

    // dry: ingresso originale (non elaborato). io: in ingresso il wet (allineato al dry
    // ritardato), in uscita il risultato. wetIsIdentity: l'EQ e' neutro, quindi si usa il
    // dry ritardato (bit-exact) al posto del wet, con dissolvenza di 10 ms.
    // postTap (opzionale): somma mono dopo Mix e bypass, PRIMA del guadagno d'uscita.
    // delayedDryTap (opzionale): somma mono del dry ritardato (RTA "Pre" allineato).
    template <typename TDry, typename TIo>
    void process (const TDry* const* dry, TIo* const* io, int numCh, int numSamples, const MixParams& p,
                  bool wetIsIdentity, float* postTap = nullptr, float* delayedDryTap = nullptr) noexcept
    {
        numCh = std::clamp (numCh, 0, maxChannels);
        const double mixTarget = std::clamp (p.mix, 0.0, 1.0);
        const double gainTarget = dbToGain (p.outputGainDb);
        const double bypassTarget = p.bypass ? 0.0 : 1.0;
        const double selTarget = wetIsIdentity ? 0.0 : 1.0;
        const double scale = numCh > 0 ? 1.0 / numCh : 0.0;
        if (! primed)
        {
            bypassAmt = bypassTarget; wetSel = selTarget; mix = mixTarget; gain = gainTarget;
            primed = true;
        }

        for (int i = 0; i < numSamples; ++i)
        {
            bypassAmt = approach (bypassAmt, bypassTarget, rampStep);
            wetSel = approach (wetSel, selTarget, rampStep);
            fade = approach (fade, fadeTarget, fadeStep);
            smooth (mix, mixTarget, smoothCoef, 1e-7);
            smooth (gain, gainTarget, smoothCoef, 1e-9);

            const int rp = (writePos - delay) & mask;
            double tap = 0, dryTap = 0;
            for (int c = 0; c < numCh; ++c)
            {
                auto& r = ring[(size_t) c];
                r[(size_t) writePos] = (double) dry[c][i];
                const double d = r[(size_t) rp];
                // Con wetSel = 0 l'espressione vale esattamente d (bit-exact).
                const double wet = wetSel >= 1.0 ? (double) io[c][i] : d + wetSel * ((double) io[c][i] - d);
                const double mixed = mix <= 0.0 ? d : mix >= 1.0 ? wet : (1.0 - mix) * d + mix * wet;
                const double pre = d + bypassAmt * (mixed - d);           // dopo bypass, prima del guadagno
                const double out = d + bypassAmt * (mixed * gain - d);
                io[c][i] = (TIo) (fade >= 1.0 ? out : out * fade);
                tap += pre;
                dryTap += d;
            }
            writePos = (writePos + 1) & mask;
            if (postTap != nullptr)       postTap[i] = (float) (tap * scale);
            if (delayedDryTap != nullptr) delayedDryTap[i] = (float) (dryTap * scale);
        }
    }

private:
    static double dbToGain (double db) noexcept { return std::pow (10.0, db / 20.0); } // 0 dB -> esattamente 1.0

    static double approach (double v, double t, double step) noexcept
    {
        return v < t ? std::min (v + step, t) : std::max (v - step, t);
    }

    // Smoothing esponenziale che aggancia ESATTAMENTE il target (necessario per il null test).
    static void smooth (double& v, double t, double coef, double eps) noexcept
    {
        v += (t - v) * coef;
        if (std::abs (t - v) < eps) v = t;
    }

    std::array<std::vector<double>, maxChannels> ring;
    int mask = 0, writePos = 0, delay = 0, maxDelay = 0;
    double rampStep = 0.002, smoothCoef = 0.001, fadeStep = 0.004;
    bool primed = false;
    double bypassAmt = 1.0, mix = 1.0, gain = 1.0, wetSel = 1.0, fade = 1.0, fadeTarget = 1.0;
};

// Ritardo intero mono (tap dell'analizzatore, es. sidechain allineato all'uscita).
class MonoDelay
{
public:
    void prepare (int maxDelaySamples)
    {
        int size = 1;
        while (size < maxDelaySamples + 1) size <<= 1;
        buf.assign ((size_t) size, 0.0f);
        mask = size - 1; maxDelay = maxDelaySamples; delay = std::min (delay, maxDelay); pos = 0;
    }
    void setDelay (int samples) noexcept { delay = std::clamp (samples, 0, maxDelay); std::fill (buf.begin(), buf.end(), 0.0f); }
    void process (float* x, int n) noexcept
    {
        if (delay == 0 || buf.empty()) return;
        for (int i = 0; i < n; ++i)
        {
            buf[(size_t) pos] = x[i];
            x[i] = buf[(size_t) ((pos - delay) & mask)];
            pos = (pos + 1) & mask;
        }
    }

private:
    std::vector<float> buf;
    int mask = 0, pos = 0, delay = 0, maxDelay = 0;
};
} // namespace spectra::dsp
