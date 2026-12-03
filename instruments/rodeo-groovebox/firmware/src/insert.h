// An effect on each track, after its engine and before its level, pan and the
// shared reverb send: a delay, a chorus or a phaser.
//
//   type   off, delay, chorus, phaser
//   a      delay: its time, a position along lfo.h's synced divisions, 0..800
//          (1/32 note to 2 bars, a detent at each); chorus and phaser: the
//          rate, 0..1000 for 0.05..5 Hz
//   b      delay: feedback; chorus and phaser: depth (per mille)
//   mix    per mille: the delay's echoes added to the track; the chorus and
//          phaser crossfaded with it
//
// Each lives in the SDRAM (the delay's two seconds, the chorus's and phaser's
// lines). From the audio callback, a block at a time.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace insert
{
enum Type : uint8_t
{
    kOff,
    kDelay,
    kChorus,
    kPhaser,
    kTypes,
};
const char* TypeName(int type);

constexpr int kDelayTimeMax = 800;

struct Settings
{
    int   type = kOff;
    int   a = 400, b = 400;
    float mix = 0.3f;
};

/** The chorus and phaser rate, in Hz, for a (0..1000). */
float RateHz(int a);

/** Set up the four tracks' effects. */
void Init(float sample_rate);

/** Track t's effect over one block of its output, in place. */
void Process(int t, const Settings& s, float bpm, float* left, float* right, size_t frames);
} // namespace insert
