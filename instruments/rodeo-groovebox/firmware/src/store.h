// Saving and loading on the SD card: every parameter and all 32 patterns, one
// text file each, readable and editable on a computer:
//
//   /groovebox/current.txt   what's playing now: autosaved a couple of seconds
//                            after the last edit, and loaded at boot
//   /groovebox/<slot>.txt    slots 1..8, saved and loaded by hand
//
//   # rodeo-groovebox
//   bass.cutoff 330                  a parameter: its key and value
//   pattern bass 1 16 36:100:4:0 0 43:90:4:2 ...
//                                    a track's pattern (from 1), its length, then
//                                    its steps: note:velocity:gate:flags, or 0 for
//                                    an empty one (on the drum track, the note is
//                                    the lanes' bitmask and eight lane velocities
//                                    follow, then optionally eight lane gates; on
//                                    the chord track two more notes, :n2:n3, 0 for
//                                    none, three velocities, then optionally three
//                                    gates, and the same on a bass or lead step
//                                    that holds notes for its arpeggiator; a
//                                    velocity or gate 0 follows the step's)
//   play 1 1 2 1                     the pattern each track plays
//   mute 4                           the muted tracks, a bit each
//
// Gates are in eighths of a step (seq.h). Lines it can't read are skipped. From
// the main loop; the card must be mounted (samples::Mount()).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "seq.h"

namespace store
{
constexpr int kSlots = 8;

/** Write slot 1..8. Returns false if the card is missing or the write failed. */
bool Save(int slot, const seq::Sequencer& s);

/** Read slot 1..8 into the parameters and the patterns. False if there's no such
 *  file; what it holds replaces what's there. */
bool Load(int slot, seq::Sequencer& s);

/** At boot: what was playing when the power went (current.txt), else slot 1.
 *  False if neither is there. */
bool LoadCurrent(seq::Sequencer& s);

/** From the main loop, every time round: once nothing has changed for a couple
 *  of seconds since an edit, writes current.txt, a piece at a time so the loop
 *  never waits long. Returns a line to say when a save fails (once), else null. */
const char* Autosave(const seq::Sequencer& s, uint32_t now_ms);

/** Counts up on every load, so main.cpp can tell a loaded meter from an edited
 *  one. */
uint32_t Loads();

// The text itself, without the card: for the host tests

/** The whole state as the file's text into buf. Returns its length, or 0 if it
 *  doesn't fit. */
size_t Format(char* buf, size_t n, const seq::Sequencer& s);
/** Read the text (changed in place) into the parameters and the patterns. */
void Parse(char* text, seq::Sequencer& s);
} // namespace store
