// rodeo-groovebox's sequencer on the host (src/seq.h): the clock, steps landing
// on time, swing, gates and ties, patterns switching at the bar, lengths, mutes,
// the drum lanes, chords, recording, and MIDI clock from outside; long gates and
// a note's own, the time signature's bar, and nudging notes.
//
//   make test
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <utility>
#include <vector>
#include "lfo.h"
#include "seq.h"
#include "trs_out.h"

namespace
{
struct Ev
{
    enum Kind
    {
        On,
        Off,
        Clock,
        Start,
        Stop,
        StepStart,
    } kind;
    int    track, note, vel;
    double at; // beats
};

double          now = 0.0; // beats, as the test has advanced them
std::vector<Ev> evs;

struct Out : seq::Output
{
    void NoteOn(int t, int n, int v) override { evs.push_back({Ev::On, t, n, v, now}); }
    void NoteOff(int t, int n) override { evs.push_back({Ev::Off, t, n, 0, now}); }
    void Clock() override { evs.push_back({Ev::Clock, -1, 0, 0, now}); }
    void Start() override { evs.push_back({Ev::Start, -1, 0, 0, now}); }
    void Stop() override { evs.push_back({Ev::Stop, -1, 0, 0, now}); }
    void StepStarted(uint32_t s) override { evs.push_back({Ev::StepStart, -1, (int)s, 0, now}); }
} out;

int failures = 0;
void Check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

// Advance in small slices, as the audio callback does (16 frames at 48 kHz is
// 1/3 ms: at 120 BPM, 1/1500 of a beat). The slice here is finer, so an event's
// recorded time is within 1/2400 beat of when it should be.
constexpr double kSlice = 1.0 / 2400.0;
void Run(seq::Sequencer& s, double beats)
{
    double end = now + beats;
    while(now < end - 1e-12)
    {
        double d = kSlice < end - now ? kSlice : end - now;
        now += d;
        s.Advance(d);
    }
}

std::vector<Ev> Of(Ev::Kind k, int track = -2)
{
    std::vector<Ev> v;
    for(auto& e : evs)
        if(e.kind == k && (track == -2 || e.track == track))
            v.push_back(e);
    return v;
}

bool Near(double a, double b, double tol = 1.0 / 1000.0)
{
    return fabs(a - b) < tol;
}

// Every note on is ended before the same note starts again on that track, and
// nothing is left sounding.
bool Balanced()
{
    std::map<std::pair<int, int>, int> on;
    for(auto& e : evs)
    {
        if(e.kind == Ev::On)
        {
            if(on[{e.track, e.note}]++ != 0)
                return false;
        }
        else if(e.kind == Ev::Off)
        {
            if(on[{e.track, e.note}]-- != 1)
                return false;
        }
    }
    for(auto& kv : on)
        if(kv.second != 0)
            return false;
    return true;
}

// A fresh sequencer, its patterns a bar long (new ones are four: TestNewLength)
void Fresh(seq::Sequencer& s)
{
    s.Init(&out);
    for(int t = 0; t < seq::kTracks; t++)
        for(int k = 0; k < seq::kPatterns; k++)
            s.SetLength(t, k, seq::kBarSteps);
    evs.clear();
    now = 0.0;
}

seq::Step St(int note, int vel = 100, int gate = 4, int flags = 0)
{
    seq::Step s;
    s.note  = (uint8_t)note;
    s.vel   = (uint8_t)vel;
    s.gate  = (uint16_t)gate;
    s.flags = (uint8_t)flags;
    return s;
}

seq::Sequencer S; // big enough to keep off the stack

void TestClock()
{
    Fresh(S);
    Run(S, 4.0);
    // a pulse at 0 and every 1/24 beat after, playing or not
    Check(Of(Ev::Clock).size() == 4 * 24 + 1, "clock: 24 pulses a beat while stopped");
    Check(Of(Ev::On).empty(), "clock: no notes while stopped");
}

void TestSteps()
{
    Fresh(S);
    for(int i = 0; i < 16; i++)
        S.SetStep(seq::kBass, 0, i, St(36 + i));
    S.Play();
    Run(S, 4.0 - 1e-6); // one bar of sixteenths at 120 BPM: steps 0..15
    auto ons = Of(Ev::On, seq::kBass);
    bool ok  = ons.size() == 16;
    for(size_t i = 0; ok && i < ons.size(); i++)
        ok = ons[i].note == 36 + (int)i && Near(ons[i].at, i * 0.25);
    Check(ok, "steps: every sixteenth, on time, in order");
    auto offs = Of(Ev::Off, seq::kBass);
    Check(!offs.empty() && Near(offs[0].at, 0.125), "steps: a gate of 4/8 ends half a step later");
    Check(Of(Ev::Start).size() == 1, "steps: Play sends Start");
    S.Stop();
    Run(S, 0.01);
    Check(Of(Ev::Stop).size() == 1 && Balanced(), "steps: Stop sends Stop and ends every note");
}

void TestSwing()
{
    Fresh(S);
    for(int i = 0; i < 4; i++)
        S.SetStep(seq::kLead, 0, i, St(60 + i));
    S.swing = 0.5f;
    S.Play();
    Run(S, 1.0 - 1e-6);
    auto ons = Of(Ev::On, seq::kLead);
    Check(ons.size() == 4 && Near(ons[0].at, 0.0) && Near(ons[1].at, 0.25 + 0.125)
              && Near(ons[2].at, 0.5) && Near(ons[3].at, 0.75 + 0.125),
          "swing: every second step half a step late");
}

void TestTie()
{
    Fresh(S);
    S.SetStep(seq::kBass, 0, 0, St(40, 100, 4, seq::kTie));
    S.SetStep(seq::kBass, 0, 1, St(43));
    S.SetStep(seq::kBass, 0, 4, St(45, 100, 4, seq::kTie));
    S.SetStep(seq::kBass, 0, 5, St(45));
    S.Play();
    Run(S, 2.0);
    auto& e = evs;
    // 40 on, 43 on, then 40 off just after: legato
    int on43 = -1, off40 = -1;
    for(int i = 0; i < (int)e.size(); i++)
    {
        if(e[i].kind == Ev::On && e[i].note == 43 && on43 < 0)
            on43 = i;
        if(e[i].kind == Ev::Off && e[i].note == 40 && off40 < 0)
            off40 = i;
    }
    Check(on43 >= 0 && off40 > on43, "tie: the next note starts before the tied one ends");
    auto ons45 = 0;
    for(auto& x : e)
        ons45 += x.kind == Ev::On && x.note == 45;
    Check(ons45 == 1, "tie: tied into the same note, it holds without restarting");
    S.Stop();
    Run(S, 0.01);
    Check(Balanced(), "tie: every note ends");
}

void TestPatterns()
{
    Fresh(S);
    S.SetStep(seq::kLead, 0, 0, St(60));
    S.SetStep(seq::kLead, 1, 0, St(72));
    S.Play();
    Run(S, 1.0);
    S.Select(seq::kLead, 1);
    Check(S.Queued(seq::kLead) == 1 && S.PatternOf(seq::kLead) == 0, "patterns: queued while playing");
    Run(S, 3.0 + 0.01);
    auto ons = Of(Ev::On, seq::kLead);
    Check(ons.size() == 2 && ons[1].note == 72 && Near(ons[1].at, 4.0),
          "patterns: the queued one starts at the bar");
    Check(S.PatternOf(seq::kLead) == 1 && S.Queued(seq::kLead) == -1, "patterns: and is playing");
    S.Stop();
    Run(S, 0.01);
    S.Select(seq::kLead, 2);
    Check(S.PatternOf(seq::kLead) == 2, "patterns: stopped, a change is at once");
}

void TestLength()
{
    Fresh(S);
    S.SetStep(seq::kBass, 0, 0, St(40));
    S.SetLength(seq::kBass, 0, 3);
    S.Play();
    Run(S, 3.0 - 1e-6); // 12 steps: the 3-step pattern four times
    auto ons = Of(Ev::On, seq::kBass);
    bool ok  = ons.size() == 4;
    for(size_t i = 0; ok && i < ons.size(); i++)
        ok = Near(ons[i].at, i * 0.75);
    Check(ok, "length: a 3-step pattern repeats every 3 steps");
}

void TestMuteDrumsChords()
{
    Fresh(S);
    S.SetStep(seq::kDrums, 0, 0, St(0x01 | 0x04 | 0x80)); // kick, lane 2, lane 7
    S.chord = seq::kMinor;
    S.SetChord(0, 0, 60);
    S.SetStep(seq::kBass, 0, 0, St(36));
    S.SetMute(seq::kBass, true);
    S.Play();
    Run(S, 0.1);
    auto drums = Of(Ev::On, seq::kDrums);
    Check(drums.size() == 3 && drums[0].note == 36 && drums[1].note == 38 && drums[2].note == 43,
          "drums: a step's lanes play kit notes 36 up");
    auto ch = Of(Ev::On, seq::kChords);
    Check(ch.size() == 3 && ch[0].note == 60 && ch[1].note == 63 && ch[2].note == 67,
          "chords: SetChord fills the step with the shape's notes");
    Check(Of(Ev::On, seq::kBass).empty(), "mute: a muted track plays nothing");
}

void TestToggle()
{
    Fresh(S);
    using seq::kChords;
    Check(S.Toggle(kChords, 0, 2, 60) == 1 && S.Toggle(kChords, 0, 2, 64) == 1 && S.Toggle(kChords, 0, 2, 67) == 1,
          "toggle: three notes into a chord step");
    Check(S.Toggle(kChords, 0, 2, 70) == -1, "toggle: not a fourth");
    Check(S.Toggle(kChords, 0, 2, 64) == 0, "toggle: one note out of the chord");
    int notes[8], n = seq::StepNotes(kChords, S.Get(kChords, 0).s[2], notes);
    Check(n == 2 && notes[0] == 60 && notes[1] == 67, "toggle: the other two stay");
    S.Toggle(kChords, 0, 2, 60);
    S.Toggle(kChords, 0, 2, 67);
    Check(S.Get(kChords, 0).s[2].note == 0, "toggle: the last note out empties the step");
    Check(S.Toggle(seq::kBass, 0, 0, 40) == 1 && S.Toggle(seq::kBass, 0, 0, 43) == 1
              && S.Get(seq::kBass, 0).s[0].note == 40 && S.Get(seq::kBass, 0).s[0].more[0] == 43,
          "toggle: on bass a new note joins the step's (for the arp)");
    S.Toggle(seq::kBass, 0, 0, 40);
    Check(S.Toggle(seq::kBass, 0, 0, 43) == 0 && S.Get(seq::kBass, 0).s[0].note == 0, "toggle: and the same notes delete them");
    Check(S.Toggle(seq::kDrums, 0, 1, 2) == 1 && S.Get(seq::kDrums, 0).s[1].note == 4, "toggle: a drum lane");
    S.Toggle(kChords, 0, 4, 62);
    S.Toggle(kChords, 0, 4, 65);
    Check(S.SetNoteVel(kChords, 0, 4, 65, 40) && !S.SetNoteVel(kChords, 0, 4, 66, 40),
          "velocity: one note of a chord, not a note that isn't there");
    S.SetNoteVel(seq::kDrums, 0, 1, 2, 30);
    S.Play();
    Run(S, 1.2);
    auto ons = Of(Ev::On, kChords);
    Check(ons.size() == 2 && ons[0].note == 62 && ons[1].note == 65, "toggle: a chord step plays its own notes");
    Check(ons.size() == 2 && ons[0].vel == 100 && ons[1].vel == 40, "velocity: each note of a chord its own");
    auto dr = Of(Ev::On, seq::kDrums);
    Check(dr.size() == 1 && dr[0].vel == 30, "velocity: a drum lane its own");
    S.Stop();
    Run(S, 0.01);
    Check(Balanced(), "toggle: every note ends");
}

void TestAccent()
{
    Fresh(S);
    S.SetStep(seq::kLead, 0, 0, St(60, 90, 4, seq::kAccent));
    S.Play();
    Run(S, 0.1);
    auto ons = Of(Ev::On, seq::kLead);
    Check(ons.size() == 1 && ons[0].vel == 117, "accent: velocity up by 27");
}

void TestNewLength()
{
    S.Init(&out);
    Check(S.Get(seq::kBass, 3).len == 4 * seq::kBarSteps && seq::kNewBars * seq::MeterBar(seq::k78) <= seq::kSteps,
          "length: a new pattern is four bars, and four bars of any time signature fit");
}

void TestRecord()
{
    Fresh(S);
    S.Play();
    Run(S, 0.25 + 0.05); // just after step 1 began
    int a = S.Record(seq::kLead, 64, 90);
    Run(S, 0.15);        // late in step 1: step 2 is nearer
    int b = S.Record(seq::kLead, 67, 80);
    Check(a == 1 && b == 2, "record: to the nearest step");
    Check(S.Get(seq::kLead, 0).s[1].note == 64 && S.Get(seq::kLead, 0).s[2].vel == 80,
          "record: the note and velocity are kept");
    size_t before = Of(Ev::On, seq::kLead).size();
    Run(S, 0.2);
    Check(Of(Ev::On, seq::kLead).size() == before, "record: a step recorded early isn't played twice");
    Run(S, 4.0);
    Check(Of(Ev::On, seq::kLead).size() == before + 2, "record: next time round both play");
    Fresh(S);
    S.Play();
    S.SetStep(seq::kDrums, 0, 2, St(0x02));
    Run(S, 0.4);
    S.Record(seq::kDrums, 36, 100); // late in step 1: into step 2's kick
    Run(S, 0.2);
    auto d = Of(Ev::On, seq::kDrums);
    Check(S.Get(seq::kDrums, 0).s[2].note == 0x03 && d.size() == 1 && d[0].note == 37,
          "record: a drum lane joins the step; the other lanes still play");
    Check(S.Record(seq::kDrums, 50, 100) == -1, "record: a note outside the kit's lanes is ignored");
}

void TestExternal()
{
    Fresh(S);
    S.SetStep(seq::kBass, 0, 0, St(40));
    S.SetStep(seq::kBass, 0, 1, St(41));
    for(int i = 0; i < 3; i++) // clock running before Start
        S.ExternalPulse();
    S.Play(true);
    S.ExternalPulse(); // the downbeat
    auto ons = Of(Ev::On, seq::kBass);
    Check(ons.size() == 1 && ons[0].note == 40, "external: the first pulse after Start plays step 0");
    for(int i = 0; i < 5; i++)
        S.ExternalPulse();
    Check(Of(Ev::On, seq::kBass).size() == 1, "external: five pulses later, still step 0");
    S.ExternalPulse();
    Check(Of(Ev::On, seq::kBass).size() == 2, "external: the sixth pulse plays step 1");
    Check(Of(Ev::Clock).size() == 3 + 7, "external: each pulse passes through as clock");
}

void TestLfo()
{
    lfo::Lfo l;
    l.Reset();
    // a bar is four beats: a quarter of the way, the sine is at its top
    float top = l.Advance(lfo::kSine, 700, 1.0);
    Check(fabsf(top - 1.f) < 1e-4f, "lfo: a 1-bar sine is at its top after a beat");
    float bottom = l.Advance(lfo::kSine, 700, 2.0);
    Check(fabsf(bottom + 1.f) < 1e-4f, "lfo: and at its bottom after three");
    l.Advance(lfo::kSine, 700, 1.0);
    Check(l.Phase() < 1e-6, "lfo: back to the start after four");
    l.Reset();
    Check(l.Advance(lfo::kSquare, 500, 0.25) == 1.f && l.Advance(lfo::kSquare, 500, 0.5) == -1.f,
          "lfo: a 1/4 square is high, then low half a beat later");
    l.Reset();
    Check(fabsf(l.Advance(lfo::kTriangle, 500, 0.25) - 1.f) < 1e-4f && fabsf(l.Advance(lfo::kSaw, 500, 0.0) - 0.5f) < 1e-4f,
          "lfo: triangle and saw where they should be");
    l.Reset();
    l.Advance(lfo::kRandom, 500, 1.0); // a new cycle: a new level
    float a = l.Advance(lfo::kRandom, 500, 0.3), b = l.Advance(lfo::kRandom, 500, 0.3);
    float c = l.Advance(lfo::kRandom, 500, 0.5);
    Check(a == b && a != c && a >= -1.f && a <= 1.f, "lfo: random holds through a cycle, then changes");
    // the rate between divisions, and the pot's detents
    Check(fabsf(lfo::Beats(750) - 4.f * sqrtf(2.f)) < 1e-3f, "lfo: halfway from a bar to two bars is 4 sqrt 2 beats");
    Check(lfo::RateFromPot(0.7f) == 700 && lfo::RateFromPot(0.71f) == 700 && lfo::RateFromPot(0.69f) == 700,
          "lfo: the pot holds a division across its detent");
    int mid = lfo::RateFromPot(0.75f);
    Check(mid > 700 && mid < 800 && lfo::RateFromPot(0.0f) == 0 && lfo::RateFromPot(1.f) == 1000,
          "lfo: and sweeps between them, end to end");
    int prev = -1;
    bool rising = true;
    for(int i = 0; i <= 1000; i++)
    {
        int r = lfo::RateFromPot(i / 1000.f);
        rising &= r >= prev;
        prev = r;
    }
    Check(rising, "lfo: the pot's rate never goes backwards");
    Check(lfo::RateName(700) && !lfo::RateName(750), "lfo: a division has a name, between them none");
}

// Random patterns, ties and gates, played a while and stopped: nothing sticks

// A gate as long as four bars; and each chord note and drum lane its own
void TestLongAndOwnGates()
{
    Fresh(S);
    S.SetStep(seq::kBass, 0, 0, St(36, 100, 3 * 32)); // three beats
    S.SetStep(seq::kLead, 0, 0, St(60, 100, seq::kGateMax));
    S.Play();
    Run(S, 3.9);
    auto offs = Of(Ev::Off, seq::kBass);
    Check(offs.size() == 1 && Near(offs[0].at, 3.0), "gates: three beats long");
    Check(Of(Ev::Off, seq::kLead).empty(), "gates: four bars long, still sounding at the end of the bar");
    Run(S, 0.2);
    auto lead = Of(Ev::On, seq::kLead);
    Check(lead.size() == 2 && Near(lead[1].at, 4.0) && Of(Ev::Off, seq::kLead).size() == 1,
          "gates: longer than its pattern, a note starts again when the pattern comes round");
    S.Stop();
    Run(S, 0.01);

    Fresh(S);
    seq::Step c = St(60, 100, 8);
    c.more[0] = 64, c.more[1] = 67;
    c.gates[1] = 16; // E: two steps
    c.gates[2] = 32; // G: a beat
    S.SetStep(seq::kChords, 0, 0, c);
    seq::Step d = St(0b101, 100, 2); // kick and lane 3
    d.gates[2] = 40;
    S.SetStep(seq::kDrums, 0, 0, d);
    S.Play();
    Run(S, 1.5);
    std::map<int, double> end;
    for(auto& e : Of(Ev::Off))
        if(!end.count(e.track * 1000 + e.note))
            end[e.track * 1000 + e.note] = e.at;
    Check(Near(end[3000 + 60], 0.25) && Near(end[3000 + 64], 0.5) && Near(end[3000 + 67], 1.0),
          "gates: each chord note ends on its own gate");
    Check(Near(end[36], 0.0625) && Near(end[38], 1.25), "gates: each drum lane ends on its own gate");
    Check(seq::GateNext(4, 1) == 5 && seq::GateNext(8, 1) == 12 && seq::GateNext(32, 1) == 40
              && seq::GateNext(256, 1) == 288 && seq::GateNext(seq::kGateMax, 1) == seq::kGateMax
              && seq::GateNext(40, -1) == 32 && seq::GateNext(12, -1) == 8 && seq::GateNext(1, -1) == 1,
          "gates: the encoder's clicks grow with the gate");
    char b1[24], b2[24], b3[24], b4[24];
    seq::GateName(3, b1, sizeof b1), seq::GateName(12, b2, sizeof b2), seq::GateName(96, b3, sizeof b3);
    seq::GateName(seq::kGateMax, b4, sizeof b4);
    Check(!strcmp(b1, "3/8") && !strcmp(b2, "1.5 steps") && !strcmp(b3, "3 beats") && !strcmp(b4, "4 bars"),
          "gates: named in eighths, steps, beats and bars");
}

// 3/4: a bar of 12 steps, where a queued pattern starts
void TestMeter()
{
    Fresh(S);
    S.bar = seq::MeterBar(seq::k34);
    S.SetStep(seq::kLead, 0, 0, St(60));
    S.SetStep(seq::kLead, 1, 0, St(72));
    S.SetLength(seq::kLead, 0, 12);
    S.SetLength(seq::kLead, 1, 12);
    S.Play();
    Run(S, 1.0);
    S.Select(seq::kLead, 1);
    Run(S, 2.0 + 0.01);
    auto ons = Of(Ev::On, seq::kLead);
    Check(ons.size() == 2 && ons[1].note == 72 && Near(ons[1].at, 3.0), "meter: in 3/4 the bar is three beats");
    Check(seq::MeterBar(seq::k78) == 14 && seq::MeterBeat(seq::k68) == 6, "meter: 7/8's bar, 6/8's beat");
}

void TestNudge()
{
    Fresh(S);
    int to = -1, tv = -1;
    // a mono track: the note moves, onto an empty step
    S.SetStep(seq::kBass, 0, 2, St(40, 90, 12));
    Check(S.Nudge(seq::kBass, 0, 2, 40, 1, 0, &to, &tv) && to == 3 && tv == 40
              && S.Get(seq::kBass, 0).s[3].note == 40 && S.Get(seq::kBass, 0).s[3].gate == 12
              && S.Get(seq::kBass, 0).s[2].note == 0,
          "nudge: a bass note a step later, its gate with it");
    S.SetStep(seq::kBass, 0, 4, St(43));
    Check(S.Nudge(seq::kBass, 0, 3, 40, 1, 0, &to, &tv) && S.Get(seq::kBass, 0).s[4].note == 40
              && S.Get(seq::kBass, 0).s[3].note == 43,
          "nudge: onto another note, the two swap");
    Check(S.Nudge(seq::kBass, 0, 4, 40, 0, 1, &to, &tv) && tv == 41 && S.Get(seq::kBass, 0).s[4].note == 41,
          "nudge: a semitone up");
    S.SetLength(seq::kBass, 0, 8);
    S.SetStep(seq::kBass, 0, 0, St(30));
    Check(S.Nudge(seq::kBass, 0, 0, 30, -1, 0, &to, &tv) && to == 7, "nudge: wraps within the length");
    Check(!S.Nudge(seq::kBass, 0, 1, 50, 1, 0, &to, &tv), "nudge: no note, nothing moves");

    // the drum track: one lane moves, the rest of the step stays
    seq::Step d = St(0b11, 110);
    d.vels[1]  = 60;
    d.gates[1] = 20;
    S.SetStep(seq::kDrums, 0, 0, d);
    Check(S.Nudge(seq::kDrums, 0, 0, 1, 1, 0, &to, &tv), "nudge: a drum lane a step later");
    int v = 0, g = 0;
    Check(S.Get(seq::kDrums, 0).s[0].note == 0b01 && S.NoteAt(seq::kDrums, 0, 1, 1, &v, &g) && v == 60 && g == 20,
          "nudge: the lane takes its velocity and gate");
    Check(S.Nudge(seq::kDrums, 0, 1, 1, 0, 2, &to, &tv) && tv == 3 && S.Get(seq::kDrums, 0).s[1].note == 0b1000,
          "nudge: a drum hit to another lane");

    // a chord: one note joins the next step, unless it's full
    seq::Step c = St(60);
    c.more[0] = 64, c.more[1] = 67;
    c.gates[2] = 24;
    S.SetStep(seq::kChords, 0, 0, c);
    S.SetStep(seq::kChords, 0, 1, St(48));
    Check(S.Nudge(seq::kChords, 0, 0, 67, 1, 0, &to, &tv) && S.NoteAt(seq::kChords, 0, 1, 67, &v, &g) && g == 24
              && !S.NoteAt(seq::kChords, 0, 0, 67, nullptr, nullptr) && S.Get(seq::kChords, 0).s[0].more[1] == 0,
          "nudge: a chord note moves to the next step, its gate with it");
    seq::Step full = St(50);
    full.more[0] = 53, full.more[1] = 57;
    S.SetStep(seq::kChords, 0, 2, full);
    Check(!S.Nudge(seq::kChords, 0, 1, 67, 1, 0, &to, &tv), "nudge: not into a full chord step");
    Check(S.Nudge(seq::kChords, 0, 0, 60, 0, 4, &to, &tv) && S.NoteAt(seq::kChords, 0, 0, 64, nullptr, nullptr)
              && S.NoteAt(seq::kChords, 0, 0, 60, nullptr, nullptr),
          "nudge: up onto a note of the same step, the two swap");
    // the steps view: a whole step
    Check(S.MoveStep(seq::kChords, 0, 2, -1) == 1 && S.Get(seq::kChords, 0).s[1].note == 50,
          "nudge: a whole step, swapped with the one before");
}

// Patterns to four bars: a long one plays through, starts from its top when it
// comes in at a bar, and holds a note four bars long
void TestLongPatterns()
{
    Fresh(S);
    S.SetLength(seq::kBass, 0, 32);
    S.SetStep(seq::kBass, 0, 0, St(36));
    S.SetStep(seq::kBass, 0, 20, St(48));
    S.SetLength(seq::kLead, 1, 64);
    S.SetStep(seq::kLead, 1, 0, St(60, 100, seq::kGateMax));
    S.Play();
    Run(S, 1.0);
    S.Select(seq::kLead, 1); // in at the next bar, beat 4
    Run(S, 18.9);             // to beat 19.9
    auto bass = Of(Ev::On, seq::kBass);
    Check(bass.size() >= 3 && bass[1].note == 48 && Near(bass[1].at, 5.0) && Near(bass[2].at, 8.0),
          "long patterns: a two-bar pattern plays its second bar, then comes round");
    auto lead = Of(Ev::On, seq::kLead);
    Check(lead.size() == 1 && Near(lead[0].at, 4.0) && S.TrackStep(seq::kLead) == 63,
          "long patterns: a queued one starts from its first step");
    Check(Of(Ev::Off, seq::kLead).empty(), "long patterns: a note four bars long still sounding");
    Run(S, 0.2);
    auto off = Of(Ev::Off, seq::kLead);
    Check(off.size() == 1 && Near(off[0].at, 20.0), "long patterns: and ending four bars on");
    S.Stop();
    Run(S, 0.01);
}


// A chord step of these notes, held `gate` eighths of a step
seq::Step Chord3(int a, int b, int c, int gate, int flags = 0)
{
    seq::Step st = St(a, 100, gate, flags);
    st.more[0]   = (uint8_t)b;
    st.more[1]   = (uint8_t)c;
    return st;
}

std::vector<int> Notes(int track)
{
    std::vector<int> v;
    for(auto& e : Of(Ev::On, track))
        v.push_back(e.note);
    return v;
}

void TestArp()
{
    constexpr int kBar = 16 * seq::kGateUnits;
    // Up, a 1/16 rate: the chord's notes one a step, for the step's gate (a bar)
    Fresh(S);
    S.arp[seq::kChords].mode = seq::kArpUp;
    S.SetStep(seq::kChords, 0, 0, Chord3(67, 60, 64, kBar));
    S.Play();
    Run(S, 4.0 - 1e-6);
    auto ons = Of(Ev::On, seq::kChords);
    bool ok  = ons.size() == 16;
    for(size_t i = 0; ok && i < ons.size(); i++)
        ok = ons[i].note == (int[]){60, 64, 67}[i % 3] && Near(ons[i].at, i * 0.25);
    Check(ok, "arp: up, low to high, a note a sixteenth for the step's bar-long gate");
    auto offs = Of(Ev::Off, seq::kChords);
    Check(!offs.empty() && Near(offs[0].at, 0.125), "arp: a 50 % gate ends each note half way to the next");
    S.Stop();
    Run(S, 0.01);
    Check(Balanced(), "arp: Stop ends it");

    // The modes, over two octaves
    struct Case
    {
        int              mode;
        std::vector<int> want;
        const char*      what;
    } cases[] = {
        {seq::kArpDown, {79, 76, 72, 67, 64, 60, 79}, "arp: down, from the top octave"},
        {seq::kArpUpDown, {60, 64, 67, 72, 76, 79, 76, 72, 67, 64, 60, 64}, "arp: up-down, the ends once each"},
        {seq::kArpDownUp, {79, 76, 72, 67, 64, 60, 64, 67, 72, 76, 79, 76}, "arp: down-up"},
        {seq::kArpOrder, {67, 60, 64, 79, 72, 76, 67}, "arp: order, as the step lists them"},
    };
    for(const Case& c : cases)
    {
        Fresh(S);
        S.arp[seq::kChords].mode    = (uint8_t)c.mode;
        S.arp[seq::kChords].octaves = 2;
        S.SetStep(seq::kChords, 0, 0, Chord3(67, 60, 64, kBar));
        S.Play();
        Run(S, c.want.size() * 0.25 - 1e-6);
        Check(Notes(seq::kChords) == c.want, c.what);
    }

    // Random stays within the notes
    Fresh(S);
    S.arp[seq::kChords].mode    = seq::kArpRandom;
    S.arp[seq::kChords].octaves = 3;
    S.SetStep(seq::kChords, 0, 0, Chord3(60, 64, 67, kBar));
    S.Play();
    Run(S, 4.0 - 1e-6);
    ok = Notes(seq::kChords).size() == 16;
    for(int n : Notes(seq::kChords))
        ok = ok && (n % 12 == 0 || n % 12 == 4 || n % 12 == 7) && n >= 60 && n <= 91;
    Check(ok, "arp: random, among the chord's notes over three octaves");

    // The rates; and the gate shorter than the rate's grid ends it
    Fresh(S);
    S.arp[seq::kChords].mode = seq::kArpUp;
    S.arp[seq::kChords].rate = 3; // 1/8T: 8 pulses, a third of a beat
    S.SetStep(seq::kChords, 0, 0, Chord3(60, 64, 67, 4 * seq::kGateUnits)); // a beat
    S.Play();
    Run(S, 2.0);
    ons = Of(Ev::On, seq::kChords);
    Check(ons.size() == 3 && Near(ons[1].at, 1 / 3.0) && Near(ons[2].at, 2 / 3.0),
          "arp: 1/8T, three notes in the step's one-beat gate, then it stops");

    // Legato: each note runs on into the next
    Fresh(S);
    S.arp[seq::kChords].mode = seq::kArpUp;
    S.arp[seq::kChords].gate = seq::kArpGateLegato;
    S.SetStep(seq::kChords, 0, 0, Chord3(60, 64, 67, 4 * seq::kGateUnits));
    S.Play();
    Run(S, 2.0);
    offs = Of(Ev::Off, seq::kChords);
    Check(offs.size() == 4 && offs[0].note == 60 && Near(offs[0].at, 0.25 + 0.25 / 24), "arp: legato, overlapping into the next note");
    Check(Balanced(), "arp: legato leaves nothing hanging");

    // A new step starts it again; a tie carries it on in its place, with the next step's notes
    Fresh(S);
    S.arp[seq::kChords].mode = seq::kArpUp;
    S.SetStep(seq::kChords, 0, 0, Chord3(60, 64, 67, 8 * seq::kGateUnits));
    S.SetStep(seq::kChords, 0, 8, Chord3(62, 65, 69, 8 * seq::kGateUnits));
    S.Play();
    Run(S, 4.0 - 1e-6);
    auto n = Notes(seq::kChords);
    Check(n.size() == 16 && n[7] == 64 && n[8] == 62, "arp: the next chord step starts again from its lowest");
    Fresh(S);
    S.arp[seq::kChords].mode = seq::kArpUp;
    S.SetStep(seq::kChords, 0, 0, Chord3(60, 64, 67, 8 * seq::kGateUnits, seq::kTie));
    S.SetStep(seq::kChords, 0, 8, Chord3(62, 65, 69, 8 * seq::kGateUnits));
    S.Play();
    Run(S, 4.0 - 1e-6);
    n = Notes(seq::kChords);
    Check(n.size() == 16 && n[7] == 64 && n[8] == 69 && n[9] == 62, "arp: a tie carries it on in its place");

    // Swing: a 1/16 arp swings with the steps
    Fresh(S);
    S.arp[seq::kChords].mode = seq::kArpUp;
    S.swing                  = 0.5f;
    S.SetStep(seq::kChords, 0, 0, Chord3(60, 64, 67, kBar));
    S.Play();
    Run(S, 1.0 - 1e-6);
    ons = Of(Ev::On, seq::kChords);
    Check(ons.size() == 4 && Near(ons[1].at, 0.375) && Near(ons[2].at, 0.5) && Near(ons[3].at, 0.875),
          "arp: swing, every second sixteenth late as the steps are");

    // Accent: the first note only; mute: silent
    Fresh(S);
    S.arp[seq::kChords].mode = seq::kArpUp;
    S.SetStep(seq::kChords, 0, 0, Chord3(60, 64, 67, kBar, seq::kAccent));
    S.Play();
    Run(S, 1.0 - 1e-6);
    ons = Of(Ev::On, seq::kChords);
    Check(ons.size() == 4 && ons[0].vel == 127 && ons[1].vel == 100, "arp: an accent on its first note");
    Fresh(S);
    S.arp[seq::kChords].mode = seq::kArpUp;
    S.SetStep(seq::kChords, 0, 0, Chord3(60, 64, 67, kBar));
    S.SetMute(seq::kChords, true);
    S.Play();
    Run(S, 1.0);
    Check(Of(Ev::On, seq::kChords).empty(), "arp: muted, silent");

    // Bass: one note over octaves; with the arp on, a step takes three notes
    Fresh(S);
    S.arp[seq::kBass].mode    = seq::kArpUp;
    S.arp[seq::kBass].octaves = 3;
    S.arp[seq::kBass].rate    = 4; // 1/8
    S.SetStep(seq::kBass, 0, 0, St(36, 100, kBar));
    S.Play();
    Run(S, 3.0 - 1e-6);
    Check(Notes(seq::kBass) == std::vector<int>({36, 48, 60, 36, 48, 60}), "arp: bass, one note over three octaves, 1/8");
    Fresh(S);
    S.arp[seq::kLead].mode = seq::kArpUp;
    S.Toggle(seq::kLead, 0, 0, 60);
    S.Toggle(seq::kLead, 0, 0, 67);
    int r = S.Toggle(seq::kLead, 0, 0, 63);
    Check(r == 1 && S.Get(seq::kLead, 0).s[0].note == 60 && S.Get(seq::kLead, 0).s[0].more[1] == 63,
          "arp: lead, with it on, a step takes three notes");
    Check(S.Toggle(seq::kLead, 0, 0, 70) == -1, "arp: lead, and no fourth");
    S.arp[seq::kLead].mode = seq::kArpOff;
    S.Toggle(seq::kLead, 0, 1, 60);
    Check(S.Toggle(seq::kLead, 0, 1, 64) == 1 && S.Get(seq::kLead, 0).s[1].note == 60 && S.Get(seq::kLead, 0).s[1].more[0] == 64,
          "arp: lead, with it off, the roll still adds notes for it");
    S.Toggle(seq::kLead, 0, 1, 60);
    Check(S.Get(seq::kLead, 0).s[1].note == 64 && S.Get(seq::kLead, 0).s[1].more[0] == 0,
          "arp: lead, taking the first note out leaves the others");
    S.SetStep(seq::kLead, 0, 0, Chord3(60, 64, 67, 4));
    S.Play();
    Run(S, 0.2);
    Check(Notes(seq::kLead) == std::vector<int>({60}), "arp: lead, off, plays a step's first note only");
}

void TestFuzz()
{
    srand(7);
    bool ok = true;
    for(int round = 0; round < 50 && ok; round++)
    {
        Fresh(S);
        for(int t = 0; t < seq::kTracks; t++)
            for(int p = 0; p < 2; p++)
            {
                for(int i = 0; i < seq::kSteps; i++)
                    if(rand() % 2)
                    {
                        seq::Step st = St(t == seq::kDrums ? 1 + rand() % 255 : 30 + rand() % 50,
                                          1 + rand() % 127, 1 + rand() % seq::kGateMax, rand() % 4);
                        for(auto& g : st.gates) // per-note gates, some following the step's
                            g = rand() % 2 ? 0 : 1 + rand() % seq::kGateMax;
                        st.more[0] = rand() % 2 ? 30 + rand() % 50 : 0; // may repeat a note: still balanced
                        st.more[1] = rand() % 2 ? 30 + rand() % 50 : 0;
                        S.SetStep(t, p, i, st);
                    }
                S.SetLength(t, p, 1 + rand() % seq::kSteps);
            }
        S.swing = (rand() % 8) / 10.f;
        S.chord = rand() % seq::kChordShapes;
        for(int t = seq::kBass; t < seq::kTracks; t++) // arps, sometimes
        {
            S.arp[t].mode    = (uint8_t)(rand() % 3 ? rand() % seq::kArpModes : seq::kArpOff);
            S.arp[t].rate    = (uint8_t)(rand() % seq::kArpRates);
            S.arp[t].octaves = (uint8_t)(1 + rand() % seq::kArpOctavesMax);
            S.arp[t].gate    = (uint8_t)(rand() % 4 ? 5 + rand() % 96 : seq::kArpGateLegato);
        }
        S.Play();
        for(int bar = 0; bar < 4; bar++)
        {
            for(int t = 0; t < seq::kTracks; t++)
                S.Select(t, rand() % 2);
            Run(S, 1.0 + (rand() % 100) / 37.0);
        }
        S.Stop();
        Run(S, 0.01);
        ok = Balanced();
    }
    Check(ok, "fuzz: random patterns, ties, gates, arps and switches leave no note stuck");
}

// The TRS MIDI out: what reaches the wire, and in what order
std::vector<int> Wire(TrsOut& o, int most = 100000)
{
    std::vector<int> v;
    uint8_t          b;
    while((int)v.size() < most && o.Next(b))
        v.push_back(b);
    return v;
}

void TestTrsOut()
{
    using V = std::vector<int>;
    {
        TrsOut o;
        o.Queue(0xF8, 0, 0);
        o.Queue(0x90, 60, 100);
        Check(Wire(o).empty(), "TRS out: off, nothing");
        o.SetMode(TrsOut::kClock);
        o.Queue(0xFA, 0, 0);
        o.Queue(0xF8, 0, 0);
        o.Queue(0x90, 60, 100);
        o.Queue(0x80, 60, 0);
        o.Queue(0xFC, 0, 0);
        Check(Wire(o) == V({0xFA, 0xF8, 0xFC}), "TRS out: clock, only Start, clock and Stop, in order");
    }
    {
        TrsOut o;
        o.SetMode(TrsOut::kAll);
        o.Queue(0x93, 60, 100);
        o.Queue(0x93, 64, 90);
        V a = Wire(o, 1);
        o.Queue(0xF8, 0, 0);
        V b = Wire(o);
        Check(a == V({0x93}) && b == V({0xF8, 60, 100, 0x93, 64, 90}), "TRS out: a clock tick goes ahead of queued notes");
        // Turned down to clock with one note off half sent and another note sounding
        o.Queue(0x83, 60, 0);
        a = Wire(o, 1);
        o.SetMode(TrsOut::kClock);
        o.Queue(0x83, 64, 0); // the sequencer's own off, later: already sent
        b = Wire(o);
        Check(a == V({0x83}) && b == V({60, 0, 0x83, 64, 0}), "TRS out: leaving all ends the notes, once, message whole");
    }
    {
        // More notes than the wire can take: some are dropped, none is left sounding
        TrsOut o;
        o.SetMode(TrsOut::kAll);
        V wire;
        for(int i = 0; i < 4000; i++)
        {
            int n = rand() % 128, ch = rand() % 4;
            o.Queue((uint8_t)((rand() % 2 ? 0x90 : 0x80) | ch), (uint8_t)n, 100);
            for(int b : Wire(o, 1))
                wire.push_back(b);
            if(i == 3000)
                o.SetMode(TrsOut::kClock), o.SetMode(TrsOut::kAll);
        }
        o.SetMode(TrsOut::kOff);
        for(int b : Wire(o))
            wire.push_back(b);
        std::map<std::pair<int, int>, bool> on;
        bool                                whole = wire.size() % 3 == 0;
        for(size_t i = 0; whole && i < wire.size(); i += 3)
        {
            whole = wire[i] >= 0x80 && wire[i + 1] < 0x80 && wire[i + 2] < 0x80;
            on[{wire[i] & 0x0F, wire[i + 1]}] = (wire[i] & 0xF0) == 0x90;
        }
        bool stuck = false;
        for(auto& k : on)
            stuck |= k.second;
        Check(whole && !stuck && wire.size() > 3000, "TRS out: flooded, messages stay whole and no note sticks");
    }
}
} // namespace

int main()
{
    TestClock();
    TestSteps();
    TestSwing();
    TestTie();
    TestPatterns();
    TestLength();
    TestMuteDrumsChords();
    TestAccent();
    TestToggle();
    TestNewLength();
    TestRecord();
    TestExternal();
    TestLfo();
    TestLongAndOwnGates();
    TestMeter();
    TestNudge();
    TestLongPatterns();
    TestArp();
    TestFuzz();
    TestTrsOut();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
