// The four tracks' engines, mixed: what the sequencer plays goes in here (as
// notes, and out as MIDI through remote.h), and the stereo mix comes out.
//
//   Track 1  drums   3 voices: a kit from the SD card
//   Track 2  bass    1 voice: the synth, mono with glide
//   Track 3  lead    1 voice: the same
//   Track 4  chords  3 voices: the synth
//
// With them the four audio inputs (IN 1..4 on the back), mixed in as they are.
// Each track and input at its level and pan, a send from each to the chorus and
// reverb, the master level, and a soft clip at the end.
#pragma once
#include <stddef.h>
#include "params.h"
#include "rodeo_prof.h"
#include "seq.h"
#include "trs_out.h"

namespace sound
{
/** What the sequencer plays, for the TRS jack: the audio callback sends it. */
extern TrsOut trs_out;

void Init(float sample_rate);

/** Where the sequencer plays. */
seq::Output* SeqOutput();

/** One block of the mix. From the audio callback, after the sequencer's Advance().
 *  `in`: the four audio inputs' blocks, or null for none. */
void Render(float* left, float* right, size_t frames, const float* const* in = nullptr);

/** The highest level on each strip since the last call: the inputs' (as they
 *  come in) and the tracks' before their levels, then the mix's left and right.
 *  1 is full scale. From the main loop. */
constexpr int kMeters = params::kMasterStrip + 2;
void Meters(float* out);

/** A note played live on a track, from the main loop. */
void KeyOn(int track, int note, int velocity);
void KeyOff(int track, int note);
void AllOff();

/** The selected track's own output just now, before its level and pan: n
 *  points across `span` samples (1024 at most), starting at a rising zero
 *  crossing, in thousandths of full scale. Returns the track. From the main loop. */
int Scope(int* out, int n, int span);

/** Track t's LFO now: its value (-1..1) and where in its cycle (0..1). */
float  LfoValue(int track);
double LfoPhase(int track);

/** The audio callback's load (0..1), from the callback after each block: near
 *  the limit the tracks' effects are dropped until it falls back. */
void Load(float cpu);
bool Shedding();

/** Where the audio callback's time goes, by section: main.cpp marks the USB
 *  and the sequencer, Render() the rest. `s` on the serial port and the
 *  protocol's profile command (remote.h) show it. */
enum Section
{
    kUsbIn,
    kSeq,
    kEngine,                       // one a track: kEngine + t
    kInsert = kEngine + seq::kTracks, // the track's effect: kInsert + t
    kMix = kInsert + seq::kTracks, // the inputs, the scope, levels and pans, the master
    kBus,                          // the chorus and reverb send
    kOut,                          // OUT 3/4, and the mix to USB
    kSections,
};
const char* SectionName(int s);
extern rodeo::AudioProfile<kSections> prof;

/** Voices sounding, in all. */
int Active();
} // namespace sound
