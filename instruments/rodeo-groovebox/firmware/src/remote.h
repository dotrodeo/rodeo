// rodeo-groovebox over MIDI: its side of the SDK's host protocol (host.h), and
// the MIDI the sequencer sends out.
//
// The protocol: the parameter table (params.h), the state's own fields, and the
// firmware's commands for pattern data (planning/RODEO_GROOVEBOX_PLAN.md, "The
// link"):
//
//   20 pattern     track, pattern                        -> 60 the pattern
//   21 set step    track, pattern, step, note low 7 bits, note high bit,
//                  velocity, gate, flags; optionally, on the chord track its
//                  other two notes and three velocities, on the drum track
//                  the eight lanes' velocities; then optionally the gate's
//                  high 7 bits, and on those two tracks each note's own gate
//                  (two 7-bit bytes, low first)          -> 61 the pattern
//   22 pattern op  track, pattern, op, argument: 0 clear, 1 copy to the
//                  argument, 2 shift earlier, 3 shift later, 4 length
//                                                        -> 62 the pattern
//   23 kits        none                                  -> 63 the kits on the card
//   24 save        slot 1..8                             -> 64 {"ok":1} or an error
//   25 load        slot 1..8                             -> 65 {"ok":1} or an error
//   26 transport   0 stop, 1 play, 2 record off, 3 record on   (no reply: see the state)
//   27 scope       optionally points and span (two 7-bit bytes each, low first;
//                  128 over 1024 samples)        -> 67 {"t":1,"v":3,"s":[...]}: the
//                  selected track's own output, from a rising zero crossing, in
//                  thousandths of full scale; v the voices sounding (all tracks);
//                  lp and lv the selected track's LFO, its phase and value (thousandths)
//   28 profile     none                                  -> 68 where the audio
//                  callback's time went over the last second (sound.h): {"mhz":480,
//                  "avg":612,"peak":803,"s":{"drums":95,...}}, thousandths of a block
//                  (tools/cpu_profile.py)
//   29 select      track, pattern: that pattern plays, at the next bar while
//                  playing, as the panel's pattern encoder (no reply: the state's
//                  pat and next)
//   2A mute        track, 1 mute or 0 play                (no reply: the state's mute)
//   2B meters      none                                  -> 6B the highest levels since
//                  the last ask, thousandths of full scale (sound.h's Meters()):
//                  {"in":[0,0,412,408],"tr":[610,300,0,120],"out":[540,512]}
//
// A pattern is {"t":1,"n":0,"rev":3,"len":16,"s":[[36,100,4,0],[0],...]}: each step
// note, velocity, gate (eighths of a step, to four bars: seq.h), flags (1 accent,
// 2 tie), or [0] when empty. The drum track's note is the bitmask of its eight
// lanes, and its steps carry the eight lanes' velocities, then their gates; the
// chord track's carry two more notes, 0 for none, then the three notes'
// velocities and gates. A velocity or gate of 0 follows the step's. The state's `cur`, `lane` and
// `pitch` are the panel's cursor: its step, the drum lane, and the note (the
// piano roll's row) on the selected track. A pattern has up to 64 steps, all of
// them sent whatever its length; `from` is the global step each track's pattern
// started on, so a track's step is (the step since Start - from) % its length.
//
// The MIDI out: what the sequencer plays, as notes on channels 1-4 (a track
// each), and MIDI clock, Start and Stop. Queued by the audio callback (Note*,
// Clock, ...), sent by Task() over USB and, with the mirror setting on, the TRS
// jack. Nothing goes out in the middle of one of the protocol's SysEx
// messages, clock included: MIDI allows clock there, but mido drops the SysEx.
#pragma once
#include <stdint.h>
#include "sat_chain.h"
#include "seq.h"

namespace remote
{
void Init(void (*say)(const char*), seq::Sequencer& s, const rodeo::SatChain& chain);

/** A USB-MIDI packet: true if it was the protocol's (SysEx). */
bool Packet(const uint8_t packet[4]);

/** From the audio callback: one MIDI message to send (status, two data bytes). */
void Queue(uint8_t status, uint8_t d1 = 0, uint8_t d2 = 0);

/** From the main loop: the protocol, and the queued MIDI out. `trs` sends a
 *  message on the TRS jack (when mirroring), or null. */
void Task(int cpu, void (*trs)(const uint8_t* bytes, int n));

/** What just changed, in words, to a computer that is streaming. */
void Said(const char* s);
} // namespace remote
