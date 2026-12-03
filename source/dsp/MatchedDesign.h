#pragma once

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace sh::dsp
{

/** Digital second-order sections designed to follow the analog response all
    the way to Nyquist ("decramped"), instead of the bilinear transform, which
    squeezes bells and shelves as they approach Nyquist.

    The tone bank needs each band as a *core* B(z) that it sums in parallel:
        boost:  H = 1 + (G - 1) * B
        cut:    H = 1 / (1 + (1/G - 1) * B)
    So the matched design is done on the whole band H for the effective gain
    Geff = max(G, 1/G), and the core is recovered as  B = (H - 1) / (Geff - 1).
    The cut uses the same core: 1 / (1 + c * B) is then exactly the inverse
    of the matched boost by 1/G, which is how the analog passive bank behaves.

      - Bells: magnitude matched at DC, at the centre frequency and at Nyquist
        (after M. Vicanek, "Matched Second Order Digital Filters", 2016),
        with impulse-invariant poles.
      - High shelf: least-squares fit of the complex response (magnitude and
        phase) on a log grid up to Nyquist, with impulse-invariant poles.
        This also covers corner frequencies above Nyquist (the Air band goes
        to 40 kHz), where a magnitude match has no solution.

    Both keep the boost minimum phase, so the cut feedback loop stays stable.
    Not real-time critical, but allocation free: called when a band moves.
*/
struct Biquad
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0;   // numerator
    double a1 = 0.0, a2 = 0.0;              // denominator, a0 = 1

    std::complex<double> response (double freqHz, double sampleRate) const noexcept
    {
        const auto w = 2.0 * std::numbers::pi * freqHz / sampleRate;
        const std::complex<double> z1 = std::polar (1.0, -w), z2 = z1 * z1;
        return (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
    }
};

namespace matched
{
    /** Lowest effective gain used to derive a core, so (H - 1) / (G - 1)
        stays well conditioned. Below it the band's contribution is ~0 anyway. */
    inline constexpr double minEffectiveGain = 1.001;

    /** The analog band cores, s normalised to the corner frequency. */
    enum class Core { bandPass, highPass };

    inline std::complex<double> analogCore (Core core, double f0, double q, double f) noexcept
    {
        const std::complex<double> s (0.0, f / f0);
        const auto d = s * s + s / q + 1.0;
        return core == Core::bandPass ? (s / q) / d : (s * s) / d;
    }

    /** Impulse-invariant poles of s^2 + s/q + 1 at f0. Above Nyquist the pole
        angle is held at pi (the radius keeps falling), so the result moves
        smoothly as the frequency is swept past Nyquist. */
    inline void poles (double f0, double q, double fs, double& a1, double& a2) noexcept
    {
        const auto w0 = 2.0 * std::numbers::pi * f0 / fs;
        const auto zeta = 0.5 / q;
        const auto r = std::exp (-zeta * w0);
        if (zeta < 1.0)
            a1 = -2.0 * r * std::cos (std::min (std::sqrt (1.0 - zeta * zeta) * w0, std::numbers::pi));
        else
            a1 = -2.0 * r * std::cosh (std::sqrt (zeta * zeta - 1.0) * w0);
        a2 = r * r;
    }

    /** Matched peaking filter 1 + (G - 1) * bandPass, G >= 1. */
    inline Biquad peak (double f0, double q, double gain, double fs) noexcept
    {
        Biquad h;
        poles (f0, q, fs, h.a1, h.a2);

        // |N(e^jw)|^2 = B0*p0 + B1*p1 + B2*p2, with p1 = sin^2(w/2), p0 = 1 - p1, p2 = 4*p0*p1.
        // Match the analog magnitude at DC, at f0 (or 0.8 Nyquist if higher) and at Nyquist.
        auto target = [&] (double f)
        {
            const auto w = 2.0 * std::numbers::pi * f / fs;
            const std::complex<double> z1 = std::polar (1.0, -w);
            const auto den = std::norm (1.0 + h.a1 * z1 + h.a2 * z1 * z1);
            const auto ha = f > 0.0 ? std::norm (1.0 + (gain - 1.0) * analogCore (Core::bandPass, f0, q, f)) : 1.0;
            return ha * den;
        };

        const auto nyquist = 0.5 * fs;
        const auto f3 = std::min (f0, 0.8 * nyquist);
        const auto B0 = target (0.0);                     // p = (1, 0, 0)
        const auto B1 = target (nyquist);                 // p = (0, 1, 0)
        const auto p1 = std::pow (std::sin (std::numbers::pi * f3 / fs), 2.0), p0 = 1.0 - p1;
        const auto B2 = (target (f3) - B0 * p0 - B1 * p1) / (4.0 * p0 * p1);

        const auto sB0 = std::sqrt (std::max (B0, 0.0)), sB1 = std::sqrt (std::max (B1, 0.0));
        const auto W = 0.5 * (sB0 + sB1);
        h.b1 = 0.5 * (sB0 - sB1);
        h.b0 = 0.5 * (W + std::sqrt (std::max (W * W + B2, 0.0)));
        h.b2 = W - h.b0;
        return h;
    }

    /** Fitted high shelf 1 + (G - 1) * highPass, G >= 1. */
    inline Biquad highShelf (double f0, double q, double gain, double fs) noexcept
    {
        Biquad h;
        poles (f0, q, fs, h.a1, h.a2);

        // Weighted least squares on the equation error  N(z) - Ha * D(z),
        // relative to |Ha * D|, with DC held exactly (N(1) = D(1), Ha(0) = 1).
        // Normal equations for 3 unknowns, accumulated without allocation.
        constexpr int points = 24;
        const auto nyquist = 0.5 * fs;
        const auto fLow = std::max (f0 / 8.0, 10.0), fHigh = 0.97 * nyquist;
        double ata[3][3] {}, atb[3] {};

        auto add = [&] (const double row[3], double rhs, double weight)
        {
            for (int i = 0; i < 3; ++i)
            {
                for (int j = 0; j < 3; ++j)
                    ata[i][j] += weight * row[i] * row[j];
                atb[i] += weight * row[i] * rhs;
            }
        };

        for (int i = 0; i < points; ++i)
        {
            const auto f = fLow * std::pow (fHigh / fLow, static_cast<double> (i) / (points - 1));
            const auto w = 2.0 * std::numbers::pi * f / fs;
            const std::complex<double> z1 = std::polar (1.0, -w), z2 = z1 * z1;
            const auto t = (1.0 + (gain - 1.0) * analogCore (Core::highPass, f0, q, f)) * (1.0 + h.a1 * z1 + h.a2 * z2);
            const auto weight = 1.0 / std::norm (t);
            const double re[3] { 1.0, z1.real(), z2.real() }, im[3] { 0.0, z1.imag(), z2.imag() };
            add (re, t.real(), weight);
            add (im, t.imag(), weight);
        }
        const double dc[3] { 1.0, 1.0, 1.0 };
        add (dc, 1.0 + h.a1 + h.a2, 1.0e6);

        // Solve the 3x3 system (Cramer's rule; it is well conditioned here).
        auto det3 = [] (const double m[3][3])
        {
            return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1])
                 - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
                 + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
        };
        const auto d = det3 (ata);
        double x[3];
        for (int c = 0; c < 3; ++c)
        {
            double m[3][3];
            for (int r = 0; r < 3; ++r)
                for (int k = 0; k < 3; ++k)
                    m[r][k] = k == c ? atb[r] : ata[r][k];
            x[c] = det3 (m) / d;
        }
        h.b0 = x[0];
        h.b1 = x[1];
        h.b2 = x[2];
        return h;
    }

    /** The core B = (H - 1) / (Geff - 1) of a matched band, for |gain| in dB
        either way (boost and cut share it; see above). */
    inline Biquad core (Core shape, double f0, double q, double linearGain, double fs) noexcept
    {
        const auto g = std::max ({ linearGain, 1.0 / linearGain, minEffectiveGain });
        auto h = shape == Core::bandPass ? peak (f0, q, g, fs) : highShelf (f0, q, g, fs);
        const auto k = 1.0 / (g - 1.0);
        return { (h.b0 - 1.0) * k, (h.b1 - h.a1) * k, (h.b2 - h.a2) * k, h.a1, h.a2 };
    }
}

} // namespace sh::dsp
