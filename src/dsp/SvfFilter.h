// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
// State Variable Filter trapezoidale (topologia "TPT", A. Simper / Cytomic).
// Qui e' usato come STRUTTURA di calcolo: qualunque biquad stabile (anche quelli
// "analog-matched" di MatchedDesign.h) viene convertito in coefficienti SVF.
// Vantaggi rispetto alla forma diretta: stabile sotto modulazione veloce
// (automazioni, EQ dinamico), basso rumore numerico alle basse frequenze.
// Fase minima, ZERO latenza. C++ puro, nessuna dipendenza da JUCE.

#include <algorithm>
#include <cmath>
#include <complex>

namespace spectra::dsp
{
enum class FilterType : int { Bell = 0, LowShelf, HighShelf, LowCut, HighCut, Notch };
inline constexpr int numFilterTypes = 6;

inline bool typeUsesGain (FilterType t) noexcept
{
    return t == FilterType::Bell || t == FilterType::LowShelf || t == FilterType::HighShelf;
}

struct SvfCoeffs
{
    double g = 0, k = 1, a1 = 1, a2 = 0, a3 = 0;
    double m0 = 1, m1 = 0, m2 = 0; // identita' di default

    static SvfCoeffs fromGK (double g, double k, double m0, double m1, double m2) noexcept
    {
        SvfCoeffs c;
        c.g = g; c.k = k; c.m0 = m0; c.m1 = m1; c.m2 = m2;
        c.a1 = 1.0 / (1.0 + g * (g + k));
        c.a2 = g * c.a1;
        c.a3 = g * c.a2;
        return c;
    }
};

struct SvfState
{
    double ic1 = 0, ic2 = 0;
    void reset() noexcept { ic1 = ic2 = 0; }

    inline double process (const SvfCoeffs& c, double v0) noexcept
    {
        const double v3 = v0 - ic2;
        const double v1 = c.a1 * ic1 + c.a2 * v3;
        const double v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2.0 * v1 - ic1;
        ic2 = 2.0 * v2 - ic2;
        return c.m0 * v0 + c.m1 * v1 + c.m2 * v2;
    }
};
} // namespace spectra::dsp
