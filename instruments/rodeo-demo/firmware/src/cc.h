// The CC map: which MIDI CC sets which parameter (params.h), and how a 7-bit
// value maps onto the parameter's range, both ways. Rodeo reads these CCs from
// USB and the TRS jack, and sends them when a panel control moves, so a DAW
// that records them plays the panel back. planning/RODEO_DEMO_MIDI_PROTOCOL.md
// has the table.
//
// Pure logic, host-tested in tests/cc_test.cpp: no hardware, no state.
#pragma once
#include <stdint.h>

namespace cc
{
enum class Curve : uint8_t
{
    Linear, // lo + v (hi - lo) / 127
    Exp,    // lo (hi / lo)^(v / 127), as the envelope pots turn
    ExpOff, // 0 is off; 1..127 run lo .. hi as Exp does
    Choice, // the 128 values split evenly over the choices, lo first
    Switch, // 0..63 off, 64..127 on
};

struct Map
{
    uint8_t cc;
    uint8_t id; // the parameter (params.h)
    Curve   curve;
    int16_t lo, hi; // the parameter's values at CC 0 and 127; Choice: lo and how many
};

/** The map for a CC number, or null. */
const Map* ForCc(int cc);
/** The map for a parameter id, or null if no CC reaches it. */
const Map* ForId(int id);
int        Count();
const Map& At(int i);

/** A CC value (0..127) as the parameter's value. choices: how many a Choice has
 *  when that depends on the card (the sound); ignored otherwise, and for a
 *  Choice whose count is fixed pass -1 to use the map's. */
int ToValue(const Map& m, int v, int choices = -1);

/** The parameter's value as a CC value, the inverse of ToValue(): ToValue() of
 *  the result gives the value back, to the CC's resolution. */
int ToCc(const Map& m, int value, int choices = -1);
} // namespace cc
