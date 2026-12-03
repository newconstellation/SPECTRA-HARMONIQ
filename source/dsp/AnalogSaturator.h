#pragma once

#include "Svf.h"

#include <algorithm>
#include <array>

namespace sh::dsp
{

/** One channel of program-dependent saturation, modelled on three kinds of
    hardware. A static waveshaper gives each its harmonic signature; the
    layers here add how the real device moves with level and frequency.

    Tape
      - Hysteresis: the magnetisation lags the input on every change of
        direction (a "play" operator, which is rate independent like real
        hysteresis). The loop widens as the level rises, so it thickens and
        softens transients when pushed and stays out of the way when quiet.
        It is symmetric, so it adds odd harmonics only.
      - High-frequency self-erasure: highs are compressed as the level rises.
      (The head bump is linear and lives in DriveBus::finishOutput.)

    Tube
      - Grid bias that shifts with the signal envelope: louder passages get
        more asymmetry, so more 2nd harmonic, the way a driven triode does.
      - Supply sag: a slow gain dip after loud passages that recovers over a
        few hundred ms ("bloom").

    Iron
      - Core flux follows the integral of the voltage, so lows saturate
        first and harder; highs ride on top and intermodulate with them.
      - A narrower hysteresis loop than tape.

    Every layer scales with the square of the driven level, so at low levels
    the saturator stays transparent (unity small-signal gain, no colour).

    Anti-aliasing: the static curves run with first-order antiderivative
    anti-aliasing (ADAA), applied to what the curve adds to the signal
    (f(x) - x). ADAA delays that by half a sample, so the clean part goes
    through a matching half-sample allpass: small signals keep a flat
    response (no top-end loss, which matters because the bus is mixed in
    parallel with the dry path), only half a sample later at the processing
    rate. Use halfSampleDelay() wherever the clean signal must line up with
    the output (e.g. "Harmonics only").

    prepare() takes the rate the saturator actually runs at (the oversampled
    rate), so its time constants and filters are the same at 1x, 2x and 4x.
    Real-time safe: no allocation.
*/
class AnalogSaturator
{
public:
    enum class Character { tape = 0, tube, iron };

    void prepare (double processingRate) noexcept;
    void reset() noexcept;

    /** u is the signal already multiplied by the drive gain. */
    double process (double u, Character character) noexcept;

    /** The static waveshapers on their own: unity slope at zero, bounded. */
    static double shape (double x, Character character) noexcept;

    /** The same half-sample allpass the saturator puts on the clean part. */
    struct HalfSampleDelay
    {
        static constexpr double coefficient = 1.0 / 3.0;   // first-order Thiran, D = 0.5
        double in = 0.0, out = 0.0;
        double process (double x) noexcept
        {
            out = coefficient * x + in - coefficient * out;
            in = x;
            return out;
        }
        void reset() noexcept { in = out = 0.0; }
    };

    /** Pads the saturator's half-sample delay (at the rate it runs at) out to
        whole base-rate samples, so a saturated path lines up with integer
        delays elsewhere: an integer delay plus a first-order Thiran allpass.
        At 1x the pad is 1.5 samples (2 in all; 1 in all would leave a large
        phase error near Nyquist); oversampled, it brings the total to one
        base-rate sample. Run it on the saturated signal at the same rate. */
    struct LatencyPad
    {
        /** Base-rate samples the saturator plus the pad add. */
        static constexpr int baseLatency (int factor) noexcept { return factor <= 1 ? 2 : 1; }

        void setOversamplingFactor (int factor) noexcept
        {
            factor = std::clamp (factor, 1, 4);
            const auto fraction = factor == 1 ? 1.5 : 0.5;
            integer = factor == 1 ? 0 : factor - 1;
            coefficient = (1.0 - fraction) / (1.0 + fraction);
            reset();
        }

        double process (double x) noexcept
        {
            if (integer > 0)
            {
                const auto delayed = line[(size_t) pos];
                line[(size_t) pos] = x;
                pos = pos + 1 == integer ? 0 : pos + 1;
                x = delayed;
            }
            out = coefficient * x + in - coefficient * out;
            in = x;
            return out;
        }

        void reset() noexcept
        {
            line = {};
            pos = 0;
            in = out = 0.0;
        }

    private:
        std::array<double, 3> line {};
        int integer = 0, pos = 0;
        double coefficient = -0.2, in = 0.0, out = 0.0;
    };

    /** tanh to within 3e-7, several times cheaper than std::tanh. */
    static double fastTanh (double x) noexcept;

    /** Tape's high-frequency self-erasure, on by default. The tilt drive turns
        it off: there its own tilt decides which end of the spectrum is driven. */
    void setSelfErasure (bool on) noexcept { selfErasureOn = on; }

    /** Current envelope of the driven signal (for tests). */
    double envelope() const noexcept { return env; }

private:
    double hysteresis (double u, double width, double amount) noexcept;
    double antialiased (double x, Character character, double bias, double t) noexcept;

    double attack = 0.0, release = 0.0, slowAttack = 0.0, slowRelease = 0.0;
    double env = 0.0, slowEnv = 0.0, play = 0.0;
    double previousInput = 0.0;   // the curve's input one sample ago (ADAA)
    HalfSampleDelay cleanDelay;   // lines the clean part up with the ADAA output
    bool selfErasureOn = true;
    OnePole hfSplit, fluxPre, fluxPost;
};

} // namespace sh::dsp
