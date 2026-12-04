// rodeo-demo over MIDI, for the console, the editor, the phone app and any
// controller or DAW: planning/RODEO_DEMO_MIDI_PROTOCOL.md.
//
//   CCs in    the panel's parameters, from USB and the TRS jack (Cc(), cc.h)
//   CCs out   when a panel control moves, the same CCs, on channel 1, to USB and
//             the TRS jack (Panel()); a preset loaded from the panel, as its
//             Program Change
//   SysEx     the SDK's host protocol (rodeo-sdk/common/host.h), from USB and the
//             TRS jack alike, each answered where it asked: hello and the
//             parameter table, the state, the chain, sets, dfu; and rodeo-demo's
//             own commands: the preset and sound lists, loading, saving and
//             removing a preset
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "sat_chain.h"
#include "synth.h"

namespace remote
{
/** say: where the descriptions of what changed go (the serial port, and back to
 *  Said()). p: the parameters MIDI sets. */
void Init(void (*say)(const char*), synth::Params& p, const rodeo::SatChain& chain);

/** A USB-MIDI packet. True if it was SysEx, which is the protocol's; false for
 *  anything else, which the caller handles. */
bool Packet(const uint8_t packet[4]);

/** A whole SysEx message from the TRS jack, F0 to F7 (trs.h). */
void JackSysex(const uint8_t* m, size_t n);

/** A CC the protocol maps (not 64, 120, 123: those are the caller's). Returns
 *  false if the number isn't one of ours. */
bool Cc(int cc, int value);

/** What panel::Update() just did to the parameters, was to now: the CCs for
 *  what changed go out. loaded: it loaded a preset (a held E1 turn), which goes
 *  out as a Program Change instead. Never call it for a change MIDI made, or a
 *  DAW recording Rodeo would hear its own CCs back. */
void Panel(const synth::Params& was, const synth::Params& now, bool loaded);

/** From the main loop: sends what's queued and, while a computer asks, the
 *  state and the chain; to USB and to the TRS jack. */
void Task(int cpu_percent);

/** A description of what changed, to the computer while it's streaming. */
void Said(const char* s);

/** Save the sound as preset name on the card, or over the current preset if
 *  name is empty, and make it current. False, with why in *error, if it
 *  can't. */
bool Save(const char* name, const char** error);
} // namespace remote
