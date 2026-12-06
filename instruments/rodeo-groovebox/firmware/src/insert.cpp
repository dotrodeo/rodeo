// The tracks' effects. See insert.h.
#include "insert.h"

#include <math.h>
#include <new>
#include "daisysp.h"
#include "daisy_seed.h" // DSY_SDRAM_BSS (tests/stub/ on the host)
#include "lfo.h"

using namespace daisysp;

namespace insert
{
namespace
{
constexpr int    kTracks = 4;
constexpr size_t kDelayFrames = 96000; // two seconds at 48 kHz

// A phaser of four first-order allpass stages, swept by a sine: the stages'
// coefficient is worked out once a block, so each sample costs a few multiplies.
// DaisySP's Phaser, a delay line and a division a sample per stage, took a
// Rodeo with four of them past 100 % of its CPU (2026-12-05).
struct Phase4
{
    float x1[4] = {}, y1[4] = {};
    float last  = 0.f;
    float phase = 0.f;

    float Process(float in, float a, float feedback)
    {
        float x = in + feedback * last;
        for(int k = 0; k < 4; k++)
        {
            float y = -a * x + x1[k] + a * y1[k]; // y[n] = -a x[n] + x[n-1] + a y[n-1]
            x1[k]   = x;
            y1[k]   = y;
            x       = y;
        }
        last = x;
        return 0.5f * (in + x);
    }
};

struct Fx
{
    float    delay_l[kDelayFrames];
    float    delay_r[kDelayFrames];
    uint32_t w     = 0;
    uint32_t fresh = 0;       // samples written since the delay came on: older is stale
    float    time  = 12000.f; // the delay in samples, gliding to the setting
    Chorus   chorus;
    Phase4   phaser;
    int      last_type = -1;
};

alignas(Fx) uint8_t fx_mem[kTracks][sizeof(Fx)] DSY_SDRAM_BSS;
Fx*                 fx[kTracks];
float               sr = 48000.f;

void Clear(Fx& f)
{
    for(size_t i = 0; i < kDelayFrames; i++)
        f.delay_l[i] = f.delay_r[i] = 0.f;
}

// The delay line at d samples back, d fractional
inline float Tap(const float* line, uint32_t w, float d)
{
    float    pos = (float)w - d;
    while(pos < 0.f)
        pos += kDelayFrames;
    uint32_t i0 = (uint32_t)pos;
    float    f  = pos - (float)i0;
    uint32_t i1 = i0 + 1 >= kDelayFrames ? 0 : i0 + 1;
    return line[i0] + f * (line[i1] - line[i0]);
}
} // namespace

const char* TypeName(int type)
{
    static const char* const kNames[kTypes] = {"off", "delay", "chorus", "phaser"};
    return type >= 0 && type < kTypes ? kNames[type] : "?";
}

float RateHz(int a)
{
    float x = (a < 0 ? 0 : a > 1000 ? 1000 : a) / 1000.f;
    return 0.05f * powf(100.f, x);
}

void Init(float sample_rate)
{
    sr = sample_rate;
    for(int t = 0; t < kTracks; t++)
    {
        fx[t] = new(fx_mem[t]) Fx;
        Clear(*fx[t]);
        fx[t]->chorus.Init(sr);
        fx[t]->chorus.SetDelayMs(7.f, 9.f);
        fx[t]->chorus.SetFeedback(0.15f);
    }
}

void Process(int t, const Settings& s, float bpm, float* left, float* right, size_t frames)
{
    if(t < 0 || t >= kTracks)
        return;
    Fx& f = *fx[t];
    f.last_type = s.type;
    float mix = s.mix < 0.f ? 0.f : s.mix > 1.f ? 1.f : s.mix;
    switch(s.type)
    {
        case kDelay:
        {
            float beats  = lfo::Beats(s.a > kDelayTimeMax ? kDelayTimeMax : s.a);
            float target = beats * 60.f / (bpm > 1.f ? bpm : 120.f) * sr;
            target       = target > kDelayFrames - 2 ? kDelayFrames - 2 : target < 16.f ? 16.f : target;
            float fb     = 0.95f * (s.b < 0 ? 0 : s.b > 1000 ? 1000 : s.b) / 1000.f;
            for(size_t i = 0; i < frames; i++)
            {
                f.time += (target - f.time) * 0.0005f; // a change of time glides, no clicks
                float l = 0.f, r = 0.f;
                if(f.time + 1.f < (float)f.fresh) // what's older is from before it came on: silence
                {
                    l = Tap(f.delay_l, f.w, f.time);
                    r = Tap(f.delay_r, f.w, f.time);
                }
                // the echoes cross over a little: wider than a mono repeat
                f.delay_l[f.w] = left[i] + fb * (0.8f * l + 0.2f * r);
                f.delay_r[f.w] = right[i] + fb * (0.8f * r + 0.2f * l);
                f.w            = f.w + 1 >= kDelayFrames ? 0 : f.w + 1;
                f.fresh += f.fresh < kDelayFrames;
                left[i] += mix * l;
                right[i] += mix * r;
            }
            break;
        }
        case kChorus:
        {
            f.chorus.SetLfoFreq(RateHz(s.a));
            f.chorus.SetLfoDepth(s.b / 1000.f);
            for(size_t i = 0; i < frames; i++)
            {
                f.chorus.Process(0.5f * (left[i] + right[i]));
                left[i]  = left[i] * (1.f - mix) + f.chorus.GetLeft() * mix;
                right[i] = right[i] * (1.f - mix) + f.chorus.GetRight() * mix;
            }
            break;
        }
        case kPhaser:
        {
            // the sweep: 200 Hz up to as much as 3.2 kHz, on a sine at the rate
            float depth = (s.b < 0 ? 0 : s.b > 1000 ? 1000 : s.b) / 1000.f;
            f.phaser.phase += RateHz(s.a) * frames / sr;
            f.phaser.phase -= floorf(f.phaser.phase);
            float sweep = 0.5f + 0.5f * sinf(6.2831853f * f.phaser.phase);
            float fc    = 200.f * powf(2.f, 4.f * depth * sweep);
            float k     = tanf(3.14159265f * fc / sr);
            float a     = (1.f - k) / (1.f + k);
            for(size_t i = 0; i < frames; i++)
            {
                // on the mid; the side passes, so a stereo sound stays wide
                float mid = 0.5f * (left[i] + right[i]), side = 0.5f * (left[i] - right[i]);
                float p   = f.phaser.Process(mid, a, 0.5f);
                float m   = mid * (1.f - mix) + p * mix;
                left[i]   = m + side;
                right[i]  = m - side;
            }
            break;
        }
        default: break;
    }
    if(s.type != kDelay)
    {
        // The delay line isn't written while the delay is off: that was two SDRAM
        // writes a sample for every track, effect or not. What's in it goes stale,
        // so when the delay comes back on it reads silence until it has heard
        // enough (fresh), rather than clearing two seconds of it in the callback
        f.fresh = 0;
    }
}
} // namespace insert
