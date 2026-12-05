// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
// Analisi spettrale e rilevamento conflitti.
// Il thread audio scrive soltanto in FIFO lock-free (costo trascurabile, ZERO
// latenza sul percorso audio). FFT e calcoli girano sul thread UI e solo quando
// l'editor e' aperto.
#include <juce_dsp/juce_dsp.h>
#include <array>

namespace spectra
{
class AnalyzerFifo
{
public:
    explicit AnalyzerFifo (int capacity = 1 << 15) : fifo (capacity), data ((size_t) capacity, 0.0f) {}

    // Thread audio: wait-free. Se la UI e' chiusa o in ritardo, i campioni in eccesso vengono scartati.
    void push (const float* src, int n) noexcept
    {
        const auto scope = fifo.write (std::min (n, fifo.getFreeSpace()));
        if (scope.blockSize1 > 0) std::copy_n (src, scope.blockSize1, data.data() + scope.startIndex1);
        if (scope.blockSize2 > 0) std::copy_n (src + scope.blockSize1, scope.blockSize2, data.data() + scope.startIndex2);
    }

    // Thread UI.
    template <typename Fn> void pull (Fn&& fn)
    {
        const auto scope = fifo.read (fifo.getNumReady());
        if (scope.blockSize1 > 0) fn (data.data() + scope.startIndex1, scope.blockSize1);
        if (scope.blockSize2 > 0) fn (data.data() + scope.startIndex2, scope.blockSize2);
    }

private:
    juce::AbstractFifo fifo;
    std::vector<float> data;
};

class SpectrumAnalyzer
{
public:
    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder; // 4096 punti
    static constexpr int numPoints = 320;                         // punti log 20 Hz..20 kHz
    static constexpr float minHz = 20.0f, maxHz = 20000.0f, floorDb = -96.0f;

    struct Input { AnalyzerFifo* pre; AnalyzerFifo* post; AnalyzerFifo* side; };
    struct Result
    {
        std::array<float, numPoints> main {}, side {}, conflict {};
        bool sideActive = false;
    };

    SpectrumAnalyzer();
    void update (const Input& in, double sampleRate, bool usePost, float sensitivity01, bool sideActive);
    const Result& result() const noexcept { return res; }

    static float pointToHz (int i) noexcept { return minHz * std::pow (maxHz / minHz, (float) i / (numPoints - 1)); }

private:
    struct Channel
    {
        std::array<float, fftSize> history {};
        int writePos = 0;
        std::array<float, numPoints> smoothed {};
        void feed (const float* d, int n) noexcept;
    };
    void analyse (Channel& ch, double sr);

    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann, false };
    std::array<float, fftSize * 2> work {};
    Channel pre, post, side;
    float preRef = floorDb, sideRef = floorDb;
    Result res;
};
} // namespace spectra
