// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
// Progetto dei filtri "analog-matched" a zero latenza.
//
// Problema dei biquad classici (trasformata bilineare): verso Nyquist la risposta
// si deforma ("cramping"): campane che si stringono, shelf che cambiano forma.
// Soluzione (M. Vicanek, "Matched Second Order Digital Filters", 2016):
//  1. poli digitali = mappatura esatta dei poli analogici (z = e^{sT});
//  2. zeri scelti in modo che il modulo digitale coincida con quello analogico
//     a DC, a Nyquist e alla frequenza caratteristica.
// Risultato: la risposta segue il prototipo analogico fino a Nyquist, senza
// oversampling e quindi senza latenza. Fase minima.
// Ogni sezione viene poi eseguita con la struttura SVF (vedi SvfFilter.h).

#include "SvfFilter.h"
#include <array>

namespace spectra::dsp
{
inline constexpr double pi = 3.14159265358979323846;

// Biquad digitale normalizzato (a0 = 1).
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

    // Risposta complessa H(e^jw), w in rad/campione (serve alla curva del Mix).
    std::complex<double> response (double w) const noexcept
    {
        const std::complex<double> z1 = std::polar (1.0, -w), z2 = z1 * z1;
        return (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
    }

    double magnitude (double w) const noexcept { return std::abs (response (w)); }

    // Conversione esatta biquad -> SVF (stessa funzione di trasferimento).
    SvfCoeffs toSvf() const noexcept
    {
        const double p = 1.0 + a1 + a2, m = 1.0 - a1 + a2; // > 0 per filtri stabili
        const double g = std::sqrt (std::max (p, 1e-30) / m);
        const double k = 2.0 * (1.0 - a2) / (g * m);
        const double m0 = (b0 - b1 + b2) / m;
        const double m2 = (b0 + b1 + b2) / std::max (p, 1e-30) - m0;
        const double m1 = (4.0 / m) * (b0 - b2 - m0 * (1.0 - a2)) / (2.0 * g);
        return SvfCoeffs::fromGK (g, k, m0, m1, m2);
    }
};

// Prototipo analogico di 2° ordine (o 1° con d2 = n2 = 0), in s normalizzata (s/w0).
struct Analog2
{
    double n2, n1, n0, d2, d1, d0;

    double magSq (double W) const noexcept // W = Omega / w0
    {
        const double nr = n0 - n2 * W * W, ni = n1 * W, dr = d0 - d2 * W * W, di = d1 * W;
        return (nr * nr + ni * ni) / std::max (dr * dr + di * di, 1e-300);
    }
};

inline Biquad matchedBiquad (const Analog2& a, double w0, double matchW = -1.0)
{
    Biquad q;
    // 1) Poli: mappatura esatta (impulse invariance).
    if (std::abs (a.d2) < 1e-300) // prototipo di 1° ordine
    {
        q.a1 = -std::exp (-w0 * a.d0 / a.d1);
        q.a2 = 0.0;
    }
    else
    {
        const double wn = std::sqrt (a.d0 / a.d2) * w0;
        const double zeta = a.d1 / (2.0 * std::sqrt (a.d0 * a.d2));
        const double e = std::exp (-zeta * wn);
        q.a1 = zeta <= 1.0 ? -2.0 * e * std::cos (wn * std::sqrt (1.0 - zeta * zeta))
                           : -2.0 * e * std::cosh (wn * std::sqrt (zeta * zeta - 1.0));
        q.a2 = e * e;
    }

    // 2) Zeri: modulo quadro digitale = analogico a DC, Nyquist e frequenza caratteristica.
    const double A0 = (1 + q.a1 + q.a2) * (1 + q.a1 + q.a2);
    const double A1 = (1 - q.a1 + q.a2) * (1 - q.a1 + q.a2);
    const double A2 = -4.0 * q.a2;

    const double B0 = A0 * a.magSq (0.0);
    const double B1 = A1 * a.magSq (pi / w0);

    const double w3 = matchW > 0 ? matchW : std::min (w0, 0.85 * pi); // evita il mal condizionamento vicino a Nyquist
    const double s = std::sin (0.5 * w3);
    const double phi1 = s * s, phi0 = 1.0 - phi1, phi2 = 4.0 * phi0 * phi1;
    const double Hm = a.magSq (w3 / w0);
    double B2 = (Hm * (A0 * phi0 + A1 * phi1 + A2 * phi2) - B0 * phi0 - B1 * phi1) / phi2;

    const double sB0 = std::sqrt (B0), sB1 = std::sqrt (B1);
    const double W = 0.5 * (sB0 + sB1);
    B2 = std::max (B2, -W * W);
    q.b0 = 0.5 * (W + std::sqrt (W * W + B2));
    q.b1 = 0.5 * (sB0 - sB1);
    q.b2 = q.b0 > 1e-300 ? -B2 / (4.0 * q.b0) : 0.0;
    return q;
}

// ----------------------------------------------------------------------------
// Banda completa: tipo + pendenza -> cascata di sezioni.
// ----------------------------------------------------------------------------
inline constexpr int maxSections = 8;
inline constexpr int numSlopes = 8;
inline constexpr int slopeDbPerOct[numSlopes] = { 6, 12, 18, 24, 36, 48, 72, 96 };

struct BandDesign
{
    int numSections = 0; // 0 = identita' (banda neutra)
    std::array<Biquad, maxSections> sections {};

    double magnitude (double w) const noexcept
    {
        double m = 1.0;
        for (int i = 0; i < numSections; ++i) m *= sections[(size_t) i].magnitude (w);
        return m;
    }

    std::complex<double> response (double w) const noexcept
    {
        std::complex<double> h (1.0, 0.0);
        for (int i = 0; i < numSections; ++i) h *= sections[(size_t) i].response (w);
        return h;
    }
};

inline BandDesign designBand (FilterType type, double freqHz, double q, double gainDb, int slopeIndex, double sampleRate)
{
    BandDesign d;
    const double w0 = 2.0 * pi * std::clamp (freqHz, 5.0, 0.499 * sampleRate) / sampleRate;
    q = std::max (q, 0.025);
    // Campane e shelf in taglio = inverso esatto del boost corrispondente: risposta
    // simmetrica boost/taglio e circa meta' dell'errore vicino a Nyquist.
    const bool invert = gainDb < 0.0 && typeUsesGain (type);
    const double A = std::pow (10.0, std::abs (gainDb) / 40.0), sA = std::sqrt (A);
    auto add = [&d, w0, invert] (const Analog2& a)
    {
        auto bq = matchedBiquad (a, w0);
        if (invert)
            bq = { 1.0 / bq.b0, bq.a1 / bq.b0, bq.a2 / bq.b0, bq.b1 / bq.b0, bq.b2 / bq.b0 };
        d.sections[(size_t) d.numSections++] = bq;
    };

    switch (type)
    {
        case FilterType::Bell:
            if (std::abs (gainDb) < 1e-4) return d;
            add ({ 1, A / q, 1, 1, 1 / (A * q), 1 });
            break;
        case FilterType::LowShelf:
            if (std::abs (gainDb) < 1e-4) return d;
            add ({ A, A * sA / q, A * A, A, sA / q, 1 });
            break;
        case FilterType::HighShelf:
            if (std::abs (gainDb) < 1e-4) return d;
            add ({ A * A, A * sA / q, A, 1, sA / q, A });
            break;
        case FilterType::Notch:
            add ({ 1, 0, 1, 1, 1 / q, 1 });
            break;
        case FilterType::LowCut:
        case FilterType::HighCut:
        {
            // Butterworth di ordine N; la Q dell'utente scala la sezione piu' risonante.
            const bool hp = type == FilterType::LowCut;
            const int order = slopeDbPerOct[std::clamp (slopeIndex, 0, numSlopes - 1)] / 6;
            if (order % 2 == 1)
                add (hp ? Analog2 { 0, 1, 0, 0, 1, 1 } : Analog2 { 0, 0, 1, 0, 1, 1 });
            for (int kk = 1; kk <= order / 2; ++kk)
            {
                double secQ = 1.0 / (2.0 * std::sin ((2.0 * kk - 1.0) * pi / (2.0 * order)));
                if (kk == 1) secQ *= q / 0.70710678118654752; // sezione con Q piu' alta
                add (hp ? Analog2 { 1, 0, 0, 1, 1 / secQ, 1 } : Analog2 { 0, 0, 1, 1, 1 / secQ, 1 });
            }
            break;
        }
    }
    return d;
}

// Prototipo analogico ideale di una banda, come cascata di sezioni Analog2 in s/w0.
// Lo usano i test (fedelta') e il motore Linear Phase (modulo "perfetto" fino a Nyquist).
struct AnalogBand
{
    int numSections = 0; // 0 = identita'
    std::array<Analog2, maxSections> sections {};

    // Modulo alla frequenza normalizzata W = f / f0.
    double magnitude (double W) const noexcept
    {
        double m = 1.0;
        for (int i = 0; i < numSections; ++i) m *= sections[(size_t) i].magSq (W);
        return std::sqrt (m);
    }
};

inline AnalogBand analogBand (FilterType type, double q, double gainDb, int slopeIndex)
{
    AnalogBand a;
    q = std::max (q, 0.025);
    const double A = std::pow (10.0, gainDb / 40.0), sA = std::sqrt (A);
    auto add = [&a] (const Analog2& s) { a.sections[(size_t) a.numSections++] = s; };
    switch (type)
    {
        case FilterType::Bell:      if (std::abs (gainDb) >= 1e-4) add ({ 1, A / q, 1, 1, 1 / (A * q), 1 }); break;
        case FilterType::LowShelf:  if (std::abs (gainDb) >= 1e-4) add ({ A, A * sA / q, A * A, A, sA / q, 1 }); break;
        case FilterType::HighShelf: if (std::abs (gainDb) >= 1e-4) add ({ A * A, A * sA / q, A, 1, sA / q, A }); break;
        case FilterType::Notch:     add ({ 1, 0, 1, 1, 1 / q, 1 }); break;
        case FilterType::LowCut:
        case FilterType::HighCut:
        {
            const bool hp = type == FilterType::LowCut;
            const int order = slopeDbPerOct[std::clamp (slopeIndex, 0, numSlopes - 1)] / 6;
            if (order % 2 == 1) add (hp ? Analog2 { 0, 1, 0, 0, 1, 1 } : Analog2 { 0, 0, 1, 0, 1, 1 });
            for (int kk = 1; kk <= order / 2; ++kk)
            {
                double secQ = 1.0 / (2.0 * std::sin ((2.0 * kk - 1.0) * pi / (2.0 * order)));
                if (kk == 1) secQ *= q / 0.70710678118654752;
                add (hp ? Analog2 { 1, 0, 0, 1, 1 / secQ, 1 } : Analog2 { 0, 0, 1, 1, 1 / secQ, 1 });
            }
            break;
        }
    }
    return a;
}

// Modulo del prototipo analogico ideale (test di fedelta', curva della UI in Linear Phase).
inline double analogMagnitude (FilterType type, double f, double f0, double q, double gainDb, int slopeIndex)
{
    return analogBand (type, q, gainDb, slopeIndex).magnitude (f / f0);
}
} // namespace spectra::dsp
