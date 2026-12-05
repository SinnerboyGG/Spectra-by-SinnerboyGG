// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
// Motore Linear Phase: un unico FIR a fase lineare per tutte le bande + EQ dinamico
// con kernel differenziali. Produce solo il "wet" (Mix, bypass e guadagno: DryWetMixer.h).
//
// Progetto del kernel (fuori dal thread audio, vedi design()):
//   modulo dal prototipo ANALOGICO ideale (AnalogBand) su una griglia densa (4x il kernel),
//   fase zero, IFFT, centratura, finestra di Kaiser (beta 9) applicata solo al 30 % finale
//   di ogni lato: la parte centrale resta intatta (risoluzione alle basse frequenze molto
//   migliore di una Kaiser intera a parita' di tap), la coda scende dolcemente a zero
//   (niente ripple di troncamento). Lunghezza dispari, simmetria esatta per costruzione.
// Convoluzione: overlap-save a partizioni uniformi (UPOLS) via FFT reale in double; la
//   linea di ritardo in frequenza (FDL) e' condivisa da tutti i kernel.
// Latenza = centro del kernel + una partizione (vedi LinearPhaseLayout), dichiarata alla DAW.
//
// Aggiornamento dei kernel senza click: due "slot" (attivo + di riserva). Un thread di
// lavoro (std::thread, mai il thread audio) progetta il nuovo kernel nello slot di riserva;
// il thread audio lo prende al confine di partizione e fa un crossfade di 20 ms tra le due
// convoluzioni (entrambe valide: la FDL ha gia' la storia dell'ingresso). In bounce offline
// (setOffline(true)) il kernel si calcola in modo sincrono: risultato deterministico.
//
// EQ dinamico (per banda b): K_b = H_statico * (|H_b(g+range)| / |H_b(g)| - 1), fase zero.
//   uscita = statico * x + somma_b alpha_b(t) * (K_b * x), alpha in [0, 1]:
//   esatto a riposo (alpha 0) e a range pieno (alpha 1); con
//   alpha = (10^(delta/20) - 1) / (10^(range/20) - 1) il guadagno e' esatto anche al centro
//   della banda per ogni delta intermedio. Il detector lavora sull'ingresso NON ritardato:
//   lookahead naturale, usato pari all'attacco (max la latenza); il resto e' riallineato.
//   Sorgente del detector per banda: canale o sidechain non ritardato (stesso percorso e
//   stesso lookahead), con la dissolvenza di DetectorInput. Il sidechain non entra mai nel FIR.
//
// Stereo / Mid / Side (bande Mid o Side, oppure Mono Maker attivo): il kernel lavora in dominio
//   M/S con due kernel, K_mid = H_stereo * H_mid e K_side = H_stereo * H_side * HP_mono (moduli a
//   fase zero: anche il Mono Maker e' a fase lineare). M = (L+R)/2 e S = (L-R)/2 si ottengono
//   dagli spettri di L e R gia' nella FDL (FDL M/S sempre aggiornata, costo trascurabile): il
//   crossfade tra un kernel L/R e uno M/S e' quindi quello di sempre. Sempre 2 convoluzioni.
//   Dinamica: il kernel differenziale di una banda vale solo nel suo dominio (Stereo: entrambi),
//   con H_statico di quel dominio. Ingresso mono: solo K_mid (M = segnale).
//   Senza bande M/S ne' Mono Maker resta il percorso L/R, identico a prima.
// Stereo Width: scalare sul Side dopo la convoluzione (esatto: tutto e' lineare), nessun kernel.
//
// Concorrenza: nessun lock e nessuna allocazione sul thread audio. Lo slot di riserva ha
// uno stato atomico (Free -> Writing -> Ready -> InUse -> Free): scrive solo chi vince la CAS.
// C++ puro, nessuna dipendenza da JUCE.

#include "Equalizer.h"
#include "Fft.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace spectra::dsp
{
// Dimensioni in campioni. Tutto scala con il sample rate (44,1/48k = 1, 88,2/96k = 2, ...),
// cosi' risoluzione in frequenza e latenza in ms restano le stesse.
struct LinearPhaseLayout
{
    static constexpr int numQualities = 4; // Low, Medium, High, Max
    static constexpr double kaiserBeta = 9.0;
    static constexpr double flatFraction = 0.7; // parte centrale piatta: risoluzione alle basse frequenze

    static int clampQuality (int q) noexcept { return std::clamp (q, 0, numQualities - 1); }
    static int rateScale (double sr) noexcept
    {
        int s = 1;
        while (s < 8 && sr > 48000.0 * s * 1.5) s *= 2;
        return s;
    }
    static int partitionSize (double sr) noexcept { return 256 * rateScale (sr); }
    // 2047 / 4095 / 8191 / 16383 tap a 48 kHz (dispari: centro intero).
    static int kernelLength (int q, double sr) noexcept { return (2048 << clampQuality (q)) * rateScale (sr) - 1; }
    static int kernelCentre (int q, double sr) noexcept { return (kernelLength (q, sr) - 1) / 2; }
    static int latency (int q, double sr) noexcept { return kernelCentre (q, sr) + partitionSize (sr); }
};

template <int NumBands>
class LinearPhaseEngine
{
public:
    static constexpr int maxChannels = 2;
    using Params = EqParams<NumBands>;
    using ParamSource = std::function<Params()>; // letta dal thread di lavoro (lock-free)

    LinearPhaseEngine() = default;
    ~LinearPhaseEngine() { stopWorker(); }
    LinearPhaseEngine (const LinearPhaseEngine&) = delete;
    LinearPhaseEngine& operator= (const LinearPhaseEngine&) = delete;

    // Alloca tutto (dimensionato per la qualita' Max) e progetta subito il kernel per p.
    // Fuori dal thread audio. source: se presente avvia il thread di lavoro.
    void prepare (double sampleRate, int quality, const Params& p, ParamSource paramSource = {})
    {
        stopWorker();
        sr = sampleRate;
        B = LinearPhaseLayout::partitionSize (sr);
        N = 2 * B;
        bins = B + 1;
        const int maxLen = LinearPhaseLayout::kernelLength (numQ - 1, sr);
        maxParts = (maxLen + 1) / B;
        fft.prepare (N);
        designFft.prepare (N); // FFT separata: il worker non tocca mai i buffer del thread audio

        for (int q = 0; q < numQ; ++q)
        {
            const int len = LinearPhaseLayout::kernelLength (q, sr), c = (len - 1) / 2;
            gridFft[(size_t) q].prepare (gridFactor * (len + 1));
            auto& w = windows[(size_t) q];
            w.resize ((size_t) c + 1);
            const double i0b = besselI0 (LinearPhaseLayout::kaiserBeta);
            const int flat = (int) (LinearPhaseLayout::flatFraction * c);
            for (int m = 0; m <= c; ++m)
            {
                const double r = m <= flat ? 0.0 : (double) (m - flat) / (double) (c - flat);
                w[(size_t) m] = besselI0 (LinearPhaseLayout::kaiserBeta * std::sqrt (std::max (0.0, 1.0 - r * r))) / i0b;
            }
        }
        const int gMax = gridFactor * (maxLen + 1);
        gridMag.assign ((size_t) gMax / 2 + 1, 0.0);
        gridMono.assign ((size_t) gMax / 2 + 1, 0.0);
        gridAux.assign ((size_t) gMax / 2 + 1, 0.0);
        gridZero.assign ((size_t) gMax / 2 + 1, 0.0);
        gridTime.assign ((size_t) gMax, 0.0);
        kernel.assign ((size_t) maxLen + 1, 0.0);
        partBuf.assign ((size_t) N, 0.0);

        const size_t kSize = (size_t) maxParts * (size_t) bins;
        for (auto& s : slots)
        {
            for (int d = 0; d < 2; ++d)
            {
                s.re[(size_t) d].assign (kSize, 0.0); s.im[(size_t) d].assign (kSize, 0.0);
                for (int b = 0; b < NumBands; ++b)
                {
                    s.dynRe[(size_t) d][(size_t) b].assign (kSize, 0.0);
                    s.dynIm[(size_t) d][(size_t) b].assign (kSize, 0.0);
                }
            }
            s.key = {}; s.dyn = {}; s.dynIn = {}; s.ms = false; s.partitions = 0;
        }
        for (int c = 0; c < maxChannels; ++c)
        {
            fdlRe[(size_t) c].assign (kSize, 0.0); fdlIm[(size_t) c].assign (kSize, 0.0);
            fdlMsRe[(size_t) c].assign (kSize, 0.0); fdlMsIm[(size_t) c].assign (kSize, 0.0);
            inBuf[(size_t) c].assign ((size_t) N, 0.0);
            for (int s = 0; s < 2; ++s)
            {
                outStat[(size_t) s][(size_t) c].assign ((size_t) B, 0.0);
                for (int b = 0; b < NumBands; ++b) outDyn[(size_t) s][(size_t) b][(size_t) c].assign ((size_t) B, 0.0);
            }
        }
        accRe.assign ((size_t) bins, 0.0); accIm.assign ((size_t) bins, 0.0);
        timeBuf.assign ((size_t) N, 0.0);

        int ringSize = 1;
        while (ringSize < LinearPhaseLayout::latency (numQ - 1, sr) / subBlock + 4) ringSize <<= 1;
        for (auto& d : det) { d.ring.assign ((size_t) ringSize, 0.0); d.input.prepare (sr); }
        ringMask = ringSize - 1;
        fadeLen = std::max (1, (int) std::lround (0.020 * sr));
        width.prepare (sr);

        quality = LinearPhaseLayout::clampQuality (quality);
        setParams (p);
        offline = false;
        enabled = true;
        requestedQuality = quality;
        activeQuality = quality;
        active = 0;
        activeIdx.store (0);
        spareState.store (Free);
        fading = false;
        design (0, p, makeKey (p, quality));
        reset();
        width.snap();
        if (paramSource) startWorker (std::move (paramSource));
    }

    // Azzera lo stato del flusso audio (non i kernel). Thread audio o a riposo.
    void reset() noexcept
    {
        if (fading) finishFade();
        for (int c = 0; c < maxChannels; ++c)
        {
            std::fill (fdlRe[(size_t) c].begin(), fdlRe[(size_t) c].end(), 0.0);
            std::fill (fdlIm[(size_t) c].begin(), fdlIm[(size_t) c].end(), 0.0);
            std::fill (fdlMsRe[(size_t) c].begin(), fdlMsRe[(size_t) c].end(), 0.0);
            std::fill (fdlMsIm[(size_t) c].begin(), fdlMsIm[(size_t) c].end(), 0.0);
            std::fill (inBuf[(size_t) c].begin(), inBuf[(size_t) c].end(), 0.0);
            for (int s = 0; s < 2; ++s)
            {
                std::fill (outStat[(size_t) s][(size_t) c].begin(), outStat[(size_t) s][(size_t) c].end(), 0.0);
                for (auto& o : outDyn[(size_t) s]) std::fill (o[(size_t) c].begin(), o[(size_t) c].end(), 0.0);
            }
        }
        for (auto& d : det)
        {
            d.env = 0; d.delayed = 0;
            std::fill (d.ring.begin(), d.ring.end(), 0.0);
        }
        for (int b = 0; b < NumBands; ++b) det[(size_t) b].input.reset (target.bands[(size_t) b].sidechain);
        for (auto& a : alpha) a.fill (0.0);
        for (auto& a : alphaStep) a.fill (0.0);
        pos = 0; fdlPos = 0; ringPos = 0; counter = 0;
    }

    // --- Thread audio ---------------------------------------------------------------
    void setParams (const Params& p) noexcept
    {
        target = p;
        const auto k = makeKey (p, 0);
        targetIdentity = isIdentityKey (k);
        targetIdentityMid = isIdentityKeyMid (k);
        width.setTarget (p.widthPercent);
    }

    // Bounce offline: kernel calcolati in modo sincrono sul thread che elabora.
    void setOffline (bool b) noexcept { offline.store (b, std::memory_order_relaxed); }

    // true se il wet coincide con l'ingresso ritardato (nessuna banda attiva): il mixer usa
    // allora il dry ritardato, bit-exact.
    // Ingresso mono: conta solo K_mid (bande Side, Mono Maker e Width non hanno effetto).
    bool isIdentity() const noexcept
    {
        if (fading) return false;
        const auto& sl = slots[(size_t) active];
        if (usedChannels == 1) return sl.identityMid && targetIdentityMid;
        return sl.identity && targetIdentity && ! width.active();
    }

    int getActiveQuality() const noexcept { return activeQuality; }
    int getLatency() const noexcept { return LinearPhaseLayout::latency (activeQuality, sr); }
    double dynamicDeltaDb (int band) const noexcept { return det[(size_t) band].delayed; }
    // Livello attuale del detector (dBFS, non ritardato), per il meter della soglia.
    double detectorLevelDb (int band) const noexcept { return 20.0 * std::log10 (std::max (det[(size_t) band].env, 1e-6)); }

    // C'e' gia' un kernel per la qualita' q (si puo' passare a q senza attese)?
    // Thread audio: libera anche uno slot pronto ma per una qualita' non piu' richiesta.
    bool pollReadyFor (int q) noexcept
    {
        if (offline.load (std::memory_order_relaxed)) return true;
        if (! fading && slots[(size_t) active].key.quality == q) return true;
        if (spareState.load (std::memory_order_acquire) == Ready)
        {
            if (slots[(size_t) (1 - active)].key.quality == q) return true;
            spareState.store (Free, std::memory_order_release); // vecchio: il worker ricalcola
        }
        return false;
    }

    // Passa alla qualita' q. Solo a uscita silenziata (cambio di modalita'): nuova latenza.
    void activate (int q) noexcept
    {
        q = LinearPhaseLayout::clampQuality (q);
        if (fading) finishFade();
        if (slots[(size_t) active].key.quality != q)
        {
            const bool ready = spareState.load (std::memory_order_acquire) == Ready && slots[(size_t) (1 - active)].key.quality == q;
            if (ready || designSync (makeKey (target, q)))
            {
                active = 1 - active;
                activeIdx.store (active, std::memory_order_relaxed);
                spareState.store (Free, std::memory_order_release);
            }
        }
        activeQuality = q;
        reset();
    }

    // sc (opzionale): sidechain non ritardato, allineato a ch; solo per i detector.
    template <typename T, typename S = double>
    void process (T* const* ch, int numCh, int numSamples, const S* const* sc = nullptr, int scCh = 0) noexcept
    {
        numCh = std::clamp (numCh, 0, maxChannels);
        if (numCh == 0) return;
        if (sc == nullptr) scCh = 0;
        usedChannels = numCh;
        for (int i = 0; i < numSamples; ++i)
        {
            if ((counter & (subBlock - 1)) == 0) updateDynamics();

            // Detector sull'ingresso (canale o sidechain) non ritardato (lookahead naturale).
            for (int b = 0; b < NumBands; ++b)
            {
                auto& d = det[(size_t) b];
                if (! d.active) continue;
                const double m = d.input.next (d.coeffs, d.sidechain, ch, numCh, sc, scCh, i, d.channel);
                d.env = m > d.env ? m + d.atk * (d.env - m) : m + d.rel * (d.env - m);
            }

            const double f = fading ? fadeGain() : 0.0;
            double y[maxChannels] = {}, yf[maxChannels] = {};
            for (int c = 0; c < numCh; ++c) inBuf[(size_t) c][(size_t) (B + pos)] = (double) ch[c][i];
            slotOutput (active, numCh, y);
            if (fading)
            {
                slotOutput (fadeTarget, numCh, yf);
                for (int c = 0; c < numCh; ++c) y[c] += f * (yf[c] - y[c]);
            }
            if (numCh == 2 && width.active()) // Stereo Width: scalare sul Side, Mid invariato
            {
                const double m = 0.5 * (y[0] + y[1]), sd = 0.5 * (y[0] - y[1]) * width.next();
                y[0] = m + sd;
                y[1] = m - sd;
            }
            for (int c = 0; c < numCh; ++c) ch[c][i] = (T) y[c];

            for (int s = 0; s < 2; ++s)
                for (int b = 0; b < NumBands; ++b) alpha[(size_t) s][(size_t) b] += alphaStep[(size_t) s][(size_t) b];
            if (fading && fadePos < fadeLen) ++fadePos;
            ++counter;
            if (++pos == B)
            {
                pos = 0;
                processPartition();
            }
        }
    }

    // --- Qualsiasi thread (di solito quello dei messaggi) ----------------------------
    // Qualita' desiderata: il worker prepara in anticipo il kernel, poi activate() la usa.
    void requestQuality (int q) noexcept { requestedQuality.store (LinearPhaseLayout::clampQuality (q)); }
    // Il worker lavora solo quando il motore serve (modalita' Linear Phase richiesta).
    void setEnabled (bool b) noexcept { enabled.store (b); }

private:
    static constexpr int numQ = LinearPhaseLayout::numQualities;
    static constexpr int gridFactor = 4; // griglia di progetto 4x: aliasing temporale trascurabile
    static constexpr int subBlock = 16;
    static constexpr int fieldsPerBand = 9;
    enum SpareState : int { Free = 0, Writing, Ready, InUse };

    // Tutto cio' che definisce i kernel: se non cambia, nessun ricalcolo.
    struct KernelKey
    {
        int quality = -1;
        std::array<float, (size_t) NumBands * fieldsPerBand> v {};
        float mono = 0.0f; // frequenza del Mono Maker, 0 = Off
        bool operator== (const KernelKey&) const = default;
    };

    struct Slot
    {
        KernelKey key;
        int partitions = 0;
        bool identity = true, identityMid = true;
        bool ms = false; // kernel in dominio M/S: [0] = K_mid, [1] = K_side; altrimenti solo [0] per L e R
        std::array<std::vector<double>, 2> re, im; // [partizione * bins + bin]
        std::array<std::array<std::vector<double>, (size_t) NumBands>, 2> dynRe, dynIm;
        std::array<bool, (size_t) NumBands> dyn {};                // la banda ha un kernel differenziale
        std::array<std::array<bool, (size_t) NumBands>, 2> dynIn {}; // ... nel dominio Mid [0] / Side [1]
        std::array<double, (size_t) NumBands> rangeDb {};
    };

    struct Detector
    {
        bool active = false;
        bool sidechain = false;
        ChannelMode channel = ChannelMode::Stereo;
        SvfCoeffs coeffs;
        DetectorInput input;
        double env = 0, atk = 0, rel = 0, delayed = 0;
        std::vector<double> ring; // delta (dB) per sotto-blocco, per il riallineamento
    };

    static bool bandIsNeutral (const BandParams& b) noexcept
    {
        return ! b.on || (typeUsesGain (b.type) && std::abs (b.gainDb) < 1e-4f && ! bandIsDynamic (b));
    }

    static KernelKey makeKey (const Params& p, int q) noexcept
    {
        KernelKey k;
        k.quality = q;
        for (int i = 0; i < NumBands; ++i)
        {
            const auto& b = p.bands[(size_t) i];
            if (bandIsNeutral (b)) continue;
            const bool dyn = bandIsDynamic (b);
            const bool cut = b.type == FilterType::LowCut || b.type == FilterType::HighCut;
            auto* v = k.v.data() + i * fieldsPerBand;
            v[0] = 1.0f; v[1] = (float) b.type; v[2] = b.freqHz; v[3] = typeUsesGain (b.type) ? b.gainDb : 0.0f;
            v[4] = b.q; v[5] = cut ? (float) b.slopeIndex : 0.0f; v[6] = dyn ? 1.0f : 0.0f; v[7] = dyn ? b.dynRangeDb : 0.0f;
            v[8] = (float) b.channel;
        }
        k.mono = monoMakerOn (p.monoFreqHz) ? p.monoFreqHz : 0.0f;
        return k;
    }

    static bool isIdentityKey (const KernelKey& k) noexcept
    {
        for (int i = 0; i < NumBands; ++i) if (k.v[(size_t) (i * fieldsPerBand)] > 0.5f) return false;
        return k.mono <= 0.0f;
    }

    // K_mid (o il kernel L/R) e' l'identita': nessuna banda non neutra Stereo o Mid.
    static bool isIdentityKeyMid (const KernelKey& k) noexcept
    {
        for (int i = 0; i < NumBands; ++i)
            if (k.v[(size_t) (i * fieldsPerBand)] > 0.5f && (ChannelMode) (int) k.v[(size_t) (i * fieldsPerBand + 8)] != ChannelMode::Side)
                return false;
        return true;
    }

    // Percorso M/S: almeno una banda (non neutra) Mid o Side, oppure Mono Maker attivo.
    static bool isMidSideKey (const KernelKey& k) noexcept
    {
        if (k.mono > 0.0f) return true;
        for (int i = 0; i < NumBands; ++i)
            if (k.v[(size_t) (i * fieldsPerBand)] > 0.5f && k.v[(size_t) (i * fieldsPerBand + 8)] > 0.5f) return true;
        return false;
    }

    static double besselI0 (double x) noexcept
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 64; ++k)
        {
            const double t = x / (2.0 * k);
            term *= t * t;
            sum += term;
            if (term < sum * 1e-17) break;
        }
        return sum;
    }

    // --- Progetto dei kernel (worker, prepare o sync offline: scrive solo chi ha lo slot) ---
    void design (int s, const Params& p, const KernelKey& key) noexcept
    {
        auto& slot = slots[(size_t) s];
        const int q = key.quality;
        auto& g = gridFft[(size_t) q];
        const int G = g.getSize(), nb = G / 2 + 1;

        std::array<AnalogBand, (size_t) NumBands> proto {}, full {};
        std::array<double, (size_t) NumBands> f0 {};
        std::array<bool, (size_t) NumBands> on {};
        std::array<ChannelMode, (size_t) NumBands> chan {};
        const bool ms = isMidSideKey (key);
        for (int b = 0; b < NumBands; ++b)
        {
            const auto& bp = p.bands[(size_t) b];
            slot.dyn[(size_t) b] = false;
            slot.dynIn[0][(size_t) b] = slot.dynIn[1][(size_t) b] = false;
            chan[(size_t) b] = (ChannelMode) (int) key.v[(size_t) (b * fieldsPerBand + 8)];
            if (key.v[(size_t) (b * fieldsPerBand)] < 0.5f) continue; // banda neutra
            on[(size_t) b] = true;
            proto[(size_t) b] = analogBand (bp.type, bp.q, bp.gainDb, bp.slopeIndex);
            f0[(size_t) b] = Equalizer<NumBands>::analogCentre (bp.freqHz, sr);
            if (bandIsDynamic (bp))
            {
                full[(size_t) b] = analogBand (bp.type, bp.q, bp.gainDb + bp.dynRangeDb, bp.slopeIndex);
                slot.dyn[(size_t) b] = std::abs (bp.dynRangeDb) > 1e-3f;
                slot.rangeDb[(size_t) b] = bp.dynRangeDb;
            }
        }

        const double df = sr / G;
        if (ms && key.mono > 0.0f) // Mono Maker: passa-alto analogico 24 dB/ott, solo nel kernel del Side
        {
            const auto hp = analogBand (FilterType::LowCut, monoMakerQ, 0.0, monoMakerSlopeIndex);
            const double fm = Equalizer<NumBands>::analogCentre (key.mono, sr);
            for (int k = 0; k < nb; ++k) gridMono[(size_t) k] = hp.magnitude (k * df / fm);
        }
        // Percorso L/R: un solo dominio con tutte le bande. Percorso M/S: dominio 0 = Mid, 1 = Side.
        for (int dom = 0; dom < (ms ? 2 : 1); ++dom)
        {
            const auto domain = dom == 0 ? ChannelMode::Mid : ChannelMode::Side;
            auto inDomain = [&] (int b) { return ! ms || chan[(size_t) b] == ChannelMode::Stereo || chan[(size_t) b] == domain; };
            for (int k = 0; k < nb; ++k)
            {
                double m = 1.0;
                for (int b = 0; b < NumBands; ++b)
                    if (on[(size_t) b] && inDomain (b)) m *= proto[(size_t) b].magnitude (k * df / f0[(size_t) b]);
                if (ms && dom == 1 && key.mono > 0.0f) m *= gridMono[(size_t) k];
                gridMag[(size_t) k] = m;
            }
            synthesize (q, gridMag.data(), slot.re[(size_t) dom].data(), slot.im[(size_t) dom].data());

            for (int b = 0; b < NumBands; ++b)
            {
                if (! slot.dyn[(size_t) b] || ! inDomain (b)) continue;
                for (int k = 0; k < nb; ++k)
                {
                    const double W = k * df / f0[(size_t) b];
                    const double ratio = full[(size_t) b].magnitude (W) / std::max (proto[(size_t) b].magnitude (W), 1e-30);
                    gridAux[(size_t) k] = gridMag[(size_t) k] * (ratio - 1.0);
                }
                synthesize (q, gridAux.data(), slot.dynRe[(size_t) dom][(size_t) b].data(), slot.dynIm[(size_t) dom][(size_t) b].data());
                slot.dynIn[(size_t) dom][(size_t) b] = true;
            }
        }

        slot.ms = ms;
        slot.partitions = (LinearPhaseLayout::kernelLength (q, sr) + 1) / B;
        slot.identity = isIdentityKey (key);
        slot.identityMid = isIdentityKeyMid (key);
        slot.key = key;
    }

    // Modulo a fase zero -> kernel simmetrico finestrato -> spettri delle partizioni.
    void synthesize (int q, const double* mag, double* outRe, double* outIm) noexcept
    {
        auto& g = gridFft[(size_t) q];
        const int G = g.getSize();
        g.inverse (mag, gridZero.data(), gridTime.data());
        const int len = LinearPhaseLayout::kernelLength (q, sr), c = (len - 1) / 2;
        const auto& w = windows[(size_t) q];
        for (int m = 0; m <= c; ++m)
        {
            // Media dei due lati: simmetria esatta anche con l'arrotondamento della IFFT.
            const double h = 0.5 * (gridTime[(size_t) m] + gridTime[(size_t) ((G - m) % G)]) * w[(size_t) m];
            kernel[(size_t) (c + m)] = h;
            kernel[(size_t) (c - m)] = h;
        }
        kernel[(size_t) len] = 0.0; // completa l'ultima partizione
        const int parts = (len + 1) / B;
        for (int p = 0; p < parts; ++p)
        {
            std::copy (kernel.begin() + p * B, kernel.begin() + (p + 1) * B, partBuf.begin());
            std::fill (partBuf.begin() + B, partBuf.end(), 0.0);
            designFft.forward (partBuf.data(), outRe + (size_t) p * (size_t) bins, outIm + (size_t) p * (size_t) bins);
        }
    }

    // Progetto sincrono nello slot di riserva (thread audio: solo offline o a uscita silenziata).
    bool designSync (const KernelKey& key) noexcept
    {
        for (;;)
        {
            int st = spareState.load (std::memory_order_acquire);
            if (st == Writing) { std::this_thread::yield(); continue; } // il worker sta finendo
            if (st == InUse) return false;
            if (spareState.compare_exchange_weak (st, Writing, std::memory_order_acq_rel)) break;
        }
        design (1 - active, target, key);
        spareState.store (Ready, std::memory_order_release);
        return true;
    }

    // --- Thread di lavoro -------------------------------------------------------------
    void startWorker (ParamSource src)
    {
        source = std::move (src);
        { std::lock_guard<std::mutex> lk (mtx); running = true; }
        worker = std::thread ([this] { workerLoop(); });
    }

    void stopWorker()
    {
        { std::lock_guard<std::mutex> lk (mtx); running = false; }
        cv.notify_all();
        if (worker.joinable()) worker.join();
    }

    void workerLoop()
    {
        std::unique_lock<std::mutex> lk (mtx);
        while (running)
        {
            cv.wait_for (lk, std::chrono::milliseconds (8)); // polling leggero dei parametri
            if (! running) break;
            lk.unlock();
            workerUpdate();
            lk.lock();
        }
    }

    void workerUpdate()
    {
        if (! enabled.load() || offline.load (std::memory_order_relaxed)) return;
        if (spareState.load (std::memory_order_acquire) != Free) return;
        const Params p = source();
        const auto key = makeKey (p, requestedQuality.load());
        if (slots[(size_t) activeIdx.load (std::memory_order_acquire)].key == key) return;
        int expected = Free;
        if (! spareState.compare_exchange_strong (expected, Writing, std::memory_order_acq_rel)) return;
        // Ora lo slot di riserva e' nostro e l'attivo non puo' cambiare: si rilegge l'indice.
        const int a = activeIdx.load (std::memory_order_acquire);
        if (slots[(size_t) a].key == key) { spareState.store (Free, std::memory_order_release); return; }
        design (1 - a, p, key);
        spareState.store (Ready, std::memory_order_release);
    }

    // --- Flusso audio -------------------------------------------------------------------
    double fadeGain() const noexcept
    {
        const double s = std::sin (0.5 * pi * (double) fadePos / (double) fadeLen);
        return s * s; // raised-cosine: somma costante, nessun buco di livello
    }

    void startFade (int s) noexcept
    {
        spareState.store (InUse, std::memory_order_relaxed);
        fadeTarget = s;
        fadePos = 0;
        fading = true;
        alpha[(size_t) s] = alpha[(size_t) active]; // stessa dinamica di partenza
        alphaStep[(size_t) s].fill (0.0);
    }

    void finishFade() noexcept
    {
        active = fadeTarget;
        activeIdx.store (active, std::memory_order_relaxed);
        fading = false;
        spareState.store (Free, std::memory_order_release);
    }

    void pickUpKernel() noexcept
    {
        const int spare = 1 - active;
        if (offline.load (std::memory_order_relaxed))
        {
            const auto want = makeKey (target, activeQuality);
            if (slots[(size_t) active].key == want) return;
            if (spareState.load (std::memory_order_acquire) == Ready && slots[(size_t) spare].key == want) { startFade (spare); return; }
            if (designSync (want)) startFade (spare);
            return;
        }
        if (spareState.load (std::memory_order_acquire) != Ready) return;
        if (slots[(size_t) spare].key.quality == activeQuality) startFade (spare);
        else if (slots[(size_t) spare].key.quality != requestedQuality.load (std::memory_order_relaxed))
            spareState.store (Free, std::memory_order_release); // qualita' superata: il worker ricalcola
    }

    // Uscita (L, R o mono) dello slot s al campione corrente. Slot M/S: le convoluzioni
    // danno M' e S', qui decodificati (L = M'+S', R = M'-S'); ingresso mono: solo M'.
    void slotOutput (int s, int numCh, double* out) const noexcept
    {
        const auto& sl = slots[(size_t) s];
        for (int c = 0; c < numCh; ++c)
        {
            const int dom = sl.ms ? c : 0;
            double y = outStat[(size_t) s][(size_t) c][(size_t) pos];
            for (int b = 0; b < NumBands; ++b)
                if (sl.dynIn[(size_t) dom][(size_t) b])
                    y += alpha[(size_t) s][(size_t) b] * outDyn[(size_t) s][(size_t) b][(size_t) c][(size_t) pos];
            out[c] = y;
        }
        if (sl.ms && numCh == 2)
        {
            const double m = out[0], sd = out[1];
            out[0] = m + sd;
            out[1] = m - sd;
        }
    }

    void processPartition() noexcept
    {
        if (fading && fadePos >= fadeLen) finishFade();
        if (! fading) pickUpKernel();

        const size_t off = (size_t) fdlPos * (size_t) bins;
        for (int c = 0; c < usedChannels; ++c)
        {
            auto& in = inBuf[(size_t) c];
            fft.forward (in.data(), fdlRe[(size_t) c].data() + off, fdlIm[(size_t) c].data() + off);
            std::copy (in.begin() + B, in.end(), in.begin()); // overlap-save: meta' vecchia
        }
        if (usedChannels == 2) // FDL M/S, sempre aggiornata: un kernel M/S puo' entrare in ogni momento
        {
            for (int k = 0; k < bins; ++k)
            {
                const size_t j = off + (size_t) k;
                const double lr = fdlRe[0][j], li = fdlIm[0][j], rr = fdlRe[1][j], ri = fdlIm[1][j];
                fdlMsRe[0][j] = 0.5 * (lr + rr); fdlMsIm[0][j] = 0.5 * (li + ri);
                fdlMsRe[1][j] = 0.5 * (lr - rr); fdlMsIm[1][j] = 0.5 * (li - ri);
            }
        }
        for (int c = 0; c < usedChannels; ++c)
        {
            convolveSlot (active, c);
            if (fading) convolveSlot (fadeTarget, c);
        }
        fdlPos = (fdlPos + 1) % maxParts;
    }

    void convolveSlot (int s, int c) noexcept
    {
        const auto& sl = slots[(size_t) s];
        // Slot M/S con ingresso stereo: M e S dalla FDL M/S; ingresso mono: M = segnale (FDL L/R).
        const int dom = sl.ms ? c : 0;
        const bool msIn = sl.ms && usedChannels == 2;
        const auto& fr = msIn ? fdlMsRe[(size_t) c] : fdlRe[(size_t) c];
        const auto& fi = msIn ? fdlMsIm[(size_t) c] : fdlIm[(size_t) c];
        convolve (sl.re[(size_t) dom].data(), sl.im[(size_t) dom].data(), sl.partitions, fr, fi, outStat[(size_t) s][(size_t) c].data());
        for (int b = 0; b < NumBands; ++b)
            if (sl.dynIn[(size_t) dom][(size_t) b])
                convolve (sl.dynRe[(size_t) dom][(size_t) b].data(), sl.dynIm[(size_t) dom][(size_t) b].data(), sl.partitions, fr, fi,
                          outDyn[(size_t) s][(size_t) b][(size_t) c].data());
    }

    void convolve (const double* kr, const double* ki, int parts, const std::vector<double>& fdlR, const std::vector<double>& fdlI,
                   double* out) noexcept
    {
        std::fill (accRe.begin(), accRe.end(), 0.0);
        std::fill (accIm.begin(), accIm.end(), 0.0);
        double* ar = accRe.data();
        double* ai = accIm.data();
        for (int p = 0; p < parts; ++p)
        {
            const size_t fo = (size_t) ((fdlPos - p + maxParts) % maxParts) * (size_t) bins, ko = (size_t) p * (size_t) bins;
            const double* xr = fdlR.data() + fo;
            const double* xi = fdlI.data() + fo;
            const double* hr = kr + ko;
            const double* hi = ki + ko;
            for (int k = 0; k < bins; ++k)
            {
                ar[k] += xr[k] * hr[k] - xi[k] * hi[k];
                ai[k] += xr[k] * hi[k] + xi[k] * hr[k];
            }
        }
        fft.inverse (ar, ai, timeBuf.data());
        std::copy (timeBuf.begin() + B, timeBuf.end(), out);
    }

    // Ogni 16 campioni: livello -> delta (dB), riallineato al segnale in uscita, -> alpha per slot.
    void updateDynamics() noexcept
    {
        const int lat = getLatency();
        for (int b = 0; b < NumBands; ++b)
        {
            auto& d = det[(size_t) b];
            const auto& t = target.bands[(size_t) b];
            double delta = 0;
            if (bandIsDynamic (t))
            {
                if (! d.active) { d.input.reset (t.sidechain); d.env = 0; d.active = true; }
                d.sidechain = t.sidechain;
                d.channel = t.channel;
                d.coeffs = detectorFilter (t.type, t.freqHz, t.q, sr);
                d.atk = std::exp (-1.0 / (std::max (0.05, (double) t.attackMs) * 0.001 * sr));
                d.rel = std::exp (-1.0 / (std::max (1.0, (double) t.releaseMs) * 0.001 * sr));
                delta = d.input.smoothDelta (dsp::dynamicDeltaDb (20.0 * std::log10 (std::max (d.env, 1e-12)), t.thresholdDb, t.dynRangeDb),
                                             subBlock);
            }
            else
            {
                d.active = false; d.env = 0;
            }
            // Lookahead = attacco (al massimo la latenza): il guadagno arriva insieme al transiente.
            const int look = std::min (lat, (int) (std::max (0.0f, t.attackMs) * 0.001 * sr));
            const int delaySub = (lat - look) / subBlock;
            d.ring[(size_t) ringPos] = delta;
            d.delayed = d.ring[(size_t) ((ringPos - delaySub) & ringMask)];

            // Solo gli slot in uso: quello di riserva puo' essere in scrittura dal worker.
            for (int s = 0; s < 2; ++s)
            {
                if (s != active && ! (fading && s == fadeTarget)) continue;
                const auto& sl = slots[(size_t) s];
                double a = 0;
                if (sl.dyn[(size_t) b])
                {
                    const double den = std::pow (10.0, sl.rangeDb[(size_t) b] / 20.0) - 1.0;
                    a = std::clamp ((std::pow (10.0, d.delayed / 20.0) - 1.0) / den, 0.0, 1.0);
                }
                alphaStep[(size_t) s][(size_t) b] = (a - alpha[(size_t) s][(size_t) b]) / subBlock;
            }
        }
        ringPos = (ringPos + 1) & ringMask;
    }

    double sr = 48000.0;
    int B = 256, N = 512, bins = 257, maxParts = 0, fadeLen = 960;
    RealFft fft, designFft; // fft: solo thread audio; designFft: solo chi progetta (slot di riserva)
    std::array<RealFft, (size_t) numQ> gridFft;
    std::array<std::vector<double>, (size_t) numQ> windows;
    std::vector<double> gridMag, gridMono, gridAux, gridZero, gridTime, kernel, partBuf;

    std::array<Slot, 2> slots;
    int active = 0, fadeTarget = 1, fadePos = 0, activeQuality = 1;
    bool fading = false;
    std::atomic<int> activeIdx { 0 }, spareState { Free }, requestedQuality { 1 };
    std::atomic<bool> offline { false }, enabled { true };

    Params target {};
    bool targetIdentity = true, targetIdentityMid = true;
    std::array<std::vector<double>, maxChannels> fdlRe, fdlIm, fdlMsRe, fdlMsIm, inBuf;
    WidthSmoother width;
    std::vector<double> accRe, accIm, timeBuf;
    std::array<std::array<std::vector<double>, maxChannels>, 2> outStat;
    std::array<std::array<std::array<std::vector<double>, maxChannels>, (size_t) NumBands>, 2> outDyn;
    int pos = 0, fdlPos = 0, usedChannels = 0;
    unsigned counter = 0;

    std::array<Detector, (size_t) NumBands> det;
    std::array<std::array<double, (size_t) NumBands>, 2> alpha {}, alphaStep {};
    int ringMask = 0, ringPos = 0;

    ParamSource source;
    std::thread worker;
    std::mutex mtx;
    std::condition_variable cv;
    bool running = false;
};
} // namespace spectra::dsp
