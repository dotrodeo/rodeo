// The sequencer. See seq.h.
#include "seq.h"

#include <initializer_list>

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
    if(track == kChords)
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
    if(track == kChords && i >= 0 && i < kChordMax)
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

void Sequencer::Init(Output* out)
{
    out_ = out;
    for(auto& track : pat_)
        for(auto& p : track)
            p = Pattern();
    for(int t = 0; t < kTracks; t++)
    {
        rev_[t]  = 0;
        cur_[t]  = 0;
        next_[t] = -1;
        mute_[t] = false;
        skip_[t] = -1;
        skip_lanes_[t] = 0;
    }
    pos_ = next_clock_ = origin_ = 0.0;
    step_     = 0;
    playing_  = false;
    n_offs_   = 0;
    req_      = kReqNone;
    bpm       = 120.f;
    swing     = 0.f;
    chord     = kMajor;
}

// ---- editing -------------------------------------------------------------------

void Sequencer::SetStep(int track, int pattern, int step, const Step& s)
{
    if(track < 0 || track >= kTracks || pattern < 0 || pattern >= kPatterns || step < 0
       || step >= kSteps)
        return;
    Step& d = pat_[track][pattern].s[step];
    d.vel   = (uint8_t)Clamp(s.vel, 1, 127);
    d.gate  = (uint8_t)Clamp(s.gate, 1, kGateMax);
    d.flags = s.flags & (kAccent | kTie);
    d.note  = track == kDrums ? s.note : (uint8_t)Clamp(s.note, 0, 127);
    for(int i = 0; i < kChordMax - 1; i++)
        d.more[i] = track == kChords && d.note ? (uint8_t)Clamp(s.more[i], 0, 127) : 0;
    for(int i = 0; i < kLanes; i++)
        d.vels[i] = (track == kDrums || (track == kChords && i < kChordMax)) && d.note
                        ? (uint8_t)Clamp(s.vels[i], 0, 127)
                        : 0;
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
        s.vels[value] = 0; // a new lane starts at the step's velocity
    }
    else if(track != kChords)
    {
        result = s.note == value ? 0 : 1;
        s.note = result ? (uint8_t)Clamp(value, 1, 127) : 0;
    }
    else
    {
        int notes[kChordMax], vels[kChordMax], n = 0, at = -1, slot = 0;
        for(int x : {(int)s.note, (int)s.more[0], (int)s.more[1]})
        {
            if(x)
            {
                if(x == value)
                    at = n;
                vels[n]    = s.vels[slot];
                notes[n++] = x;
            }
            slot++;
        }
        if(at >= 0) // there: take it out, its velocity with it
        {
            for(int i = at; i < n - 1; i++)
                notes[i] = notes[i + 1], vels[i] = vels[i + 1];
            n--, result = 0;
        }
        else if(n == kChordMax)
            return -1;
        else
            vels[n] = 0, notes[n++] = Clamp(value, 1, 127);
        s.note    = n > 0 ? (uint8_t)notes[0] : 0;
        s.more[0] = n > 1 ? (uint8_t)notes[1] : 0;
        s.more[1] = n > 2 ? (uint8_t)notes[2] : 0;
        for(int i = 0; i < kChordMax; i++)
            s.vels[i] = i < n ? (uint8_t)vels[i] : 0;
    }
    if(empty && s.note) // a new step: the defaults, not whatever was left there
    {
        s.vel = 100, s.gate = 4, s.flags = 0;
        for(auto& v : s.vels)
            v = 0;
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
    else if(track == kChords)
    {
        int slot = s.note == value ? 0 : s.more[0] == value ? 1 : s.more[1] == value ? 2 : -1;
        if(slot < 0 || value == 0)
            return false;
        s.vels[slot] = (uint8_t)velocity;
    }
    else
    {
        if(s.note == 0 || s.note != value)
            return false;
        s.vel = (uint8_t)velocity;
    }
    SetStep(track, pattern, step, s);
    return true;
}

void Sequencer::SetChord(int pattern, int step, int root)
{
    if(pattern < 0 || pattern >= kPatterns || step < 0 || step >= kSteps)
        return;
    Step s = pat_[kChords][pattern].s[step];
    int  notes[kChordMax] = {};
    int  n = ChordNotes(chord, root, notes);
    if(s.note == 0)
        s.vel = 100, s.gate = 4, s.flags = 0;
    for(auto& v : s.vels)
        v = 0; // every note at the step's velocity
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
    return (int)((step_ - 1) % pat_[track][cur_[track]].len);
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
        double t      = t_off;
        if(next_clock_ < t)
            t = next_clock_;
        if(t_step < t)
            t = t_step;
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
        else
            FireStep();
    }
    pos_ = until;
}

void Sequencer::FireStep()
{
    int32_t k = step_++;
    if(k % kSteps == 0) // the bar: queued patterns start
        for(int t = 0; t < kTracks; t++)
            if(next_[t] >= 0)
                cur_[t] = next_[t], next_[t] = -1;
    if(out_)
        out_->StepStarted((uint32_t)k);

    double t0   = StepTime(k);
    double next = StepTime(k + 1);
    for(int t = 0; t < kTracks; t++)
    {
        const Pattern& p   = pat_[t][cur_[t]];
        int            idx = (int)(k % p.len);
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
        int    vel = Clamp(s.vel + acc, 1, 127);
        double len = (double)s.gate * kPulsesPerStep / kGateUnits;
        bool   tie = (s.flags & kTie) && t != kDrums;
        double off = tie ? next + 0.25 : t0 + len; // a tie overlaps the next step's note
        if(tie && t0 + len > off)
            off = t0 + len;
        if(t == kDrums)
        {
            for(int lane = 0; lane < kLanes; lane++)
                if(s.note & (1 << lane))
                    NoteOn(t, kKitFirstNote + lane, Clamp((s.vels[lane] ? s.vels[lane] : s.vel) + acc, 1, 127),
                           t0 + len, false);
        }
        else if(t == kChords)
        {
            int notes[kChordMax + 5];
            int n = StepNotes(t, s, notes);
            for(int i = 0; i < n; i++)
                NoteOn(t, notes[i], Clamp(NoteVel(t, s, i) + acc, 1, 127), off, tie);
        }
        else
            NoteOn(t, s.note, vel, off, tie);
    }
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
    int      idx = (int)(k % p.len);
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
    else if(track == kChords)
    {
        uint8_t v = (uint8_t)Clamp(velocity, 1, 127);
        if(s.note == 0)
        {
            s.gate = 4, s.flags = 0, s.note = (uint8_t)note, s.more[0] = s.more[1] = 0, s.vel = v;
            for(auto& x : s.vels)
                x = 0;
        }
        else if(s.note != note && s.more[0] != note && s.more[1] != note)
        {
            if(!s.more[0])
                s.more[0] = (uint8_t)note, s.vels[1] = v;
            else if(!s.more[1])
                s.more[1] = (uint8_t)note, s.vels[2] = v;
            // three already: the key is heard but not kept
        }
    }
    else
    {
        if(s.note == 0)
            s.gate = 4, s.flags = 0;
        s.note = (uint8_t)note;
        s.vel  = (uint8_t)Clamp(velocity, 1, 127);
    }
    SetStep(track, pat, idx, s);
    if(late)
        skip_[track] = (int8_t)idx;
    return idx;
}
} // namespace seq
