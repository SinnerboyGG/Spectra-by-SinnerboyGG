// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#include "SpectrumAnalyzer.h"

namespace spectra
{
namespace
{
    float smoothstep (float e0, float e1, float x) noexcept
    {
        const float t = juce::jlimit (0.0f, 1.0f, (x - e0) / (e1 - e0));
        return t * t * (3.0f - 2.0f * t);
    }
}

SpectrumAnalyzer::SpectrumAnalyzer()
{
    for (auto* c : { &pre, &post, &side }) c->smoothed.fill (floorDb);
    res.main.fill (floorDb);
    res.side.fill (floorDb);
}

void SpectrumAnalyzer::Channel::feed (const float* d, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        history[(size_t) writePos] = d[i];
        writePos = (writePos + 1) & (fftSize - 1);
    }
}

void SpectrumAnalyzer::analyse (Channel& ch, double sr)
{
    // Copia lineare dell'ultima finestra (dal piu' vecchio al piu' recente).
    for (int i = 0; i < fftSize; ++i)
        work[(size_t) i] = ch.history[(size_t) ((ch.writePos + i) & (fftSize - 1))];
    std::fill (work.begin() + fftSize, work.end(), 0.0f);
    window.multiplyWithWindowingTable (work.data(), (size_t) fftSize);
    fft.performFrequencyOnlyForwardTransform (work.data(), true);

    const float norm = 4.0f / fftSize; // seno a 0 dBFS => ~0 dB
    const float binHz = (float) sr / fftSize;
    const float halfStep = std::pow (maxHz / minHz, 0.5f / (numPoints - 1));

    for (int p = 0; p < numPoints; ++p)
    {
        const float f = pointToHz (p);
        const float lo = f / halfStep / binHz, hi = f * halfStep / binHz;
        float mag;
        if (hi - lo < 1.0f) // bassi: interpolazione tra bin
        {
            const float b = juce::jlimit (0.0f, (float) (fftSize / 2 - 2), f / binHz);
            const int i0 = (int) b;
            mag = juce::jmap (b - (float) i0, work[(size_t) i0], work[(size_t) i0 + 1]);
        }
        else // alti: massimo dei bin nella banda del punto
        {
            mag = 0.0f;
            for (int b = (int) std::ceil (lo); b <= (int) hi && b < fftSize / 2; ++b)
                mag = std::max (mag, work[(size_t) b]);
        }
        // Tilt +4.5 dB/ottava (rif. 1 kHz): il rumore rosa/mix musicali appaiono ~piatti.
        float db = juce::Decibels::gainToDecibels (mag * norm, floorDb) + 4.5f * std::log2 (f / 1000.0f);
        db = std::max (db, floorDb);

        auto& s = ch.smoothed[(size_t) p];
        s += (db - s) * (db > s ? 0.6f : 0.12f); // attacco rapido, rilascio lento
    }
}

void SpectrumAnalyzer::update (const Input& in, double sr, bool usePost, float sens, bool sideActive)
{
    in.pre->pull  ([this] (const float* d, int n) { pre.feed (d, n); });
    in.post->pull ([this] (const float* d, int n) { post.feed (d, n); });
    in.side->pull ([this] (const float* d, int n) { side.feed (d, n); });

    analyse (pre, sr);
    if (usePost) analyse (post, sr);
    if (sideActive) analyse (side, sr);

    const auto& main = usePost ? post.smoothed : pre.smoothed;
    res.main = main;
    res.side = side.smoothed;
    res.sideActive = sideActive;

    // Riferimenti di livello con peak-hold lento. Il riferimento del segnale
    // principale viene SEMPRE dal Pre: cosi' in modalita' Post un taglio
    // dell'EQ abbassa davvero il punteggio di conflitto.
    auto peakHold = [] (float& ref, const std::array<float, numPoints>& a)
    {
        const float m = *std::max_element (a.begin(), a.end());
        ref = m > ref ? m : ref - 0.3f;
    };
    peakHold (preRef, pre.smoothed);
    peakHold (sideRef, side.smoothed);

    // Finestra di presenza: con sensibilita' alta si considerano anche livelli piu' bassi.
    const float lo = -12.0f - 30.0f * sens, hi = lo + 15.0f;
    constexpr int envRadius = 16; // ~1/2 ottava su 320 punti

    for (int p = 0; p < numPoints; ++p)
    {
        float target = 0.0f;
        if (sideActive)
        {
            // Prominenza = quanto un punto sporge dal proprio inviluppo locale (risonanza).
            auto prominence = [p] (const std::array<float, numPoints>& a)
            {
                float sum = 0.0f; int cnt = 0;
                for (int k = std::max (0, p - envRadius); k <= std::min (numPoints - 1, p + envRadius); ++k) { sum += a[(size_t) k]; ++cnt; }
                return a[(size_t) p] - sum / (float) cnt;
            };
            const float presM = smoothstep (lo, hi, main[(size_t) p] - preRef);
            const float presS = smoothstep (lo, hi, side.smoothed[(size_t) p] - sideRef);
            // La risonanza del MAIN pesa di piu': e' quella che l'EQ puo' correggere,
            // quindi un taglio in modalita' Post fa calare nettamente il rosso.
            const float resoM = smoothstep (0.0f, 8.0f, prominence (main));
            const float resoS = smoothstep (0.0f, 8.0f, prominence (side.smoothed));
            target = presM * presS * (0.15f + 0.85f * resoM * (0.5f + 0.5f * resoS));
        }
        auto& c = res.conflict[(size_t) p];
        c += (target - c) * 0.3f;
    }
}
} // namespace spectra
