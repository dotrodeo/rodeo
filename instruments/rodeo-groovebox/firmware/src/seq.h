// The sequencer: four tracks of patterns up to four bars (64 steps), 8 patterns
// each, its clock, and the
// notes and MIDI clock it plays. ../../../../planning/RODEO_GROOVEBOX_PLAN.md
// has the design.
//
// Pure logic, no hardware: tests/seq_test.cpp runs it on the host. Time comes in
// as beats, from Advance() at the internal tempo (the audio callback, a block at
// a time) or ExternalPulse() with MIDI clock's 24 a beat; what it plays goes out
// through an Output.
//
// Time inside is in pulses, 24 a beat, so a step (a sixteenth) is 6. Swing
// delays every second step by a fraction of a step.
//
// Threading: the audio callback calls Advance() and ExternalPulse(); the main loop
// edits patterns and settings. A step is four bytes written one at a time, so the
// worst a race can do is play one step half-edited, once.
#pragma once
#include <stdint.h>

namespace seq
{
constexpr int kTracks   = 4;
constexpr int kSteps    = 64; // a pattern's most: four bars of sixteenths
constexpr int kBarSteps = 16; // a 4/4 bar
constexpr int kNewBars  = 4;  // a new pattern's length, in bars of the time signature (main.cpp's Meter())
constexpr int kPatterns = 8;
constexpr int kLanes    = 8;  // the drum track's: kit notes 36..43
constexpr int kPulsesPerStep = 6;
constexpr int kGateUnits     = 8; // a step's gate is counted in eighths of a step
constexpr int kGateMax       = 4 * kBarSteps * kGateUnits; // four bars of 16 steps
constexpr int kGateDefault   = 4;  // half a step
constexpr int kKitFirstNote  = 36;

enum TrackId : uint8_t
{
    kDrums,
    kBass,
    kLead,
    kChords,
};
const char* TrackName(int track);

enum Flags : uint8_t
{
    kAccent = 1,
    kTie    = 2, // held into the next step (legato: a mono track slides)
};

/** One step. `note` 0 is an empty step. On the drum track `note` is a bitmask of
 *  the lanes that hit (bit 0 the kick, note 36). On the chord track a step holds
 *  up to three notes of its own: `note` and `more[0..1]` (0 for none), each
 *  edited on its own; ChordNotes() fills them from a shape. `gate` is in eighths
 *  of a step, 1..kGateMax (four bars). */
constexpr int kChordMax = 3;
struct Step
{
    uint8_t  note  = 0;
    uint8_t  vel   = 100;
    uint16_t gate  = kGateDefault;
    uint8_t  flags = 0;
    uint8_t  more[kChordMax - 1] = {0, 0}; // the chord track's other notes
    // A velocity and a gate a note, 0 to follow `vel` and `gate`: on the drum
    // track a lane's (by lane), on the chord track a note's (0 `note`, then `more`)
    uint8_t  vels[kLanes]  = {};
    uint16_t gates[kLanes] = {};
};

/** The velocity of a step's note i (as StepNotes() lists them), before accent. */
int NoteVel(int track, const Step& s, int i);
/** And its gate, in eighths of a step. */
int NoteGate(int track, const Step& s, int i);

/** The next gate from `gate`, `dir` clicks of the gate encoder up or down: by
 *  eighths of a step to one step, half steps to a beat, steps to two bars, then
 *  beats, to kGateMax. */
int GateNext(int gate, int dir);
/** "3/8", "1.5 steps", "3 beats", "2 bars" (a beat four steps, a bar 16). */
void GateName(int gate, char* buf, int n);

/** The time signatures: each one's bar in steps and its beat in steps. */
enum Meter : uint8_t
{
    k44,
    k34,
    k24,
    k68,
    k58,
    k78,
    kMeters,
};
const char* MeterName(int meter);
int         MeterBar(int meter);  // 16, 12, 8, 12, 10, 14
int         MeterBeat(int meter); // 4 (a quarter), 6 (6/8's dotted quarter), 2 (an eighth)

/** The notes a step plays on `track` (lanes as kit notes on the drum track) into
 *  out (8 at most). Returns how many. */
int StepNotes(int track, const Step& s, int* out);

struct Pattern
{
    uint8_t len = kNewBars * kBarSteps; // 1..kSteps; four bars of 4/4 (Meter() fits other time signatures)
    Step    s[kSteps];
};

/** The chord track's shapes: the intervals over the root. */
enum Chord : uint8_t
{
    kMajor,
    kMinor,
    kSus2,
    kSus4,
    kMajor7, // no fifth: three voices
    kMinor7,
    kDom7,
    kPower,
    kOctave,
    kChordShapes,
};
const char* ChordName(int chord);
/** The notes of a chord on `root`, into `out` (3 at most). Returns how many. */
int ChordNotes(int chord, int root, int* out);

/** The arpeggiator, on a synth track: a step's notes (up to three, over
 *  `octaves`) played one at a time at `rate` for as long as the step's gate
 *  lasts, instead of together. A tie carries it on into the next step without
 *  starting over. A bass or lead step holds up to three notes in the roll, as
 *  a chord step does; with the arp off, those tracks play a step's first note
 *  only. */
enum ArpMode : uint8_t
{
    kArpOff,
    kArpUp,
    kArpDown,
    kArpUpDown, // the top and bottom once each
    kArpDownUp,
    kArpRandom,
    kArpOrder, // as the step lists them (as they were put in)
    kArpModes,
};
const char* ArpModeName(int mode);
/** The rates, slowest last: 1/32, 1/16T, 1/16, 1/8T, 1/8, 1/4T, 1/4. */
constexpr int kArpRates = 7;
const char*   ArpRateName(int rate);
/** A rate's length in pulses (24 a beat): 3, 4, 6, 8, 12, 16, 24. */
int ArpPulses(int rate);
constexpr int kArpOctavesMax = 4;
constexpr int kArpGateLegato = 101; // a gate past 100 %: each note runs into the next

struct Arp
{
    uint8_t mode    = kArpOff;
    uint8_t rate    = 2; // 1/16
    uint8_t octaves = 1;
    uint8_t gate    = 50; // % of the rate, 5..100, or kArpGateLegato
};

/** Where the sequencer's notes and clock go. */
struct Output
{
    virtual void NoteOn(int track, int note, int velocity) = 0;
    virtual void NoteOff(int track, int note)              = 0;
    virtual void Clock() {}
    virtual void Start() {}
    virtual void Stop() {}
    /** A step began (whether or not anything played on it): the global count
     *  since Play(), for the screen's playhead and the LEDs. */
    virtual void StepStarted(uint32_t step) { (void)step; }
};

class Sequencer
{
  public:
    /** `patterns`: where the patterns live, kTracks of them (64 KB: on the
     *  board, the SDRAM), or null to take them from the heap (the host tests).
     *  Cleared here. */
    void Init(Output* out, Pattern (*patterns)[kPatterns] = nullptr);

    // ---- the patterns, from the main loop --------------------------------

    /** Read-only: edit through the calls below, which count the revision. */
    const Pattern& Get(int track, int pattern) const { return pat_[track][pattern]; }
    void           SetStep(int track, int pattern, int step, const Step& s);
    void           SetLength(int track, int pattern, int len);
    void           Clear(int track, int pattern);
    void           Copy(int track, int from, int to);
    /** The cell at (step, value) in the piano roll: `value` a note, or on the drum
     *  track a lane. Adds it if it's not there, removes it if it is; a synth
     *  step holds three notes at most (bass and lead play them with the arp on,
     *  else the first). Returns 1 added, 0 removed, -1 not added (the step has
     *  three notes already). */
    int Toggle(int track, int pattern, int step, int value);
    /** The velocity of the note in cell (step, value), as Toggle()'s; on a mono
     *  track the step's. Returns false if there's no note there. */
    bool SetNoteVel(int track, int pattern, int step, int value, int velocity);
    /** Its gate, the same way. */
    bool SetNoteGate(int track, int pattern, int step, int value, int gate);
    /** The note in cell (step, value) and what it is now: its velocity and gate.
     *  False if there's none. */
    bool NoteAt(int track, int pattern, int step, int value, int* velocity, int* gate) const;
    /** Move the note in cell (step, value) `dstep` steps later (within the
     *  pattern's length, wrapping) and `dvalue` notes up (a drum lane, on the
     *  drum track), its velocity and gate with it. A note already in the cell it
     *  lands on swaps places with it; on a mono track the steps swap. Returns
     *  false if there's no note, or the chord step it would join is full; else
     *  where it went, in step and value. */
    bool Nudge(int track, int pattern, int step, int value, int dstep, int dvalue, int* to_step, int* to_value);
    /** Swap step `step` with the one `dir` later (wrapping within the length):
     *  the steps view's nudge. Returns where the step is now. */
    int MoveStep(int track, int pattern, int step, int dir);
    /** Whether `track` plays a step's notes together or in turn: the chord
     *  track always, bass and lead while their arpeggiator is on. Off, those
     *  play a step's first note: a key recorded replaces it, and a nudge moves
     *  the step whole. (The roll adds notes to any synth step: Toggle().) */
    bool Poly(int track) const
    {
        return track == kChords || (track > kDrums && track < kTracks && arp[track].mode != kArpOff);
    }
    /** The chord track's step as the `chord` shape on `root`. */
    void SetChord(int pattern, int step, int root);
    /** Rotate a pattern's steps (within its length) by one: +1 later, -1 earlier. */
    void           Shift(int track, int pattern, int dir);
    /** Replace a whole pattern (loading from the card). */
    void           Load(int track, int pattern, const Pattern& p);
    /** Counts up on every edit to any of a track's patterns. */
    uint32_t       Rev(int track) const { return rev_[track]; }

    // ---- transport and playing state --------------------------------------

    /** Start from step 0. `at_next_pulse`: wait for the next pulse (MIDI Start,
     *  where the first clock after it is the downbeat); otherwise at once. Play
     *  and Stop are requests, taken at the next Advance() or ExternalPulse(), so
     *  the main loop can call them while the audio callback runs. */
    void Play(bool at_next_pulse = false);
    void Stop();
    bool Playing() const { return playing_; }

    /** The pattern each track plays, and the one queued for the next bar (-1
     *  none). Stopped, a pattern change is at once. */
    int  PatternOf(int track) const { return cur_[track]; }
    int  Queued(int track) const { return next_[track]; }
    void Select(int track, int pattern);

    void SetMute(int track, bool mute) { mute_[track] = mute; }
    bool Muted(int track) const { return mute_[track]; }

    float bpm   = 120.f; // 40..240, the internal tempo
    float swing = 0.f;   // 0..0.75 of a step, on every second step
    int   chord = kMajor;
    int   bar   = kBarSteps; // steps in a bar (the time signature): queued patterns start on one
    Arp   arp[kTracks];          // each synth track's arpeggiator (the drums' is never used)

    /** The step a track is on now (its own, within its pattern's length), and the
     *  global count since Play(). -1 before the first. */
    int      TrackStep(int track) const;
    /** The global step the track's pattern started on: its step now is
     *  (GlobalStep() - From(track)) % its length. */
    int32_t  From(int track) const { return from_[track]; }
    int32_t  GlobalStep() const { return step_ - 1; }

    // ---- time, from the audio callback ------------------------------------

    /** Time passing at the internal tempo: beats = seconds * bpm / 60. Sends
     *  MIDI clock as it passes, playing or not. */
    void Advance(double beats);

    /** One pulse of MIDI clock from outside, in place of Advance(). */
    void ExternalPulse();

    // ---- recording ----------------------------------------------------------

    /** A key played into `track` now: written to the nearest step of the pattern
     *  playing (the next one, if the key came late in a step, and then that
     *  step doesn't play it again). On the chord track the key's note joins the
     *  step's (three at most). Returns the step written, or -1 if stopped. */
    int Record(int track, int note, int velocity);

  private:
    struct Off
    {
        double  at;
        int8_t  track;
        uint8_t note;
        bool    tie;
    };
    static constexpr int kOffs = 48;

    // A track's arpeggiator as it plays: the notes it walks, and when
    struct ArpState
    {
        bool    on = false, tie = false;
        double  next = 0, end = 0; // the next note's time, and when it stops (pulses)
        double  grid = 0;          // the next note's place before swing, pulses since Play
        int32_t count = 0;         // notes played since it started
        int8_t  n = 0;
        uint8_t notes[kChordMax] = {}, vels[kChordMax] = {};
        uint8_t accent = 0;        // added to the next note's velocity: an accented step's first
    };

    double StepTime(int32_t k) const;
    double Swung(double pulses) const; // a time before swing, from Play, as it plays
    void   Run(double until);
    void   FireStep();
    void   StartArp(int track, const Step& s, int32_t k, double t0, double end, bool tie, int accent);
    void   ArpTick(int track);
    void   NoteOn(int track, int note, int vel, double off_at, bool tie);
    void   ReleaseAll();
    void   Touch(int track) { rev_[track]++; }
    void   TakeRequest();

    enum : uint8_t
    {
        kReqNone,
        kReqPlay,
        kReqPlayAtPulse,
        kReqStop,
    };
    volatile uint8_t req_ = kReqNone;

    Output*  out_ = nullptr;
    Pattern (*pat_)[kPatterns] = nullptr; // [kTracks][kPatterns]
    uint32_t rev_[kTracks]  = {};
    int8_t   cur_[kTracks]  = {};
    int8_t   next_[kTracks] = {-1, -1, -1, -1};
    bool     mute_[kTracks] = {};
    int32_t  from_[kTracks] = {};                // the step each track's pattern started on
    int8_t   skip_[kTracks] = {-1, -1, -1, -1}; // a recorded step not to play again
    uint8_t  skip_lanes_[kTracks] = {};          // on the drum track, only these lanes

    double  pos_        = 0.0; // pulses
    double  next_clock_ = 0.0;
    double  origin_     = 0.0; // step 0's time
    int32_t step_       = 0;   // the next step to fire
    bool    playing_    = false;

    Off offs_[kOffs];
    int n_offs_ = 0;

    ArpState arps_[kTracks];
    uint32_t rand_ = 1;
};
} // namespace seq
