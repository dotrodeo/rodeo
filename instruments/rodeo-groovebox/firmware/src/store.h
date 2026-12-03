// Saving and loading on the SD card: every parameter and all 32 patterns, one
// text file a slot, readable and editable on a computer:
//
//   /groovebox/<slot>.txt
//
//   # rodeo-groovebox
//   bass.cutoff 330                  a parameter: its key and value
//   pattern bass 1 16 36:100:4:0 0 43:90:4:2 ...
//                                    a track's pattern (from 1), its length, then
//                                    16 steps: note:velocity:gate:flags, or 0 for
//                                    an empty one (on the drum track, the note is
//                                    the lanes' bitmask and eight lane velocities
//                                    follow; on the chord track two more notes,
//                                    :n2:n3, 0 for none, and three velocities;
//                                    a velocity 0 follows the step's)
//
// Lines it can't read are skipped. From the main loop; the card must be mounted
// (samples::Mount()).
#pragma once
#include "seq.h"

namespace store
{
constexpr int kSlots = 8;

/** Write slot 1..8. Returns false if the card is missing or the write failed. */
bool Save(int slot, const seq::Sequencer& s);

/** Read slot 1..8 into the parameters and the patterns. False if there's no such
 *  file; what it holds replaces what's there. */
bool Load(int slot, seq::Sequencer& s);
} // namespace store
