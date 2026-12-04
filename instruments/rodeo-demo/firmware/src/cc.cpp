// The CC map. See cc.h.
#include "cc.h"
#include <math.h>

namespace cc
{
namespace
{
// cc, parameter id, curve, lo, hi (Choice: the first value, and how many; 0 for
// as many as the caller says). The first fourteen are the protocol's from
// 2026-11-07; the rest came with CC out, for the controls that had none.
const Map kMap[] = {
    {74, 0, Curve::Linear, 0, 1000},  // cutoff (GM2: brightness), pot 1
    {71, 1, Curve::Linear, 0, 1000},  // resonance (GM2: timbre), pot 2
    {79, 2, Curve::Linear, 0, 1000},  // filter envelope amount, pot 3
    {72, 3, Curve::Exp, 5, 4000},     // release (GM2), pot 8
    {73, 4, Curve::Exp, 1, 4000},     // attack (GM2), pot 5
    {75, 16, Curve::Exp, 1, 10000},   // decay (GM2), pot 6
    {94, 5, Curve::Linear, 0, 50},    // detune (GM: celeste), E2
    {91, 7, Curve::Linear, 0, 100},   // effects mix (GM: effects depth), E4
    {102, 6, Curve::Choice, -2, 5},   // octave, E2 held
    {103, 11, Curve::Choice, 0, 7},   // shape, E1
    {104, 10, Curve::Choice, 0, 3},   // layer, E1 tap
    {105, 12, Curve::Choice, 0, 0},   // sound: as many as the card has, E1
    {106, 8, Curve::Switch, 0, 1},    // LFO, E3 tap
    {107, 9, Curve::Choice, 0, 3},    // effects, E4 tap
    {5, 26, Curve::ExpOff, 5, 2000},  // glide (GM: portamento time), E8
    {108, 22, Curve::Linear, 0, 100}, // drive, pot 4
    {109, 17, Curve::Linear, 0, 100}, // sustain, pot 7
    {110, 23, Curve::ExpOff, 20, 2000}, // high-pass, E3
    {111, 18, Curve::ExpOff, 1, 4000},  // filter attack (off: follows attack), E5
    {112, 19, Curve::Exp, 1, 10000},    // filter decay, E6
    {113, 20, Curve::Linear, 0, 100},   // filter sustain, E7
    {114, 25, Curve::Switch, 0, 1},     // mono, E8 tap
};
constexpr int kCount = sizeof kMap / sizeof kMap[0];

int Clamp(int x, int lo, int hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

int Choices(const Map& m, int choices)
{
    return m.hi > 0 || choices < 0 ? m.hi : choices;
}
} // namespace

const Map* ForCc(int n)
{
    for(const Map& m : kMap)
        if(m.cc == n)
            return &m;
    return nullptr;
}

const Map* ForId(int id)
{
    for(const Map& m : kMap)
        if(m.id == id)
            return &m;
    return nullptr;
}

int Count()
{
    return kCount;
}

const Map& At(int i)
{
    return kMap[i];
}

int ToValue(const Map& m, int v, int choices)
{
    v       = Clamp(v, 0, 127);
    float x = v / 127.f;
    switch(m.curve)
    {
        case Curve::Linear: return m.lo + (int)lroundf(x * (m.hi - m.lo));
        case Curve::Exp: return (int)lroundf(m.lo * powf((float)m.hi / m.lo, x));
        case Curve::ExpOff:
            if(v == 0)
                return 0;
            return (int)lroundf(m.lo * powf((float)m.hi / m.lo, (v - 1) / 126.f));
        case Curve::Choice:
        {
            int n = Choices(m, choices);
            return m.lo + (n > 0 ? (v * n) / 128 : 0);
        }
        case Curve::Switch: return v >= 64 ? 1 : 0;
    }
    return 0;
}

int ToCc(const Map& m, int value, int choices)
{
    switch(m.curve)
    {
        case Curve::Linear:
            return Clamp((int)lroundf(127.f * (value - m.lo) / (m.hi - m.lo)), 0, 127);
        case Curve::Exp:
        {
            float x = logf((float)Clamp(value, m.lo, m.hi) / m.lo) / logf((float)m.hi / m.lo);
            return Clamp((int)lroundf(127.f * x), 0, 127);
        }
        case Curve::ExpOff:
        {
            if(value <= 0)
                return 0;
            float x = logf((float)Clamp(value, m.lo, m.hi) / m.lo) / logf((float)m.hi / m.lo);
            return Clamp(1 + (int)lroundf(126.f * x), 1, 127);
        }
        case Curve::Choice:
        {
            // The middle of the choice's share of the 128 values
            int n = Choices(m, choices);
            if(n <= 0)
                return 0;
            int c = Clamp(value - m.lo, 0, n - 1);
            return Clamp((c * 128 + 64) / n, 0, 127);
        }
        case Curve::Switch: return value ? 127 : 0;
    }
    return 0;
}
} // namespace cc
