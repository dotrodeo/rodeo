// The panel: one pot bank and one encoder bank on the satellite chain, anywhere on
// it, and a second pot bank if it's there. Of each kind, the first after the Seed
// is bank 1. The fixed map from the concept (../docs/RODEO_PHONE_CONCEPT.md):
//
//   Pot bank 1: the mix                  Pot bank 2 (optional): the sound
//   Pot 1  dry synth level               Pot 5  resonance
//   Pot 2  phone return (wet) level      Pot 6  filter envelope amount
//   Pot 3  master, OUT 1/2               Pot 7  attack   (1 ms .. 4 s)
//   Pot 4  cutoff                        Pot 8  release  (5 ms .. 4 s)
//
//   Encoder bank 1
//   E1 turn  synth shape; held, octave      tap  mono on / off
//   E2 turn  tempo (40..240 BPM)            tap  arpeggiator on / off
//   E3 turn  arp pattern                    tap  latch on / off
//   E4 turn  gate length                    tap  rate: 1/8, 1/16, 1/16 triplets
//
// A pot sets its parameter when it moves, so a MIDI CC (main.cpp) holds until the
// pot is turned. A tap is a press let go without turning.
//
// LEDs: the pot banks are bright while notes sound, and say what USB audio the
// host has open: steady both ways, a slow blink one way only (on a phone, that's
// playback to Rodeo with nothing recording it), a fast blink none. Encoder bank 1
// is steady with the arp off, and flashes on each step with it on.
#pragma once
#include <stdint.h>
#include "arp.h"
#include "sat_chain.h"
#include "synth.h"

namespace panel
{
/** The mix on OUT 1/2: gains, 0..1, read by the audio callback. */
struct Mix
{
    float dry    = 1.f;   // the synth
    float wet    = 1.f;   // what the phone sends back
    float master = 0.7f;
};

/** Read the controls, and set the LEDs. From the main loop; arp_steps is the
 *  arp's step count, for the LED, and streams how many USB audio streams the host
 *  has open (0-2), for the pot banks' LED. Returns a description of what changed,
 *  for the serial port, or null. */
const char* Update(rodeo::SatChain& chain, synth::Params& p, arp::Settings& a, Mix& mix,
                   uint32_t arp_steps, int streams);

/** A pot's 0..1 travel as a level: squared, so the middle is -12 dB. */
inline float Level(float x)
{
    return x * x;
}

/** Whether bank 1 of each kind is on the chain; how many pot banks (0-2). */
bool Found();
int  PotBanks();
} // namespace panel
