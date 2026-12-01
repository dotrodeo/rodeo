// The four tracks' engines, mixed: what the sequencer plays goes in here (as
// notes, and out as MIDI through remote.h), and the stereo mix comes out.
//
//   Track 1  drums   3 voices: a kit from the SD card
//   Track 2  bass    1 voice: the synth, mono with glide
//   Track 3  lead    1 voice: the same
//   Track 4  chords  3 voices: the synth
//
// Each track at its level and pan, a send from each to the chorus and reverb,
// the master level, and a soft clip at the end.
#pragma once
#include <stddef.h>
#include "seq.h"

namespace sound
{
void Init(float sample_rate);

/** Where the sequencer plays. */
seq::Output* SeqOutput();

/** One block of the mix. From the audio callback, after the sequencer's Advance(). */
void Render(float* left, float* right, size_t frames);

/** A key played live on a track, from the main loop: the chord track plays its
 *  chord on the key. */
void KeyOn(int track, int note, int velocity);
void KeyOff(int track, int note);
void AllOff();

/** Voices sounding, in all. */
int Active();
} // namespace sound
