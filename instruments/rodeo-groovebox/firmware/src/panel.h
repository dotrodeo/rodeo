// The panel: two pot banks and two encoder banks on the satellite chain, anywhere
// on it. Of each kind, the first after the Seed is bank 1. The map, from
// planning/RODEO_GROOVEBOX_PLAN.md:
//
//   Pot bank 1: the page's four sliders     Pot bank 2: the mixer
//   Pot 1..4  the selected track's page     Pot 5..8  track 1..4 level
//
//   Encoder bank 1: play                     Encoder bank 2: the step
//   E1 turn  track          tap  play/stop   E5 turn  step; held, length  tap  step on/off
//   E2 turn  tempo; held, swing  tap record  E6 turn  note (drums: lane); held, octave
//   E3 turn  pattern (queued)    tap mute                                  tap  audition
//   E4 turn  page; held, view  hold 1 s  save  E7 turn  velocity              tap  accent
//                                            E8 turn  gate                  tap  tie
//
// The page's pots pick up: when the track or page changes, a pot does nothing
// until it moves, then jumps in from where it is. A tap is a press let go
// without turning. E4 held and turned switches the screen between the steps and
// a piano roll of the selected track (the `view` parameter). In the roll the
// encoders are a cursor: E5 the step (X), E6 the note or drum lane (Y), and E5's
// tap puts a note in that cell or takes it out; a chord step holds three. E6's
// tap plays the cell; E7 and E8 set the step's velocity and gate as before.
//
// LEDs: encoder bank 1 flashes on each beat while playing; encoder bank 2 is
// bright while recording; the pot banks are bright while notes sound.
#pragma once
#include <stdint.h>
#include "sat_chain.h"
#include "seq.h"

namespace panel
{
/** What the panel edits, besides the parameters: where the step cursor is. */
struct Cursor
{
    int     step = 0;
    int     lane = 0;                        // the drum track's
    uint8_t note[seq::kTracks] = {0, 36, 60, 60}; // the note a new step gets
    bool    rec  = false;
};

/** What the panel asks of main.cpp. */
struct Hooks
{
    void (*key_on)(int track, int note, int velocity); // an audition
    void (*key_off)(int track, int note);
    void (*save)(); // E4 held
};

void Init(const Hooks& hooks);

/** Read the controls, and set the LEDs. From the main loop. `sounding`: notes
 *  are playing, for the pot banks' LEDs. Returns what changed, in words, or
 *  null. */
const char* Update(rodeo::SatChain& chain, seq::Sequencer& s, bool sounding);

const Cursor& GetCursor();
/** Recording armed or not (the host protocol's transport command). */
void SetRecord(bool on);

bool Found(); // bank 1 of each kind
int  PotBanks();
int  EncoderBanks();

/** "C3", "F#4". */
const char* NoteName(int note);
} // namespace panel
