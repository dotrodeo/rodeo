// The sequencer. See seq.h.
#include "seq.h"

#include <initializer_list>
#include <stdio.h>

namespace seq
{
namespace
{
constexpr double kNever = 1e300;

const int8_t kChordIntervals[kChordShapes][3] = {
    {0, 4, 7},   // major
    {0, 3, 7},   // minor
    {0, 2, 7},   // sus2
    {0, 5, 7},   // sus4
    {0, 4, 11},  // major 7, no fifth
    {0, 3, 10},  // minor 7, no fifth
    {0, 4, 10},  // dominant 7, no fifth
    {0, 7, 12},  // power
    {0, 12, -1}, // octave
};

inline int Clamp(int x, int lo, int hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}
} // namespace

const char* TrackName(int track)
{
    static const char* const kNames[kTracks] = {"drums", "bass", "lead", "chords"};
    return track >= 0 && track < kTracks ? kNames[track] : "?";
}

const char* ChordName(int chord)
{
    static const char* const kNames[kChordShapes]
        = {"major", "minor", "sus2", "sus4", "maj7", "min7", "7", "power", "octave"};
    return chord >= 0 && chord < kChordShapes ? kNames[chord] : "?";
}

int ChordNotes(int chord, int root, int* out)
{
    chord = Clamp(chord, 0, kChordShapes - 1);
    int n = 0;
    for(int i = 0; i < 3; i++)
    {
        int iv = kChordIntervals[chord][i];
        if(iv < 0)
            break;
        int note = root + iv;
        if(note <= 127)
            out[n++] = note;
    }
    return n;
}

int StepNotes(int track, const Step& s, int* out)
{
    int n = 0;
    if(s.note == 0)
        return 0;
    if(track == kDrums)
    {
        for(int lane = 0; lane < kLanes; lane++)
            if(s.note & (1 << lane))
                out[n++] = kKitFirstNote + lane;
        return n;
    }
    out[n++] = s.note;
    if(track != kDrums) // a chord's, or the notes of a bass or lead step to arpeggiate
        for(uint8_t m : s.more)
            if(m)
                out[n++] = m;
    return n;
}

int NoteVel(int track, const Step& s, int i)
{
    if(track == kDrums) // i counts the lanes that hit: find the lane
    {
        for(int lane = 0, k = 0; lane < kLanes; lane++)
            if(s.note & (1 << lane) && k++ == i)
                return s.vels[lane] ? s.vels[lane] : s.vel;
        return s.vel;
    }
    if(track != kDrums && i >= 0 && i < kChordMax)
    {
        // StepNotes skips an empty `more`: map its i back to the slot
        int slot = 0, k = 0;
        for(int x : {(int)s.note, (int)s.more[0], (int)s.more[1]})
        {
            if(x && k++ == i)
                return s.vels[slot] ? s.vels[slot] : s.vel;
            slot++;
        }
    }
    return s.vel;
}

int NoteGate(int track, const Step& s, int i)
{
    if(track == kDrums)
    {
        for(int lane = 0, k = 0; lane < kLanes; lane++)
            if(s.note & (1 << lane) && k++ == i)
                return s.gates[lane] ? s.gates[lane] : s.gate;
        return s.gate;
    }
    if(track != kDrums && i >= 0 && i < kChordMax)
    {
        int slot = 0, k = 0;
        for(int x : {(int)s.note, (int)s.more[0], (int)s.more[1]})
        {
            if(x && k++ == i)
                return s.gates[slot] ? s.gates[slot] : s.gate;
            slot++;
        }
    }
    return s.gate;
}

namespace
{
// The gate encoder's click, going up from g and going down from it
int GateUp(int g)
{
    return g < kGateUnits ? 1 : g < 4 * kGateUnits ? kGateUnits / 2 : g < 32 * kGateUnits ? kGateUnits : 4 * kGateUnits;
}
int GateDown(int g)
{
    return g <= kGateUnits ? 1 : g <= 4 * kGateUnits ? kGateUnits / 2 : g <= 32 * kGateUnits ? kGateUnits : 4 * kGateUnits;
}
} // namespace

int GateNext(int gate, int dir)
{
    int g = Clamp(gate, 1, kGateMax);
    for(; dir > 0; dir--)
    {
        int c = GateUp(g);
        g     = (g / c + 1) * c;
    }
    for(; dir < 0; dir++)
    {
        int c = GateDown(g);
        g     = (g - 1) / c * c;
    }
    return Clamp(g, 1, kGateMax);
}

void GateName(int gate, char* buf, int n)
{
    constexpr int kBeat = 4 * kGateUnits, kBar = 4 * kBeat;
    int           g     = Clamp(gate, 1, kGateMax);
    if(g < kGateUnits)
        snprintf(buf, n, "%d/8", g);
    else if(g % kBar == 0)
        snprintf(buf, n, "%d bar%s", g / kBar, g == kBar ? "" : "s");
    else if(g % kBeat == 0)
        snprintf(buf, n, "%d beat%s", g / kBeat, g == kBeat ? "" : "s");
    else if(g % kGateUnits == 0)
        snprintf(buf, n, "%d step%s", g / kGateUnits, g == kGateUnits ? "" : "s");
    else if(g % (kGateUnits / 2) == 0)
        snprintf(buf, n, "%d.5 steps", g / kGateUnits);
    else // in eighths past a step: not something the encoder lands on
        snprintf(buf, n, "%d %d/8 steps", g / kGateUnits, g % kGateUnits);
}

const char* ArpModeName(int mode)
{
    static const char* const kNames[kArpModes] = {"off", "up", "down", "up-down", "down-up", "random", "order"};
    return mode >= 0 && mode < kArpModes ? kNames[mode] : "?";
}

const char* ArpRateName(int rate)
{
    static const char* const kNames[kArpRates] = {"1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4T", "1/4"};
    return rate >= 0 && rate < kArpRates ? kNames[rate] : "?";
}

int ArpPulses(int rate)
{
    static const uint8_t kPulses[kArpRates] = {3, 4, 6, 8, 12, 16, 24};
    return kPulses[Clamp(rate, 0, kArpRates - 1)];
}

const char* MeterName(int meter)
{
    static const char* const kNames[kMeters] = {"4/4", "3/4", "2/4", "6/8", "5/8", "7/8"};
    return meter >= 0 && meter < kMeters ? kNames[meter] : "?";
}

int MeterBar(int meter)
{
    static const uint8_t kBars[kMeters] = {16, 12, 8, 12, 10, 14};
    return meter >= 0 && meter < kMeters ? kBars[meter] : kBarSteps;
}

int MeterBeat(int meter)
{
    static const uint8_t kBeats[kMeters] = {4, 4, 4, 6, 2, 2};
    return meter >= 0 && meter < kMeters ? kBeats[meter] : 4;
}

void Sequencer::Init(Output* out, Pattern (*patterns)[kPatterns])
{
    out_ = out;
    if(patterns)
        pat_ = patterns;
    else if(!pat_)
        pat_ = new Pattern[kTracks][kPatterns];
    for(int t = 0; t < kTracks; t++)
        for(int k = 0; k < kPatterns; k++)
            pat_[t][k] = Pattern();
    for(int t = 0; t < kTracks; t++)
    {
        rev_[t]  = 0;
        cur_[t]  = 0;
        next_[t] = -1;
        mute_[t] = false;
        skip_[t] = -1;
        skip_lanes_[t] = 0;
        from_[t] = 0;
    }
    pos_ = next_clock_ = origin_ = 0.0;
    step_     = 0;
    playing_  = false;
    n_offs_   = 0;
    req_      = kReqNone;
    bpm       = 120.f;
    swing     = 0.f;
    chord     = kMajor;
    bar       = kBarSteps;
    for(auto& a : arp)
        a = Arp();
    for(auto& a : arps_)
        a = ArpState();
}

// ---- editing -------------------------------------------------------------------

void Sequencer::SetStep(int track, int pattern, int step, const Step& s)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns || step < 0
       || step >= kSteps)
        return;
    Step& d = pat_[track][pattern].s[step];
    d.vel   = (uint8_t)Clamp(s.vel, 1, 127);
    d.gate  = (uint16_t)Clamp(s.gate, 1, kGateMax);
    d.flags = s.flags & (kAccent | kTie);
    d.note  = track == kDrums ? s.note : (uint8_t)Clamp(s.note, 0, 127);
    for(int i = 0; i < kChordMax - 1; i++)
        d.more[i] = track != kDrums && d.note ? (uint8_t)Clamp(s.more[i], 0, 127) : 0;
    for(int i = 0; i < kLanes; i++)
    {
        bool own   = (track == kDrums || i < kChordMax) && d.note;
        d.vels[i]  = own ? (uint8_t)Clamp(s.vels[i], 0, 127) : 0;
        d.gates[i] = own ? (uint16_t)Clamp(s.gates[i], 0, kGateMax) : 0;
    }
    Touch(track);
}

void Sequencer::SetLength(int track, int pattern, int len)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns)
        return;
    pat_[track][pattern].len = (uint8_t)Clamp(len, 1, kSteps);
    Touch(track);
}

void Sequencer::Clear(int track, int pattern)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns)
        return;
    for(auto& s : pat_[track][pattern].s)
        s.note = 0;
    Touch(track);
}

void Sequencer::Copy(int track, int from, int to)
{
    if(track < 0 || track >= kTracks || from < 0 || from >= kPatterns || to < 0
       || to >= kPatterns || from == to)
        return;
    pat_[track][to] = pat_[track][from];
    Touch(track);
}

int Sequencer::Toggle(int track, int pattern, int step, int value)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns || step < 0
       || step >= kSteps)
        return -1;
    Step s      = pat_[track][pattern].s[step];
    bool empty  = s.note == 0;
    int  result = 1;
    if(track == kDrums)
    {
        if(value < 0 || value >= kLanes)
            return -1;
        result = s.note & (1 << value) ? 0 : 1;
        s.note ^= (uint8_t)(1 << value);
        s.vels[value]  = 0; // a new lane starts at the step's velocity and gate
        s.gates[value] = 0;
    }
    else if(!Poly(track)) // a mono track: the step is the one note
    {
        result = s.note == value ? 0 : 1;
        s.note = result ? (uint8_t)Clamp(value, 1, 127) : 0;
        s.more[0] = s.more[1] = 0;
        for(int i = 1; i < kChordMax; i++)
            s.vels[i] = 0, s.gates[i] = 0;
    }
    else
    {
        int notes[kChordMax], vels[kChordMax], gates[kChordMax], n = 0, at = -1, slot = 0;
        for(int x : {(int)s.note, (int)s.more[0], (int)s.more[1]})
        {
            if(x)
            {
                if(x == value)
                    at = n;
                vels[n]    = s.vels[slot];
                gates[n]   = s.gates[slot];
                notes[n++] = x;
            }
            slot++;
        }
        if(at >= 0) // there: take it out, its velocity and gate with it
        {
            for(int i = at; i < n - 1; i++)
                notes[i] = notes[i + 1], vels[i] = vels[i + 1], gates[i] = gates[i + 1];
            n--, result = 0;
        }
        else if(n == kChordMax)
            return -1;
        else
            vels[n] = 0, gates[n] = 0, notes[n++] = Clamp(value, 1, 127);
        s.note    = n > 0 ? (uint8_t)notes[0] : 0;
        s.more[0] = n > 1 ? (uint8_t)notes[1] : 0;
        s.more[1] = n > 2 ? (uint8_t)notes[2] : 0;
        for(int i = 0; i < kChordMax; i++)
        {
            s.vels[i]  = i < n ? (uint8_t)vels[i] : 0;
            s.gates[i] = i < n ? (uint16_t)gates[i] : 0;
        }
    }
    if(empty && s.note) // a new step: the defaults, not whatever was left there
    {
        s.vel = 100, s.gate = kGateDefault, s.flags = 0;
        for(auto& v : s.vels)
            v = 0;
        for(auto& g : s.gates)
            g = 0;
    }
    SetStep(track, pattern, step, s);
    return result;
}

bool Sequencer::SetNoteVel(int track, int pattern, int step, int value, int velocity)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns || step < 0
       || step >= kSteps)
        return false;
    Step s   = pat_[track][pattern].s[step];
    velocity = Clamp(velocity, 1, 127);
    if(track == kDrums)
    {
        if(value < 0 || value >= kLanes || !(s.note & (1 << value)))
            return false;
        s.vels[value] = (uint8_t)velocity;
    }
    else
    {
        int slot = s.note == 0 || value == 0 ? -1 : s.note == value ? 0 : s.more[0] == value ? 1 : s.more[1] == value ? 2 : -1;
        if(slot < 0)
            return false;
        if(slot == 0 && track != kChords) // a mono track's first note is the step's
            s.vel = (uint8_t)velocity;
        else
            s.vels[slot] = (uint8_t)velocity;
    }
    SetStep(track, pattern, step, s);
    return true;
}

bool Sequencer::SetNoteGate(int track, int pattern, int step, int value, int gate)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns || step < 0
       || step >= kSteps)
        return false;
    Step s = pat_[track][pattern].s[step];
    gate   = Clamp(gate, 1, kGateMax);
    if(track == kDrums)
    {
        if(value < 0 || value >= kLanes || !(s.note & (1 << value)))
            return false;
        s.gates[value] = (uint16_t)gate;
    }
    else
    {
        int slot = s.note == 0 || value == 0 ? -1 : s.note == value ? 0 : s.more[0] == value ? 1 : s.more[1] == value ? 2 : -1;
        if(slot < 0)
            return false;
        if(slot == 0 && track != kChords)
            s.gate = (uint16_t)gate;
        else
            s.gates[slot] = (uint16_t)gate;
    }
    SetStep(track, pattern, step, s);
    return true;
}

namespace
{
// One note of a step, lifted out of it: what it plays with
struct Held
{
    int vel, gate;
};

// The slot (drum lane, or chord slot 0..2) of `value` in s, or -1
int SlotOf(int track, const Step& s, int value)
{
    if(s.note == 0)
        return -1;
    if(track == kDrums)
        return value >= 0 && value < kLanes && (s.note & (1 << value)) ? value : -1;
    return value == 0 ? -1 : s.note == value ? 0 : s.more[0] == value ? 1 : s.more[1] == value ? 2 : -1;
}

// Take `value` out of a drum or chord step (it's there): its own velocity and gate
Held Take(int track, Step& s, int value)
{
    int  k = SlotOf(track, s, value);
    Held h = {s.vels[k] ? s.vels[k] : s.vel, s.gates[k] ? s.gates[k] : s.gate};
    if(track == kDrums)
    {
        s.note &= (uint8_t)~(1 << k);
        s.vels[k] = 0, s.gates[k] = 0;
        return h;
    }
    // a chord: the notes after it move down a slot
    uint8_t* notes[kChordMax] = {&s.note, &s.more[0], &s.more[1]};
    for(int i = k; i < kChordMax - 1; i++)
    {
        *notes[i]    = *notes[i + 1];
        s.vels[i]    = s.vels[i + 1];
        s.gates[i]   = s.gates[i + 1];
    }
    *notes[kChordMax - 1] = 0, s.vels[kChordMax - 1] = 0, s.gates[kChordMax - 1] = 0;
    if(s.note == 0) // its last
        s.more[0] = s.more[1] = 0;
    return h;
}

// Put `value` into a drum or chord step (it's not there, and there's room)
void Put(int track, Step& s, int value, Held h)
{
    if(s.note == 0) // a new step: the note's own as the step's
    {
        s.vel = (uint8_t)h.vel, s.gate = (uint16_t)h.gate, s.flags = 0;
        s.more[0] = s.more[1] = 0;
        for(auto& v : s.vels)
            v = 0;
        for(auto& g : s.gates)
            g = 0;
    }
    int k;
    if(track == kDrums)
    {
        k = value;
        s.note |= (uint8_t)(1 << k);
    }
    else
    {
        k = s.note == 0 ? 0 : s.more[0] == 0 ? 1 : 2;
        (k == 0 ? s.note : s.more[k - 1]) = (uint8_t)value;
    }
    s.vels[k]  = h.vel == s.vel ? 0 : (uint8_t)h.vel;
    s.gates[k] = h.gate == s.gate ? 0 : (uint16_t)h.gate;
}

int Count(int track, const Step& s)
{
    int out[kLanes];
    return StepNotes(track, s, out);
}
} // namespace

bool Sequencer::NoteAt(int track, int pattern, int step, int value, int* velocity, int* gate) const
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns || step < 0
       || step >= kSteps)
        return false;
    const Step& s = pat_[track][pattern].s[step];
    int         k = SlotOf(track, s, value);
    if(k < 0)
        return false;
    bool own = track == kDrums || track == kChords || k > 0; // a mono track's first note is the step's
    if(velocity)
        *velocity = own && s.vels[k] ? s.vels[k] : s.vel;
    if(gate)
        *gate = own && s.gates[k] ? s.gates[k] : s.gate;
    return true;
}

bool Sequencer::Nudge(int track, int pattern, int step, int value, int dstep, int dvalue, int* to_step,
                      int* to_value)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns || step < 0
       || step >= kSteps)
        return false;
    Pattern& p   = pat_[track][pattern];
    int      len = p.len;
    if(step >= len || SlotOf(track, p.s[step], value) < 0)
        return false;
    int bs = ((step + dstep) % len + len) % len;
    int bv = value + dvalue;
    if(track == kDrums ? (bv < 0 || bv >= kLanes) : (bv < 1 || bv > 127))
        return false;
    if(bs == step && bv == value)
        return false;

    if(track != kDrums && !Poly(track)) // a mono track: the step is the note
    {
        Step a = p.s[step];
        a.note = (uint8_t)bv;
        if(bs == step)
            SetStep(track, pattern, step, a);
        else
        {
            Step b = p.s[bs];
            SetStep(track, pattern, bs, a);
            SetStep(track, pattern, step, b);
        }
    }
    else if(bs == step) // up or down within the step
    {
        Step a = p.s[step];
        Held h = Take(track, a, value);
        if(SlotOf(track, a, bv) >= 0) // that note's there: they swap
        {
            Held h2 = Take(track, a, bv);
            Put(track, a, value, h2);
        }
        Put(track, a, bv, h);
        SetStep(track, pattern, step, a);
    }
    else
    {
        Step a = p.s[step], b = p.s[bs];
        bool swap = SlotOf(track, b, bv) >= 0;
        if(!swap && track != kDrums && Count(track, b) >= kChordMax)
            return false;
        Held h = Take(track, a, value);
        if(swap)
            Put(track, a, value, Take(track, b, bv));
        Put(track, b, bv, h);
        SetStep(track, pattern, step, a);
        SetStep(track, pattern, bs, b);
    }
    if(to_step)
        *to_step = bs;
    if(to_value)
        *to_value = bv;
    return true;
}

int Sequencer::MoveStep(int track, int pattern, int step, int dir)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns || step < 0
       || step >= kSteps)
        return step;
    Pattern& p   = pat_[track][pattern];
    int      len = p.len;
    if(step >= len || dir == 0)
        return step;
    int  to = ((step + dir) % len + len) % len;
    Step a = p.s[step], b = p.s[to];
    p.s[step] = b;
    p.s[to]   = a;
    Touch(track);
    return to;
}

void Sequencer::SetChord(int pattern, int step, int root)
{
    if(pattern < 0 || pattern >= kPatterns || step < 0 || step >= kSteps)
        return;
    Step s = pat_[kChords][pattern].s[step];
    int  notes[kChordMax] = {};
    int  n = ChordNotes(chord, root, notes);
    if(s.note == 0)
        s.vel = 100, s.gate = kGateDefault, s.flags = 0;
    for(auto& v : s.vels)
        v = 0; // every note at the step's velocity and gate
    for(auto& g : s.gates)
        g = 0;
    s.note    = n > 0 ? (uint8_t)notes[0] : 0;
    s.more[0] = n > 1 ? (uint8_t)notes[1] : 0;
    s.more[1] = n > 2 ? (uint8_t)notes[2] : 0;
    SetStep(kChords, pattern, step, s);
}

void Sequencer::Shift(int track, int pattern, int dir)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns || dir == 0)
        return;
    Pattern& p   = pat_[track][pattern];
    int      len = p.len;
    if(dir > 0)
    {
        Step last = p.s[len - 1];
        for(int i = len - 1; i > 0; i--)
            p.s[i] = p.s[i - 1];
        p.s[0] = last;
    }
    else
    {
        Step first = p.s[0];
        for(int i = 0; i < len - 1; i++)
            p.s[i] = p.s[i + 1];
        p.s[len - 1] = first;
    }
    Touch(track);
}

void Sequencer::Load(int track, int pattern, const Pattern& p)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns)
        return;
    pat_[track][pattern]     = p;
    pat_[track][pattern].len = (uint8_t)Clamp(p.len, 1, kSteps);
    Touch(track);
}

// ---- transport -------------------------------------------------------------------

void Sequencer::Play(bool at_next_pulse)
{
    req_ = at_next_pulse ? kReqPlayAtPulse : kReqPlay;
}

void Sequencer::Stop()
{
    req_ = kReqStop;
}

void Sequencer::TakeRequest()
{
    uint8_t r = req_;
    if(r == kReqNone)
        return;
    req_ = kReqNone;
    for(auto& a : arps_)
        a.on = false;
    if(r == kReqStop)
    {
        if(!playing_)
            return;
        playing_ = false;
        ReleaseAll();
        for(int t = 0; t < kTracks; t++)
            if(next_[t] >= 0)
                cur_[t] = next_[t], next_[t] = -1;
        if(out_)
            out_->Stop();
        return;
    }
    ReleaseAll();
    playing_ = true;
    step_    = 0;
    for(auto& k : skip_)
        k = -1;
    for(auto& f : from_)
        f = 0;
    if(r == kReqPlayAtPulse)
        origin_ = next_clock_;
    else
    {
        origin_     = pos_;
        next_clock_ = pos_; // the clock restarts on the downbeat
    }
    if(out_)
        out_->Start();
}

void Sequencer::Select(int track, int pattern)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns)
        return;
    if(!playing_)
    {
        cur_[track]  = (int8_t)pattern;
        next_[track] = -1;
    }
    else
        next_[track] = pattern == cur_[track] ? -1 : (int8_t)pattern;
}

int Sequencer::TrackStep(int track) const
{
    if(step_ == 0)
        return -1;
    return (int)((step_ - 1 - from_[track]) % pat_[track][cur_[track]].len);
}

// ---- time --------------------------------------------------------------------------

double Sequencer::StepTime(int32_t k) const
{
    double t = origin_ + (double)k * kPulsesPerStep;
    if(k & 1)
        t += (swing < 0.f ? 0.f : swing > 0.75f ? 0.75f : swing) * kPulsesPerStep;
    return t;
}

void Sequencer::Advance(double beats)
{
    TakeRequest();
    Run(pos_ + beats * 24.0);
}

void Sequencer::ExternalPulse()
{
    TakeRequest();
    Run(next_clock_); // everything up to and including the pulse
}

void Sequencer::Run(double until)
{
    for(;;)
    {
        double t_off = kNever;
        int    first = -1;
        for(int i = 0; i < n_offs_; i++)
            if(offs_[i].at < t_off)
                t_off = offs_[i].at, first = i;
        double t_step = playing_ ? StepTime(step_) : kNever;
        double t_arp  = kNever;
        int    arp_at = -1;
        if(playing_)
            for(int k = 0; k < kTracks; k++)
                if(arps_[k].on && arps_[k].next < t_arp)
                    t_arp = arps_[k].next, arp_at = k;
        double t      = t_off;
        if(next_clock_ < t)
            t = next_clock_;
        if(t_step < t)
            t = t_step;
        if(t_arp < t)
            t = t_arp;
        if(t > until)
            break;
        pos_ = t;
        if(t == t_off) // offs first, so a step that plays the same note again restarts it
        {
            Off o = offs_[first];
            offs_[first] = offs_[--n_offs_];
            if(out_)
                out_->NoteOff(o.track, o.note);
        }
        else if(t == next_clock_) // then the clock, as MIDI has it
        {
            next_clock_ += 1.0;
            if(out_)
                out_->Clock();
        }
        else if(t == t_step) // a step before an arp's note at the same time: it may start one
            FireStep();
        else
            ArpTick(arp_at);
    }
    pos_ = until;
}

void Sequencer::FireStep()
{
    int32_t k = step_++;
    int b = bar < 1 ? 1 : bar > kSteps ? kSteps : bar;
    if(k % b == 0) // the bar: queued patterns start, from their first step
        for(int t = 0; t < kTracks; t++)
            if(next_[t] >= 0)
                cur_[t] = next_[t], next_[t] = -1, from_[t] = k;
    if(out_)
        out_->StepStarted((uint32_t)k);

    double t0   = StepTime(k);
    double next = StepTime(k + 1);
    for(int t = 0; t < kTracks; t++)
    {
        const Pattern& p   = pat_[t][cur_[t]];
        int            idx = (int)((k - from_[t]) % p.len);
        Step s = p.s[idx];
        if(skip_[t] == idx)
        {
            skip_[t] = -1; // recorded just now, and already heard as it was played
            if(t != kDrums)
                continue;
            s.note &= (uint8_t)~skip_lanes_[t]; // the other lanes still play
        }
        if(mute_[t])
            continue;
        if(s.note == 0)
            continue;
        int    acc = s.flags & kAccent ? 27 : 0;
        bool tie = (s.flags & kTie) && t != kDrums;
        // A note's end: its gate, or with a tie just into the next step's note
        auto end = [&](int gate) {
            double at = t0 + (double)gate * kPulsesPerStep / kGateUnits;
            return tie && at < next + 0.25 ? next + 0.25 : at;
        };
        if(t != kDrums && arp[t].mode != kArpOff)
        {
            int notes[kLanes];
            int g = 0, n = StepNotes(t, s, notes);
            for(int i = 0; i < n; i++)
                g = NoteGate(t, s, i) > g ? NoteGate(t, s, i) : g;
            StartArp(t, s, k, t0, end(g), tie, acc);
        }
        else if(t == kDrums)
        {
            for(int lane = 0; lane < kLanes; lane++)
                if(s.note & (1 << lane))
                    NoteOn(t, kKitFirstNote + lane, Clamp((s.vels[lane] ? s.vels[lane] : s.vel) + acc, 1, 127),
                           end(s.gates[lane] ? s.gates[lane] : s.gate), false);
        }
        else if(t == kChords)
        {
            int notes[kChordMax + 5];
            int n = StepNotes(t, s, notes);
            for(int i = 0; i < n; i++)
                NoteOn(t, notes[i], Clamp(NoteVel(t, s, i) + acc, 1, 127), end(NoteGate(t, s, i)), tie);
        }
        else
            NoteOn(t, s.note, Clamp(s.vel + acc, 1, 127), end(s.gate), tie);
    }
}

double Sequencer::Swung(double p) const
{
    // Swing delays every second step: within a pair of steps, the first's
    // time stretches and the second's shrinks, so a time between two steps
    // keeps its place between them
    double sw   = (swing < 0.f ? 0.f : swing > 0.75f ? 0.75f : swing) * kPulsesPerStep;
    double pair = 2.0 * kPulsesPerStep;
    double k    = (double)(int64_t)(p / pair);
    double r    = p - k * pair;
    double t    = r < kPulsesPerStep ? r * (kPulsesPerStep + sw) / kPulsesPerStep
                                     : kPulsesPerStep + sw + (r - kPulsesPerStep) * (kPulsesPerStep - sw) / kPulsesPerStep;
    return origin_ + k * pair + t;
}

void Sequencer::StartArp(int track, const Step& s, int32_t k, double t0, double end, bool tie, int accent)
{
    ArpState& a = arps_[track];
    // A tie into this step carries the arpeggio on, in its place (if it was
    // still going, or ended just as this step began); otherwise the step
    // starts it again from its first note
    bool carry = a.on && a.tie && t0 <= a.end + 0.5;
    int  notes[kLanes];
    int  n = StepNotes(track, s, notes);
    if(n > kChordMax)
        n = kChordMax;
    a.n = (int8_t)n;
    for(int i = 0; i < n; i++)
    {
        a.notes[i] = (uint8_t)notes[i];
        a.vels[i]  = (uint8_t)NoteVel(track, s, i);
    }
    a.on  = n > 0;
    a.tie = tie;
    a.end = end;
    if(!carry)
    {
        a.count  = 0;
        a.grid   = (double)k * kPulsesPerStep;
        a.next   = t0;
        a.accent = (uint8_t)accent;
    }
}

void Sequencer::ArpTick(int track)
{
    ArpState& a   = arps_[track];
    double    now = a.next;
    const Arp set = arp[track];
    int       rp  = ArpPulses(set.rate);
    a.grid += rp;
    a.next = Swung(a.grid);
    if(now >= a.end || a.n <= 0 || set.mode == kArpOff)
    {
        a.on = false;
        return;
    }
    // The notes it walks: the step's, then an octave up, and so on. Sorted low
    // to high, except in order mode
    int idx[kChordMax];
    for(int i = 0; i < a.n; i++)
        idx[i] = i;
    if(set.mode != kArpOrder)
        for(int i = 1; i < a.n; i++)
            for(int j = i; j > 0 && a.notes[idx[j]] < a.notes[idx[j - 1]]; j--)
            {
                int x = idx[j];
                idx[j] = idx[j - 1], idx[j - 1] = x;
            }
    int oct = Clamp(set.octaves, 1, kArpOctavesMax);
    int len = a.n * oct;
    int c   = (int)(a.count % 0x40000000);
    int j;
    switch(set.mode)
    {
        case kArpDown: j = len - 1 - c % len; break;
        case kArpUpDown:
        case kArpDownUp:
        {
            int period = len > 1 ? 2 * len - 2 : 1;
            int x      = c % period;
            j          = x < len ? x : period - x;
            if(set.mode == kArpDownUp)
                j = len - 1 - j;
            break;
        }
        case kArpRandom:
            rand_ = rand_ * 1664525u + 1013904223u;
            j     = (int)((rand_ >> 16) % (uint32_t)len);
            break;
        default: j = c % len; break; // up, and order
    }
    a.count++;
    int i    = idx[j % a.n];
    int note = a.notes[i] + 12 * (j / a.n);
    while(note > 127)
        note -= 12;
    int vel  = Clamp(a.vels[i] + a.accent, 1, 127);
    a.accent = 0;
    if(mute_[track])
        return;
    bool   legato = set.gate > 100;
    double off    = legato ? a.next + 0.25 : now + rp * Clamp(set.gate, 5, 100) / 100.0;
    if(off > a.end)
        off = a.end > now ? a.end : now + 0.25;
    NoteOn(track, note, vel, off, legato && a.next < a.end);
}

void Sequencer::NoteOn(int track, int note, int vel, double off_at, bool tie)
{
    for(int i = 0; i < n_offs_; i++)
    {
        Off& o = offs_[i];
        if(o.track != track || o.note != note)
            continue;
        if(o.tie)
        {
            // Tied into the same note: it keeps sounding, now until this step's end
            o.at  = off_at;
            o.tie = tie;
            return;
        }
        if(out_)
            out_->NoteOff(track, note); // still sounding from before: restart it
        offs_[i] = offs_[--n_offs_];
        break;
    }
    if(n_offs_ == kOffs) // full, which four tracks shouldn't manage: end the oldest
    {
        int first = 0;
        for(int i = 1; i < n_offs_; i++)
            if(offs_[i].at < offs_[first].at)
                first = i;
        if(out_)
            out_->NoteOff(offs_[first].track, offs_[first].note);
        offs_[first] = offs_[--n_offs_];
    }
    offs_[n_offs_++] = {off_at, (int8_t)track, (uint8_t)note, tie};
    if(out_)
        out_->NoteOn(track, note, vel);
}

void Sequencer::ReleaseAll()
{
    for(int i = 0; i < n_offs_; i++)
        if(out_)
            out_->NoteOff(offs_[i].track, offs_[i].note);
    n_offs_ = 0;
}

// ---- recording -----------------------------------------------------------------

int Sequencer::Record(int track, int note, int velocity)
{
    if(!playing_ || step_ == 0 || track < 0 || track >= kTracks)
        return -1;
    int32_t last = step_ - 1;
    bool    late = pos_ - StepTime(last) > StepTime(step_) - pos_;
    int32_t k    = late ? step_ : last;
    int     pat  = cur_[track];
    Pattern& p   = pat_[track][pat];
    int      idx = (int)((k - from_[track]) % p.len);
    Step     s   = p.s[idx];
    if(track == kDrums)
    {
        int lane = note - kKitFirstNote;
        if(lane < 0 || lane >= kLanes)
            return -1;
        if(s.note == 0)
            s.vel = (uint8_t)Clamp(velocity, 1, 127);
        s.note |= (uint8_t)(1 << lane);
        s.vels[lane] = (uint8_t)Clamp(velocity, 1, 127);
        if(late)
            skip_lanes_[track] = (uint8_t)((skip_[track] == idx ? skip_lanes_[track] : 0) | (1 << lane));
    }
    else if(Poly(track))
    {
        uint8_t v = (uint8_t)Clamp(velocity, 1, 127);
        if(s.note == 0)
        {
            s.gate = kGateDefault, s.flags = 0, s.note = (uint8_t)note, s.more[0] = s.more[1] = 0, s.vel = v;
            for(auto& x : s.vels)
                x = 0;
            for(auto& g : s.gates)
                g = 0;
        }
        else if(s.note != note && s.more[0] != note && s.more[1] != note)
        {
            if(!s.more[0])
                s.more[0] = (uint8_t)note, s.vels[1] = v, s.gates[1] = 0;
            else if(!s.more[1])
                s.more[1] = (uint8_t)note, s.vels[2] = v, s.gates[2] = 0;
            // three already: the key is heard but not kept
        }
    }
    else
    {
        if(s.note == 0)
            s.gate = kGateDefault, s.flags = 0;
        s.note = (uint8_t)note;
        s.vel  = (uint8_t)Clamp(velocity, 1, 127);
    }
    SetStep(track, pat, idx, s);
    if(late)
        skip_[track] = (int8_t)idx;
    return idx;
}
} // namespace seq
