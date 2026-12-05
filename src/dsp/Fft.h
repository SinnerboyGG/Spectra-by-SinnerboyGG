// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
// FFT reale in double (radix-2 iterativa, C++ puro, nessuna dipendenza JUCE).
// Usata dal motore Linear Phase: progetto dei kernel e convoluzione partizionata.
// prepare() alloca; forward()/inverse() non allocano e non usano lock (thread audio ok).
//
// Trasformata reale di N punti calcolata con una complessa di N/2 punti
// (campioni pari = parte reale, dispari = parte immaginaria) + separazione dello spettro.

#include <cmath>
#include <complex>
#include <vector>

namespace spectra::dsp
{
class RealFft
{
public:
    // n: potenza di 2, >= 4.
    void prepare (int n)
    {
        size = n;
        half = n / 2;
        bitrev.assign ((size_t) half, 0);
        int bits = 0;
        while ((1 << bits) < half) ++bits;
        for (int i = 0; i < half; ++i)
        {
            int r = 0;
            for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            bitrev[(size_t) i] = r;
        }
        constexpr double twoPi = 6.283185307179586476925286766559;
        twiddle.resize ((size_t) std::max (1, half / 2));
        for (int k = 0; k < (int) twiddle.size(); ++k) twiddle[(size_t) k] = std::polar (1.0, -twoPi * k / half);
        post.resize ((size_t) half + 1);
        for (int k = 0; k <= half; ++k) post[(size_t) k] = std::polar (1.0, -twoPi * k / size);
        work.assign ((size_t) half, {});
    }

    int getSize() const noexcept { return size; }
    int numBins() const noexcept { return half + 1; }

    // x: N campioni reali -> re/im: N/2 + 1 bin (DFT senza scala).
    void forward (const double* x, double* re, double* im) noexcept
    {
        auto* z = work.data();
        for (int n = 0; n < half; ++n) z[(size_t) bitrev[(size_t) n]] = { x[2 * n], x[2 * n + 1] };
        transform (z, false);
        for (int k = 0; k <= half; ++k)
        {
            const auto zk = z[(size_t) (k == half ? 0 : k)];
            const auto zn = std::conj (z[(size_t) (k == 0 ? 0 : half - k)]);
            const auto even = 0.5 * (zk + zn);
            const auto odd = std::complex<double> (0.0, -0.5) * (zk - zn);
            const auto X = even + post[(size_t) k] * odd;
            re[k] = X.real();
            im[k] = X.imag();
        }
    }

    // re/im: N/2 + 1 bin -> x: N campioni reali (scala 1/N inclusa: inverse(forward(x)) == x).
    void inverse (const double* re, const double* im, double* x) noexcept
    {
        auto* z = work.data();
        for (int k = 0; k < half; ++k)
        {
            const std::complex<double> Xk (re[k], im[k]), Xn (re[half - k], -im[half - k]);
            const auto even = 0.5 * (Xk + Xn);
            const auto odd = 0.5 * (Xk - Xn) * std::conj (post[(size_t) k]);
            z[(size_t) bitrev[(size_t) k]] = even + std::complex<double> (0.0, 1.0) * odd;
        }
        transform (z, true);
        const double scale = 1.0 / half;
        for (int n = 0; n < half; ++n)
        {
            x[2 * n] = z[(size_t) n].real() * scale;
            x[2 * n + 1] = z[(size_t) n].imag() * scale;
        }
    }

private:
    // FFT complessa in-place su dati gia' in ordine bit-reversed.
    void transform (std::complex<double>* z, bool inv) const noexcept
    {
        for (int len = 2; len <= half; len <<= 1)
        {
            const int step = half / len, h = len / 2;
            for (int i = 0; i < half; i += len)
                for (int j = 0; j < h; ++j)
                {
                    auto w = twiddle[(size_t) (j * step)];
                    if (inv) w = std::conj (w);
                    const auto u = z[i + j], v = z[i + j + h] * w;
                    z[i + j] = u + v;
                    z[i + j + h] = u - v;
                }
        }
    }

    int size = 0, half = 0;
    std::vector<int> bitrev;
    std::vector<std::complex<double>> twiddle, post, work;
};
} // namespace spectra::dsp
