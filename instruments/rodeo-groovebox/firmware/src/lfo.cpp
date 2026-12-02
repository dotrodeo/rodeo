// The LFO. See lfo.h.
#include "lfo.h"

#include <math.h>

namespace lfo
{
const float kBeats[kRates] = {0.125f, 1.f / 6.f, 0.25f, 1.f / 3.f, 0.5f, 1.f, 2.f, 4.f, 8.f, 16.f, 32.f};

const char* DestName(int d)
{
    static const char* const kNames[kDests] = {"off", "cutoff", "pitch", "level", "pan"};
    return d >= 0 && d < kDests ? kNames[d] : "?";
}

const char* ShapeName(int s)
{
    static const char* const kNames[kShapes] = {"sine", "triangle", "saw", "square", "random"};
    return s >= 0 && s < kShapes ? kNames[s] : "?";
}

const char* RateName(int r)
{
    static const char* const kNames[kRates]
        = {"1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars", "8 bars"};
    return r >= 0 && r <= kRateMax && r % 100 == 0 ? kNames[r / 100] : nullptr;
}

float Beats(int r)
{
    r       = r < 0 ? 0 : r > kRateMax ? kRateMax : r;
    int   i = r / 100;
    float f = (r % 100) / 100.f;
    if(i >= kRates - 1)
        return kBeats[kRates - 1];
    return kBeats[i] * powf(kBeats[i + 1] / kBeats[i], f);
}

int RateFromPot(float x)
{
    // Each division owns a detent of kDetent either side of it on the pot; the
    // rest of the travel between two detents sweeps from one division to the next
    constexpr float kDetent = 0.3f; // of the travel between two divisions
    x       = x < 0.f ? 0.f : x > 1.f ? 1.f : x;
    float u = x * (kRates - 1);     // 0..10, a division at each whole number
    int   n = (int)lroundf(u);
    if(fabsf(u - n) <= kDetent / 2)
        return n * 100;
    int   lo = (int)floorf(u);
    float f  = (u - lo - kDetent / 2) / (1.f - kDetent); // 0..1 between the detents
    return lo * 100 + (int)lroundf(f * 100);
}

void Lfo::Reset()
{
    phase_ = 0.0;
}

float Lfo::Advance(int shape, int rate, double beats)
{
    phase_ += beats / Beats(rate);
    if(phase_ >= 1.0)
    {
        phase_ -= floor(phase_);
        rng_  = rng_ * 1664525u + 1013904223u; // a new level for the random shape
        held_ = (float)(rng_ >> 8) / 8388608.f - 1.f;
    }
    float p = (float)phase_;
    switch(shape)
    {
        case kSine: return sinf(6.2831853f * p);
        case kTriangle: return p < 0.25f ? 4.f * p : p < 0.75f ? 2.f - 4.f * p : 4.f * p - 4.f;
        case kSaw: return 1.f - 2.f * p;
        case kSquare: return p < 0.5f ? 1.f : -1.f;
        case kRandom: return held_;
        default: return 0.f;
    }
}
} // namespace lfo
