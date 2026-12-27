// The parameters: every track's sound and mix, and the global settings, as whole
// numbers by id. This is what the host protocol's table describes (host.h), what
// the panel's pots and encoders set, and what a saved slot holds (store.h).
//
// Ids: each track has a block of 40 (track t's start at 40 t), the globals start
// at 160 and the mixer's inputs at 180. Within a block the offsets are the same for every track, though the drum
// track has fewer of them (no amp envelope or oscillator: a kit's samples are its
// sound). The host protocol's ids are 14-bit (since its version 3): the blocks
// have room to grow. A saved slot names parameters by key, not id.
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
constexpr int kBlock  = 40;  // ids 0..159: four tracks
constexpr int kGlobal = 160; // 160..179
constexpr int kInput  = 180; // 180..195: the four audio inputs, kInputBlock each
constexpr int kInputs = 4;
constexpr int kInputBlock = 4;
constexpr int kIds    = kInput + kInputs * kInputBlock;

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
    kArpGate    = 28, // % of its rate, 5..100, then 101: legato
    kOsc2       = 29, // bass and lead: the second oscillator's shape (synth::Osc2Shape)
    kOsc2Pitch_ = 30, // its semitones from the first, -24..24
    kOsc2Fine_  = 31, // cents, -50..50
    kOsc2Level_ = 32, // per mille
    kFAttack    = 33, // the filter envelope (every track): ms
    kFDecay     = 34,
    kFSustain   = 35, // per mille
    kFRelease   = 36,
};

inline int Id(int track, int offset);

/** A synth track's arpeggiator gate. */
inline int ArpGateId(int track)
{
    return Id(track, kArpGate);
}

/** Bass's and lead's second oscillator: its pitch, fine tune and level (its
 *  shape is offset kOsc2). -1 for another track. */
enum Osc2Param : uint8_t
{
    kOsc2Pitch,
    kOsc2Fine,
    kOsc2Level,
};
inline int Osc2Id(int track, int which)
{
    return (track == 1 || track == 2) && which >= 0 && which < 3 ? Id(track, kOsc2Pitch_ + which) : -1;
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
    kTrsOut = kGlobal + 8, // the TRS jack's MIDI out (TrsOut::Mode): off, clock (sync), or notes too
    kView   = kGlobal + 9, // the screen's sequencer: 0 steps, 1 a piano roll of the selected track
    kMeter  = kGlobal + 10, // the time signature (seq::Meter)
    kMain   = kGlobal + 11, // where the panel and the screen are: a track, the Main page or the mixer (Place)
    kHdmi   = kGlobal + 12, // 1: the screen plays the Rodeo's sound out of HDMI too (its audio.h)
    kBars   = kGlobal + 13, // 1..4: every pattern's length in bars, and what the screen shows (main.cpp's Bars())
    kStrip  = kGlobal + 16, // the mixer's strip the encoders work: IN 1..4, the tracks, the master (Strip)
};

/** The `main` parameter's values. */
enum Place : uint8_t
{
    kOnTrack = 0,
    kOnMain  = 1,
    kOnMixer = 2,
};

// An audio input's parameters (offsets in its block)
enum : uint8_t
{
    kInLevel = 0,
    kInPan   = 1,
    kInSend  = 2,
    kInMute  = 3,
};
inline int InputId(int input, int offset)
{
    return kInput + input * kInputBlock + offset;
}

// The mixer's strips, in the pots' order: pot bank 1 the inputs, pot bank 2 the tracks
constexpr int kTrackStrip  = kInputs;     // the first track's
constexpr int kMasterStrip = kInputs + 4; // the last
constexpr int kStrips      = kMasterStrip + 1;

/** Where the panel and the screen are, not part of the song: not saved, and not
 *  an edit for the autosave. */
inline bool Navigation(int id)
{
    return id == kTrack || id == kPage || id == kView || id == kMain || id == kStrip;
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
/** Audio input i's (0..3), as the audio callback reads it: muted, its level is
 *  0; its pan is a balance, so a stereo pair panned apart isn't any louder. */
const TrackMix& InputMix(int i);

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
// A synth track's: ENVELOPE, FILTER, FILTER ENV (attack, decay, sustain,
// release), OSC, OSC 2 (bass and lead: shape, pitch, fine, level), ARP (mode,
// rate, octaves, gate), LFO, FX, MIX. The drums': KIT, FILTER, FILTER ENV, LFO,
// FX, MIX.
// On the Main page (`main` 1) they're the globals' instead of the track's:
//
//   PLAY    tempo, swing, meter, bars
//   SETUP   master, the send effect (its size is on each track's MIX page),
//           sync, trsout
//   OUTPUT  where the sound goes besides the Rodeo: HDMI (the Pi screen)
//
// In the mixer (`main` 2) a page is one control on every strip: LEVEL, PAN or
// SEND, pot bank 1 the four audio inputs' and pot bank 2 the four tracks'.

/** How many pages track t has (6, 8 or 9: the drums 6, the chords 8, bass
 *  and lead 9 with OSC 2). */
int Pages(int track);
constexpr int kMainPages  = 3;
constexpr int kMixerPages = 3;
/** The pages there are now: the Main page's, the mixer's, or the selected track's. */
int PagesNow();
/** The name of the page now ("FILTER", "MAIN"). */
const char* PageNow();
/** The id of the page-now's slider k (0..3), or -1. */
int SliderNow(int k);
/** The id of a mixer strip's control (page: 0 level, 1 pan, 2 send), or -1: the
 *  master has only a level. */
int StripParam(int strip, int page);
/** The page's name, upper case: "FILTER". */
const char* PageName(int track, int page);
/** The id of the page's slider k (0..3). */
int PageParam(int track, int page, int k);
} // namespace params
