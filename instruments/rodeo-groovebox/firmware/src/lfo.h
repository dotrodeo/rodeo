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
/** A cycle's length in beats, per rate: 1/32 note to 8 bars. */
extern const float kBeats[kRates];

const char* DestName(int d);
const char* ShapeName(int s);
const char* RateName(int r);

class Lfo
{
  public:
    /** Back to the start of a cycle. */
    void Reset();

    /** Move on by `beats` and return the value, -1..1. */
    float Advance(int shape, int rate, double beats);

    /** Where in the cycle it is, 0..1. */
    double Phase() const { return phase_; }

  private:
    double   phase_ = 0.0;
    float    held_  = 0.f;
    uint32_t rng_   = 0x9E3779B9u;
};
} // namespace lfo
