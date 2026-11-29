// The arpeggiator: the keys held (or latched) played one at a time, at a tempo of
// its own or MIDI clock's. With no keys it plays a riff of its own, transposed by
// the last key played, so Rodeo makes sound with nothing plugged in but the phone.
//
// Pure logic, no hardware: tests/arp_test.cpp runs it on the host. Time comes in
// as beats (quarter notes), from Advance() with the internal tempo or Clock()
// with MIDI's 24 pulses a beat; notes go out through the two callbacks.
#pragma once
#include <stdint.h>

namespace arp
{
enum Pattern : uint8_t
{
    kUp,
    kDown,
    kUpDown, // the ends once each: C E G E C E G ...
    kPlayed, // in the order the keys went down
    kRandom,
    kRiff,   // the riff, from the lowest key held (or the last played)
    kPatterns,
};
const char* PatternName(int pattern);

enum Rate : uint8_t
{
    kEighth,
    kSixteenth,
    kSixteenthTriplet,
    kRates,
};
const char* RateName(int rate);

struct Settings
{
    bool    on      = false;
    Pattern pattern = kUp;
    Rate    rate    = kSixteenth;
    float   gate    = 0.5f; // of a step, 0.05..1
    bool    latch   = false;
    float   bpm     = 110.f;
};

class Arp
{
  public:
    using NoteOn  = void (*)(int note, int velocity);
    using NoteOff = void (*)(int note);

    void Init(NoteOn on, NoteOff off);

    /** A key down or up, whether the arp is on or not, so turning it on with keys
     *  held plays them. */
    void KeyDown(int note, int velocity);
    void KeyUp(int note);

    /** Time passing at the internal tempo: beats = seconds * bpm / 60. */
    void Advance(const Settings& s, double beats);

    /** One MIDI clock pulse: 1/24 beat. */
    void Clock(const Settings& s) { Advance(s, 1.0 / 24.0); }

    /** Back to the start of the riff and the pattern, at the next step (MIDI Start). */
    void Restart();

    /** Turn off the note sounding, if any (the arp going off, or MIDI Stop). */
    void Silence();

    /** The steps played so far, for the LED's blink. */
    uint32_t Steps() const { return steps_; }

    /** The keys the arp plays now: held, or latched. */
    int Keys() const { return n_play_; }

  private:
    static constexpr int kMax = 16;
    struct Key
    {
        int8_t note, velocity;
    };
    void        Step(const Settings& s);
    int         Pick(const Settings& s, int& velocity);
    void        Refresh();
    static void Remove(Key* keys, int& n, int note);

    NoteOn  on_  = nullptr;
    NoteOff off_ = nullptr;
    Key     held_[kMax]; // keys down now, in the order played
    int     n_held_ = 0;
    Key     chord_[kMax]; // every key down since they were last all up
    int     n_chord_ = 0;
    Key     play_[kMax]; // what the arp plays: held_, or chord_ with latch
    int     n_play_ = 0;
    bool    latch_ = false;
    int     last_key_ = 45;   // the riff's root until a key is played: A2

    double   pos_      = 0.0; // beats into the current step
    bool     started_  = false;
    int      index_    = 0;   // into the pattern
    int      dir_      = 1;   // up-down's direction
    int      sounding_ = -1;  // the note on now, or -1
    bool     gate_open_ = false;
    uint32_t steps_    = 0;
    uint32_t rng_      = 0x2545F491u;
};
} // namespace arp
