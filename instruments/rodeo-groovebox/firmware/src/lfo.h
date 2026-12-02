// An LFO a track: a shape, a rate locked to the tempo, and where it goes (the
// filter's cutoff, the pitch, the level or the pan) and how far. sound.cpp runs
// one per track in the audio callback; its phase starts again on Play.
//
// Pure logic, no hardware: tests/seq_test.cpp checks the shapes and the rate.
#pragma once
#include <stdint.h>

namespace lfo
{
enum Dest : uint8_t
{
    kOff,
    kCutoff, // +-3 octaves at full depth
    kPitch,  // +-1 octave (the drum track: its tune)
    kLevel,  // down to silence at full depth, at the wave's bottom
    kPan,    // hard left to hard right
    kDests,
};

enum Shape : uint8_t
{
    kSine,
    kTriangle,
    kSaw,    // falling
    kSquare,
    kRandom, // a new level each cycle, held
    kShapes,
};

constexpr int kRates = 11;
/** A cycle's length in beats at each synced division: 1/32 note to 8 bars. */
extern const float kBeats[kRates];

/** The rate is a position along those divisions, 0..1000: a multiple of 100
 *  is a division (0 is 1/32, 700 a bar, 1000 eight bars), and anything between
 *  is between them, on a log scale. */
constexpr int kRateMax = (kRates - 1) * 100;
/** A cycle's length in beats at rate position r. */
float Beats(int r);
/** A pot's travel (0..1) as a rate position: each division a detent, a flat
 *  stretch of the pot that gives it exactly, and free between. */
int RateFromPot(float x);

const char* DestName(int d);
const char* ShapeName(int s);
/** A division's name ("1/8", "1 bar"), or null between them. */
const char* RateName(int r);

class Lfo
{
  public:
    /** Back to the start of a cycle. */
    void Reset();

    /** Move on by `beats` and return the value, -1..1. `rate` is a position
     *  (Beats()). */
    float Advance(int shape, int rate, double beats);

    /** Where in the cycle it is, 0..1. */
    double Phase() const { return phase_; }

  private:
    double   phase_ = 0.0;
    float    held_  = 0.f;
    uint32_t rng_   = 0x9E3779B9u;
};
} // namespace lfo
