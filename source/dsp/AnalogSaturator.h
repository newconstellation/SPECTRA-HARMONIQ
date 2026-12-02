#pragma once

#include "Svf.h"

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

    /** Tape's high-frequency self-erasure, on by default. The tilt drive turns
        it off: there its own tilt decides which end of the spectrum is driven. */
    void setSelfErasure (bool on) noexcept { selfErasureOn = on; }

    /** Current envelope of the driven signal (for tests). */
    double envelope() const noexcept { return env; }

private:
    double hysteresis (double u, double width, double amount) noexcept;

    double attack = 0.0, release = 0.0, slowAttack = 0.0, slowRelease = 0.0;
    double env = 0.0, slowEnv = 0.0, play = 0.0;
    bool selfErasureOn = true;
    OnePole hfSplit, fluxPre, fluxPost;
};

} // namespace sh::dsp
