// A first pattern on each track, so a card with no saved slot still plays
// something: the visual prototype's sequence. Shared by main.cpp and the host
// render test.
#pragma once
#include "seq.h"

namespace starter
{
inline void Load(seq::Sequencer& sequencer)
{
    auto put = [&](int t, int i, int note, int vel = 100, int gate = 4, int flags = 0) {
        seq::Step s;
        s.note  = (uint8_t)note;
        s.vel   = (uint8_t)vel;
        s.gate  = (uint8_t)gate;
        s.flags = (uint8_t)flags;
        sequencer.SetStep(t, 0, i, s);
    };
    for(int t = 0; t < seq::kTracks; t++) // a bar each, looped
        sequencer.SetLength(t, 0, seq::kBarSteps);
    // drums: lanes 0 kick, 1 snare, 2 closed hat, 3 open hat (a kit's first four files)
    const char* drums = "k.h.s.hkk.h.s.ho";
    for(int i = 0; i < 16; i++)
    {
        int lanes = drums[i] == 'k' ? 1 : drums[i] == 's' ? 2 : drums[i] == 'h' ? 4
                    : drums[i] == 'o' ? 8 : 0;
        if(lanes)
            put(seq::kDrums, i, lanes, drums[i] == 'h' ? 70 : 110);
    }
    const int bass[16] = {36, 0, 36, 0, 43, 0, 36, 39, 0, 41, 0, 36, 43, 0, 46, 0};
    const int lead[16] = {0, 0, 72, 0, 0, 75, 0, 79, 0, 0, 77, 0, 75, 0, 72, 0};
    for(int i = 0; i < 16; i++)
    {
        if(bass[i])
            put(seq::kBass, i, bass[i], 100, 3, i == 7 ? seq::kTie : 0);
        if(lead[i])
            put(seq::kLead, i, lead[i], 90, 6);
    }
    // chords: minor triads, each step's three notes its own
    int chord       = sequencer.chord;
    sequencer.chord = seq::kMinor;
    const int roots[3][3] = {{0, 60, 28}, {8, 58, 20}, {14, 63, 8}}; // step, root, gate
    for(const auto& r : roots)
    {
        sequencer.SetChord(0, r[0], r[1]);
        seq::Step s = sequencer.Get(seq::kChords, 0).s[r[0]];
        s.vel       = 80;
        s.gate      = (uint8_t)r[2];
        sequencer.SetStep(seq::kChords, 0, r[0], s);
    }
    sequencer.chord = chord;
}
} // namespace starter
