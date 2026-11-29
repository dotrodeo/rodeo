// rodeo-phone's arpeggiator on the host (src/arp.h): patterns, latch, the riff
// with no keys, the gate, and MIDI clock against the internal tempo.
//
//   make test
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include "arp.h"

namespace
{
struct Ev
{
    bool   on;
    int    note;
    double at; // beats
};
std::vector<Ev> evs;
double          now = 0.0;

void On(int note, int) { evs.push_back({true, note, now}); }
void Off(int note) { evs.push_back({false, note, now}); }

int failures = 0;
void Check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

// The notes started, in order
std::vector<int> Ons()
{
    std::vector<int> v;
    for(auto& e : evs)
        if(e.on)
            v.push_back(e.note);
    return v;
}

// Run the arp for some beats in small slices, as the main loop does
void Run(arp::Arp& a, const arp::Settings& s, double beats, double slice = 0.01)
{
    for(double t = 0; t < beats - 1e-9; t += slice)
    {
        now += slice;
        a.Advance(s, slice);
    }
}

// Every note on is turned off before the next starts, so a mono voice never sticks
bool Balanced()
{
    int sounding = -1;
    for(auto& e : evs)
    {
        if(e.on)
        {
            if(sounding >= 0)
                return false;
            sounding = e.note;
        }
        else
        {
            if(e.note != sounding)
                return false;
            sounding = -1;
        }
    }
    return true;
}

arp::Arp Fresh()
{
    evs.clear();
    now = 0.0;
    arp::Arp a;
    a.Init(On, Off);
    return a;
}
} // namespace

int main()
{
    arp::Settings s;
    s.on   = true;
    s.rate = arp::kSixteenth; // 4 steps a beat

    {
        arp::Arp a = Fresh();
        a.KeyDown(64, 100);
        a.KeyDown(60, 100);
        a.KeyDown(67, 100);
        Run(a, s, 1.99);
        Check((Ons() == std::vector<int>{60, 64, 67, 60, 64, 67, 60, 64}), "up: sorted by pitch, 4 steps a beat");
        Check(Balanced(), "up: each note ends before the next");
    }
    {
        arp::Arp a = Fresh();
        s.pattern  = arp::kDown;
        a.KeyDown(64, 100);
        a.KeyDown(60, 100);
        a.KeyDown(67, 100);
        Run(a, s, 0.99);
        Check((Ons() == std::vector<int>{67, 64, 60, 67}), "down");
    }
    {
        arp::Arp a = Fresh();
        s.pattern  = arp::kUpDown;
        a.KeyDown(60, 100);
        a.KeyDown(64, 100);
        a.KeyDown(67, 100);
        Run(a, s, 1.99);
        Check((Ons() == std::vector<int>{60, 64, 67, 64, 60, 64, 67, 64}), "up-down: the ends once each");
    }
    {
        arp::Arp a = Fresh();
        s.pattern  = arp::kPlayed;
        a.KeyDown(67, 100);
        a.KeyDown(60, 100);
        a.KeyDown(64, 100);
        Run(a, s, 0.99);
        Check((Ons() == std::vector<int>{67, 60, 64, 67}), "as played");
    }
    {
        arp::Arp a = Fresh();
        s.pattern  = arp::kRandom;
        a.KeyDown(60, 100);
        a.KeyDown(64, 100);
        a.KeyDown(67, 100);
        Run(a, s, 8);
        bool only = true;
        for(int n : Ons())
            only &= n == 60 || n == 64 || n == 67;
        Check(only && Ons().size() == 33 && Balanced(), "random: only the keys held, every step (and the first on start)");
    }

    // No keys: the riff, from A2, with rests
    {
        arp::Arp a = Fresh();
        s.pattern  = arp::kUp;
        Run(a, s, 8);
        auto o = Ons();
        Check(o.size() > 8 && o.size() < 32 && o[0] == 45, "no keys: the riff from A2, with rests");
        Check(Balanced(), "the riff: each note ends before the next");
        a.KeyDown(50, 100);
        a.KeyUp(50);
        evs.clear();
        a.Restart();
        Run(a, s, 0.1);
        Check(!Ons().empty() && Ons()[0] == 50, "the riff follows the last key played");
    }

    // Latch: the chord stays after the keys go up; a new chord replaces it
    {
        arp::Arp a = Fresh();
        s.pattern  = arp::kUp;
        s.latch    = true;
        a.KeyDown(60, 100);
        a.KeyDown(63, 100);
        a.KeyUp(60);
        a.KeyUp(63);
        Run(a, s, 0.99);
        Check((Ons() == std::vector<int>{60, 63, 60, 63}), "latch: the chord stays");
        a.KeyDown(70, 100);
        evs.clear();
        Run(a, s, 0.5);
        Check((Ons() == std::vector<int>{70, 70}), "latch: a new key replaces the chord");
        a.KeyUp(70);
        s.latch = false;
        evs.clear();
        Run(a, s, 0.1);
        Check(a.Keys() == 0, "latch off: the latched chord is dropped");
    }
    s.latch = false;

    // Gate: 50 % of a sixteenth is 1/8 beat
    {
        arp::Arp a = Fresh();
        s.gate     = 0.5f;
        a.KeyDown(60, 100);
        Run(a, s, 0.99, 0.001);
        double len = -1;
        for(size_t i = 0; i + 1 < evs.size(); i++)
            if(evs[i].on && !evs[i + 1].on)
            {
                len = evs[i + 1].at - evs[i].at;
                break;
            }
        Check(len > 0.12 && len < 0.13, "gate 50 %: a note lasts half a step");
    }

    // MIDI clock: 24 pulses a beat; 1/16 is 6 pulses, 1/16 triplets 4
    {
        arp::Arp a = Fresh();
        a.KeyDown(60, 100);
        for(int i = 0; i < 24; i++)
            a.Clock(s);
        Check(a.Steps() == 4 + 1, "clock: 24 pulses are 4 sixteenths (and the first step on start)");
        s.rate = arp::kSixteenthTriplet;
        arp::Arp b = Fresh();
        b.KeyDown(60, 100);
        for(int i = 0; i < 24; i++)
            b.Clock(s);
        Check(b.Steps() == 6 + 1, "clock: 24 pulses are 6 sixteenth triplets");
        s.rate = arp::kSixteenth;
    }

    // Off: the note sounding ends, and nothing more plays
    {
        arp::Arp a = Fresh();
        s.gate     = 1.f;
        a.KeyDown(60, 100);
        Run(a, s, 0.1);
        s.on = false;
        Run(a, s, 1);
        Check(Balanced() && !evs.empty() && !evs.back().on, "off: the last note is let go");
        s.on = true;
    }

    printf("%s\n", failures ? "arp: FAILED" : "arp: all passed");
    return failures ? 1 : 0;
}
