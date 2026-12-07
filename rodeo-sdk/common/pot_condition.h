#pragma once
//
// Rodeo pot conditioning: a raw pot reading in, a control value out.
//
// Pure and host-tested, like pot_ui.h: no libDaisy, no clock, no hardware. The
// chain driver runs every POT slot through it (SatChain::Pot), and anything else
// that reads a knob, such as a pot on an I/O connector, can run its readings
// through the same thing.
//
// WHERE IT RUNS, AND WHY HERE. Satellites send raw readings and the Seed does
// all of the conditioning (decided 2026-12-04, planning/REV_B_PLAN.md, "The pot
// pipeline"). Tuning the feel of a knob is then a Seed firmware change: one
// flash over USB-C, rather than reflashing every satellite through a
// programmer. It also means one place to look when a knob misbehaves.
//
// WHAT IT DOES, in order:
//
//   1. Smooths: a one-pole lowpass, updated once per reading (once a SCAN on
//      the chain, every 4 ms). The first reading is taken as-is, so a pot
//      doesn't sweep up from 0 when a satellite is found.
//   2. Gives up a dead zone at each end of travel: a FIXED range, not a learned
//      one. Every pot reaches a true 0 and 1 on its first turn, with nothing to
//      calibrate and no state that can go bad. This is rodeo-002's approach
//      (instruments/rodeo-002/firmware/common/panel_pot.h), which replaced
//      learning each pot's travel after that failed on hardware: a learned
//      bottom is only as good as the worst sample ever taken. The maintainer: "I'd
//      rather have a little dead zone and have access to the full value range
//      than have perfectly calibrated pots."
//
// Smoothing comes first on purpose: a one-pole only approaches its target, so
// without the dead zone after it a knob at its stop would read 0.999 for ever.
//
// What it does NOT do: hysteresis or pickup. Whether a small move counts is the
// instrument's business (pot_ui.h's KnobWatch, or a takeover threshold), as is
// what a preset does to a pot that isn't where its parameter is.
//
// Not carried over from rodeo-002: its supply-swap detection, which tolerates
// one instrument's reversed harness and is not a property of the platform. A
// Rev B satellite reads its own pot ratiometrically, rail to rail (a pot bank
// swept 4..1000 per mille on 2026-11-02), so one fixed range fits every pot.
//
#include <cmath>
#include <cstdint>

namespace rodeo
{
struct PotTuning
{
    /** The smoothing's time constant. 0 turns smoothing off. 10 ms is about two
     *  and a half scans: enough to calm a 10-bit ADC's last bit or two, and
     *  too short to feel. */
    float smoothing_ms = 10.f;
    /** Travel given up at each end, as a fraction of the whole. 0.02 clears a
     *  pot bank's measured 0.4 % at the bottom with room for a worn pot, and
     *  costs about 6 degrees at each stop of a 300-degree pot. */
    float dead_zone = 0.02f;
};

/** The weight each new reading gets, for readings `period_us` apart. */
inline float PotSmoothingWeight(const PotTuning& t, uint32_t period_us)
{
    if(t.smoothing_ms <= 0.f || period_us == 0)
        return 1.f;
    return 1.f - std::exp(-(static_cast<float>(period_us) / 1000.f) / t.smoothing_ms);
}

/** Map 0..1 across the dead zones: x <= dead_zone is 0, x >= 1 - dead_zone is 1. */
inline float PotDeadZone(float x, float dead_zone)
{
    if(dead_zone < 0.f)
        dead_zone = 0.f;
    if(dead_zone > 0.45f)
        dead_zone = 0.45f; // keep some travel to map
    const float y = (x - dead_zone) / (1.f - 2.f * dead_zone);
    return y < 0.f ? 0.f : (y > 1.f ? 1.f : y);
}

/** One pot's conditioning state. */
class PotConditioner
{
  public:
    /** Forget the pot: the next reading is taken as-is. For a satellite that
     *  has just been found, or a pot that has been swapped. */
    void Reset() { seeded_ = false; }

    /** Feed a raw reading, 0..1, and the weight from PotSmoothingWeight().
     *  Returns the control value, 0..1. */
    float Update(float raw, float weight, float dead_zone)
    {
        raw_ = raw;
        if(!seeded_)
        {
            y_      = raw;
            seeded_ = true;
        }
        else
            y_ += (raw - y_) * weight;
        value_ = PotDeadZone(y_, dead_zone);
        return value_;
    }

    /** The last control value, 0..1. */
    float Value() const { return value_; }
    /** The last raw reading, 0..1: what the satellite sent. */
    float Raw() const { return raw_; }
    /** The smoothed reading, before the dead zone. */
    float Smoothed() const { return y_; }
    bool  Seeded() const { return seeded_; }

  private:
    float y_ = 0.f, raw_ = 0.f, value_ = 0.f;
    bool  seeded_ = false;
};

} // namespace rodeo
