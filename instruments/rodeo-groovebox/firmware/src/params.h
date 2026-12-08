// The parameters: every track's sound and mix, and the global settings, as whole
// numbers by id. This is what the host protocol's table describes (host.h), what
// the panel's pots and encoders set, and what a saved slot holds (store.h).
//
// Ids: each track has a block of 28 (track t's start at 28 t), the globals start
// at 112. Within a block the offsets are the same for every track, though the drum
// track has fewer of them (no envelope or oscillator: a kit's samples are its
// sound).
//
// Threading: set from the main loop. The audio callback reads Synth() and Mix(),
// plain values written whole.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "host.h"
#include "insert.h"
#include "synth.h"

namespace params
{
constexpr int kBlock  = 28;  // ids 0..111: four tracks
constexpr int kGlobal = 112; // 112..127

// Offsets in a track's block
enum : uint8_t
{
    kShape   = 0, // the synth's shape; on the drum track, the kit
    kCutoff  = 1,
    kRes     = 2,
    kEnv     = 3,
    kAttack  = 4,
    kDecay   = 5,
    kSustain = 6,
    kRelease = 7,
    kDrive   = 8,
    kDetune  = 9, // cents; on the drum track, tune in semitones
    kGlide   = 10,
    kOctave  = 11,
    kLevel   = 12,
    kPan     = 13,
    kSend    = 14,
    kFilter  = 15,
    kChord   = 16, // the chord track only
    kOsc2    = 16, // bass and lead: the second oscillator's shape (synth::Osc2Shape)
    kLfoDest  = 17, // every track's LFO (lfo.h)
    kLfoShape = 18,
    kLfoRate  = 19,
    kLfoDepth = 20,
    kInsType  = 21, // every track's effect (insert.h)
    kInsMix   = 22,
    kInsA     = 23, // the delay's time, or the chorus's or phaser's rate
    kInsB     = 24, // the delay's feedback, or the depth
    kArpMode    = 25, // a synth track's arpeggiator (seq.h): off, up, down...
    kArpRate    = 26, // 1/32 .. 1/4 (seq::ArpRateName)
    kArpOctaves = 27, // 1..4
};

/** A synth track's arpeggiator gate, in % of its rate (101: legato). The
 *  blocks are full, so these three live in the drum track's, which has room:
 *  ids 25, 26, 27 for bass, lead and chords. */
inline int ArpGateId(int track)
{
    return 24 + track;
}

/** Bass's and lead's second oscillator: its shape is offset kOsc2 of the
 *  track's block, and its pitch, fine tune and level live in the drum track's
 *  block too, as the arp gates do: ids 3, 4, 6 for bass, 7, 10, 11 for lead
 *  (offsets the drum track doesn't use). -1 for another track. */
enum Osc2Param : uint8_t
{
    kOsc2Pitch, // semitones from the first oscillator, -24..24
    kOsc2Fine,  // cents, -50..50
    kOsc2Level, // per mille
};
inline int Osc2Id(int track, int which)
{
    static const int8_t kIds[2][3] = {{3, 4, 6}, {7, 10, 11}};
    return (track == 1 || track == 2) && which >= 0 && which < 3 ? kIds[track - 1][which] : -1;
}
/** Whether track t has the second oscillator (and its OSC 2 page). */
inline bool HasOsc2(int track)
{
    return track == 1 || track == 2;
}

// The globals
enum : uint8_t
{
    kTempo  = kGlobal + 0,
    kSwing  = kGlobal + 1,
    kFxType = kGlobal + 2,
    kFxTime = kGlobal + 3,
    kMaster = kGlobal + 4,
    kTrack  = kGlobal + 5, // the track the panel edits
    kPage   = kGlobal + 6, // and its page
    kSync   = kGlobal + 7, // 0 the internal tempo, 1 MIDI clock
    kMirror = kGlobal + 8, // 1: the sequencer's notes and clock go out of the TRS jack too
    kView   = kGlobal + 9, // the screen's sequencer: 0 steps, 1 a piano roll of the selected track
    kMeter  = kGlobal + 10, // the time signature (seq::Meter)
    kMain   = kGlobal + 11, // 1: the panel and the screen are on the Main page, not a track's
    kHdmi   = kGlobal + 12, // 1: the screen plays the Rodeo's sound out of HDMI too (its audio.h)
};

/** Where the panel and the screen are, not part of the song: not saved, and not
 *  an edit for the autosave. */
inline bool Navigation(int id)
{
    return id == kTrack || id == kPage || id == kView || id == kMain;
}

/** Counts up whenever a parameter that's part of the song changes. */
uint32_t Rev();

inline int Id(int track, int offset)
{
    return track * kBlock + offset;
}

void Init();

int                     Count();
const rodeo::HostParam* Table();
const rodeo::HostParam* Find(int id);

/** The value now, in the parameter's units; 0 for an id not in the table. */
int Get(int id);
/** Set it (clamped to its range). Returns false for an id not in the table. */
bool Set(int id, int v);
/** Back to every default. */
void Reset();
/** The highest value now: the kit's depends on the card. */
int Max(int id);

/** A pot's travel, 0..1, as the parameter's value: times on a curve. */
int FromPot(int id, float x);

/** "bass cutoff: 41 %" into buf. */
void Describe(int id, char* buf, size_t n);

/** What the audio callback plays track t with. */
const synth::Params& Synth(int track);

struct TrackMix
{
    float level = 0.8f; // gain, 0..1 (the pot's travel squared)
    float pan   = 0.5f; // 0 left .. 1 right
    float send  = 0.f;  // to the effects
};
const TrackMix& Mix(int track);

/** Track t's LFO, as the audio callback reads it. */
struct LfoSettings
{
    int   dest = 0, shape = 0, rate = 7;
    float depth = 0.5f; // 0..1
};
const LfoSettings& Lfo(int track);

/** Track t's effect, as the audio callback reads it. */
const insert::Settings& Insert(int track);

// The pages: the four sliders on the screen, and the pots of the first pot bank.
// A synth track's: ENVELOPE, FILTER, OSC, OSC 2 (bass and lead: shape, pitch,
// fine, level), ARP (mode, rate, octaves, gate), LFO, FX, MIX.
// On the Main page (`main` 1) they're the globals' instead of the track's:
//
//   PLAY   tempo, swing, meter, master
//   SETUP  sync, mirror, the send effect, HDMI audio (the send's size is on
//          each track's MIX page)

/** How many pages track t has (5, 7 or 8: the LFO, the effect and the mix
 *  last; a synth track's ARP page after OSC, and bass's and lead's OSC 2 page
 *  between them). */
int Pages(int track);
constexpr int kMainPages = 2;
/** The pages there are now: the Main page's, or the selected track's. */
int PagesNow();
/** The name of the page now ("FILTER", "MAIN"). */
const char* PageNow();
/** The id of the page-now's slider k (0..3), or -1. */
int SliderNow(int k);
/** The page's name, upper case: "FILTER". */
const char* PageName(int track, int page);
/** The id of the page's slider k (0..3). */
int PageParam(int track, int page, int k);
} // namespace params
