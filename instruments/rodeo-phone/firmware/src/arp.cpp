// The arpeggiator. See arp.h.
#include "arp.h"

namespace arp
{
namespace
{
// The riff: two bars of sixteenths, semitones from the root; kRest is a rest. A
// minor figure that sits under most effects, with room between the notes for
// delays and reverbs to be heard.
constexpr int8_t kRest = -128;
constexpr int    kRiffSteps = 32;
constexpr int8_t kRiffNotes[kRiffSteps] = {
    0,  kRest, 12, 0,  kRest, 0,  10, kRest, 0,  kRest, 7,  0,  3,  kRest, 5,  7,
    0,  kRest, 12, 0,  kRest, 0,  15, 14,    12, kRest, 10, 7,  kRest, 5,  3,  kRest,
};
// Accents on the beat
constexpr int8_t kRiffVelocity[4] = {110, 70, 85, 70};

double StepBeats(Rate r)
{
    return r == kEighth ? 0.5 : r == kSixteenth ? 0.25 : 1.0 / 6.0;
}
} // namespace

const char* PatternName(int pattern)
{
    static const char* const kNames[kPatterns] = {"up", "down", "up-down", "as played", "random", "riff"};
    return pattern >= 0 && pattern < kPatterns ? kNames[pattern] : "?";
}

const char* RateName(int rate)
{
    static const char* const kNames[kRates] = {"1/8", "1/16", "1/16 triplets"};
    return rate >= 0 && rate < kRates ? kNames[rate] : "?";
}

void Arp::Init(NoteOn on, NoteOff off)
{
    on_  = on;
    off_ = off;
}

void Arp::KeyDown(int note, int velocity)
{
    if(note < 0 || note > 127)
        return;
    Remove(held_, n_held_, note); // a key already down moves to the end
    if(n_held_ == 0)
        n_chord_ = 0; // the first key of a new chord: it replaces a latched one
    if(n_held_ == kMax)
        return;
    Key k = {(int8_t)note, (int8_t)(velocity > 127 ? 127 : velocity)};
    held_[n_held_++] = k;
    Remove(chord_, n_chord_, note);
    chord_[n_chord_++] = k;
    last_key_ = note;
    Refresh();
}

void Arp::KeyUp(int note)
{
    Remove(held_, n_held_, note);
    Refresh();
}

void Arp::Remove(Key* keys, int& n, int note)
{
    int k = 0;
    for(int i = 0; i < n; i++)
        if(keys[i].note != note)
            keys[k++] = keys[i];
    n = k;
}

// Without latch the arp plays the keys held; with it, every key of the chord
// since the keys were last all up, so the chord stays when they go up.
void Arp::Refresh()
{
    const Key* from = latch_ ? chord_ : held_;
    n_play_         = latch_ ? n_chord_ : n_held_;
    for(int i = 0; i < n_play_; i++)
        play_[i] = from[i];
}

void Arp::Restart()
{
    started_ = false;
    pos_     = 0.0;
    index_   = 0;
    dir_     = 1;
}

void Arp::Silence()
{
    if(sounding_ >= 0 && off_)
        off_(sounding_);
    sounding_  = -1;
    gate_open_ = false;
}

void Arp::Advance(const Settings& s, double beats)
{
    if(s.latch != latch_)
    {
        latch_ = s.latch;
        Refresh();
    }
    if(!s.on)
    {
        Silence();
        Restart();
        return;
    }
    double len = StepBeats(s.rate);
    if(!started_)
    {
        started_ = true;
        pos_     = 0.0;
        Step(s);
    }
    pos_ += beats;
    for(;;)
    {
        double gate_at = len * (s.gate < 0.05f ? 0.05f : s.gate > 1.f ? 1.f : s.gate);
        if(gate_open_ && pos_ >= gate_at - 1e-9 && gate_at < len)
        {
            if(sounding_ >= 0 && off_)
                off_(sounding_);
            sounding_  = -1;
            gate_open_ = false;
        }
        if(pos_ < len - 1e-9) // MIDI clock's 24 pulses of 1/24 must make a whole beat
            break;
        pos_ -= len;
        Step(s);
    }
}

int Arp::Pick(const Settings& s, int& velocity)
{
    int n = n_play_;
    if(n == 0 || s.pattern == kRiff)
    {
        int root = n ? play_[0].note : last_key_; // the lowest key, or the last played
        for(int i = 1; i < n; i++)
            if(play_[i].note < root)
                root = play_[i].note;
        int i  = index_ % kRiffSteps;
        index_ = (index_ + 1) % kRiffSteps;
        velocity = kRiffVelocity[i % 4];
        if(kRiffNotes[i] == kRest)
            return -1;
        int note = root + kRiffNotes[i];
        while(note > 127)
            note -= 12;
        return note;
    }

    // The keys sorted by pitch, for up, down and up-down
    Key sorted[kMax];
    for(int i = 0; i < n; i++)
    {
        Key k = play_[i];
        int j = i;
        for(; j > 0 && sorted[j - 1].note > k.note; j--)
            sorted[j] = sorted[j - 1];
        sorted[j] = k;
    }
    Key k;
    switch(s.pattern)
    {
        case kDown:
            k = sorted[n - 1 - index_ % n];
            index_ = (index_ + 1) % n;
            break;
        case kUpDown:
            if(n == 1)
            {
                index_ = 0;
                k      = sorted[0];
                break;
            }
            if(index_ >= n)
                index_ = n - 1;
            k = sorted[index_];
            if(index_ + dir_ < 0 || index_ + dir_ >= n)
                dir_ = -dir_;
            index_ += dir_;
            break;
        case kPlayed:
            k = play_[index_ % n];
            index_ = (index_ + 1) % n;
            break;
        case kRandom:
            rng_ ^= rng_ << 13;
            rng_ ^= rng_ >> 17;
            rng_ ^= rng_ << 5;
            k = play_[rng_ % n];
            break;
        default: // kUp
            k = sorted[index_ % n];
            index_ = (index_ + 1) % n;
            break;
    }
    velocity = k.velocity;
    return k.note;
}

void Arp::Step(const Settings& s)
{
    // A gate of 100 % ties into the next note: the old one ends as the new starts.
    if(sounding_ >= 0 && off_)
        off_(sounding_);
    sounding_  = -1;
    gate_open_ = false;
    int velocity = 100;
    int note     = Pick(s, velocity);
    steps_++;
    if(note < 0)
        return; // a rest
    if(on_)
        on_(note, velocity);
    sounding_  = note;
    gate_open_ = true;
}
} // namespace arp
