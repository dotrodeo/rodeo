// Pot conditioning (pot_condition.h): what every POT slot goes through on the
// Seed, now that satellites send raw readings.
//
// What matters on hardware:
//   * every pot reaches a TRUE 0 and 1 at its stops, smoothing or not, so a
//     parameter at either end can be reached and picked up;
//   * a pot starts where it is when found, rather than sweeping up from 0;
//   * a resting pot's last-bit ADC jitter is calmed, and a turn still arrives
//     quickly enough not to feel.
#include <cmath>

#include "gtest/gtest.h"
#include "pot_condition.h"

using rodeo::PotConditioner;
using rodeo::PotDeadZone;
using rodeo::PotSmoothingWeight;
using rodeo::PotTuning;

namespace
{
constexpr uint32_t kScanUs = 4000; // the chain's scan period
constexpr float    kLsb    = 1.f / 1023.f; // a satellite's 10-bit ADC
} // namespace

TEST(PotCondition, DeadZoneGivesATrueZeroAndOneAtTheStops)
{
    const float dz = PotTuning().dead_zone;
    EXPECT_EQ(PotDeadZone(0.f, dz), 0.f);
    EXPECT_EQ(PotDeadZone(0.004f, dz), 0.f); // a pot bank's measured bottom, 2026-11-02
    EXPECT_EQ(PotDeadZone(dz, dz), 0.f);
    EXPECT_EQ(PotDeadZone(1.f - dz, dz), 1.f);
    EXPECT_EQ(PotDeadZone(0.995f, dz), 1.f);
    EXPECT_NEAR(PotDeadZone(0.5f, dz), 0.5f, 1e-6f); // the middle stays put
    EXPECT_GT(PotDeadZone(0.6f, dz), PotDeadZone(0.4f, dz));
}

TEST(PotCondition, DeadZoneIsBounded)
{
    EXPECT_NEAR(PotDeadZone(0.3f, 0.f), 0.3f, 1e-6f); // none: the raw travel
    EXPECT_NEAR(PotDeadZone(0.3f, -1.f), 0.3f, 1e-6f);
    EXPECT_EQ(PotDeadZone(0.5f, 0.9f), 0.5f); // capped, never divides by 0 or less
}

TEST(PotCondition, SmoothingWeightFollowsTheTimeConstant)
{
    PotTuning t;
    t.smoothing_ms = 10.f;
    EXPECT_NEAR(PotSmoothingWeight(t, kScanUs), 1.f - std::exp(-0.4f), 1e-5f);
    t.smoothing_ms = 0.f;
    EXPECT_EQ(PotSmoothingWeight(t, kScanUs), 1.f); // off: each reading as it comes
    t.smoothing_ms = 10.f;
    EXPECT_EQ(PotSmoothingWeight(t, 0), 1.f);
}

TEST(PotCondition, StartsWhereThePotIsWhenFound)
{
    PotConditioner p;
    const float    w = PotSmoothingWeight(PotTuning(), kScanUs);
    EXPECT_NEAR(p.Update(0.7f, w, 0.f), 0.7f, 1e-6f);
    p.Reset();
    EXPECT_NEAR(p.Update(0.2f, w, 0.f), 0.2f, 1e-6f); // and again after a reset
}

TEST(PotCondition, ATurnArrivesWithinAFewScans)
{
    const PotTuning t;
    const float     w = PotSmoothingWeight(t, kScanUs);
    PotConditioner  p;
    p.Update(0.2f, w, t.dead_zone);
    float v = 0.f;
    int   scans = 0;
    while(scans < 100)
    {
        v = p.Update(0.8f, w, t.dead_zone);
        scans++;
        if(std::fabs(v - PotDeadZone(0.8f, t.dead_zone)) < 0.002f)
            break;
    }
    EXPECT_LE(scans * kScanUs, 70000u); // settled to a fifth of a per cent in 70 ms
    EXPECT_NEAR(p.Raw(), 0.8f, 1e-6f);
}

TEST(PotCondition, ReachesATrueOneAndZeroThroughTheSmoothing)
{
    // A one-pole never quite arrives: without the dead zone after it, a knob
    // at its stop would read 0.999 for ever and a parameter at 1 couldn't be
    // picked up.
    const PotTuning t;
    const float     w = PotSmoothingWeight(t, kScanUs);
    PotConditioner  p;
    p.Update(0.f, w, t.dead_zone);
    for(int i = 0; i < 25; i++) // 100 ms
        p.Update(1.f, w, t.dead_zone);
    EXPECT_EQ(p.Value(), 1.f);
    for(int i = 0; i < 25; i++)
        p.Update(0.f, w, t.dead_zone);
    EXPECT_EQ(p.Value(), 0.f);
}

TEST(PotCondition, CalmsARestingPotsJitter)
{
    // A pot at rest whose ADC flips its last bit every scan.
    const PotTuning t;
    const float     w = PotSmoothingWeight(t, kScanUs);
    PotConditioner  p;
    p.Update(0.5f, w, t.dead_zone);
    float lo = 1.f, hi = 0.f;
    for(int i = 0; i < 500; i++)
    {
        float v = p.Update(0.5f + ((i & 1) ? kLsb : 0.f), w, t.dead_zone);
        if(i > 50)
        {
            lo = std::fmin(lo, v);
            hi = std::fmax(hi, v);
        }
    }
    // Raw, it swings a whole LSB (scaled by the dead zone, ~1.04 LSB); smoothed,
    // well under half of that.
    EXPECT_LT(hi - lo, 0.5f * kLsb);
}
