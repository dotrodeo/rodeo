// rodeo-002 — which satellite control is which panel control, on Rev B.
//
// Rev B has no ADC channels or hub slots to bind: the pots and encoders are
// satellites on the chain, found at boot in whatever order they are plugged.
// So the map is a RULE over the chain rather than a table of connectors, and
// the rule is one sentence: **every pot, and every encoder, in chain order.**
//
//   Pots     The first sixteen pots on the chain are the panel, row by row:
//            pot bank 1 is row 1 (R1C1..R1C4), pot bank 2 row 2, and so on.
//            Single-pot satellites count one each, so a missing bank can be
//            stood in for.
//   Encoders The first four encoders are the slot column, top to bottom:
//            CHARACTER, MOVEMENT, TEXTURE, SPACE -- encoder bank 1. The fifth
//            is NAV and the sixth is MAIN: encoder bank 2's first two, or two
//            single encoders. Anything after that is unused.
//
// Swapping two cables swaps two rows, the same way the demo's banks swap.
// Buttons, switches and custom boards are skipped, so they can share the chain.
//
// Pure logic: no libDaisy, no chain. The firmware feeds it each satellite's
// kind and slot count (SatChain::Satellite(i)); tests/panel_map_gtest.cpp feeds
// it lists.
#pragma once

#include <stdint.h>

#include "sat_frame.h"

namespace rodeo002
{
struct PanelMap
{
    static constexpr int kPots     = 16;
    static constexpr int kEncoders = 6; // Ui order: four slots, MAIN, NAV

    /** A control on the chain: satellite (chain order, from 0) and slot. */
    struct Control
    {
        int8_t sat  = -1; // -1: not on the chain
        int8_t slot = 0;
        bool   Present() const { return sat >= 0; }
    };

    Control pot[kPots];     // panel order, R1C1 first
    Control enc[kEncoders]; // Ui order (Ui::kMainEncoder = 4, kNavEncoder = 5)

    int PotsFound() const
    {
        int n = 0;
        for(const Control& c : pot)
            n += c.Present() ? 1 : 0;
        return n;
    }
    int EncodersFound() const
    {
        int n = 0;
        for(const Control& c : enc)
            n += c.Present() ? 1 : 0;
        return n;
    }
    bool Complete() const { return PotsFound() == kPots && EncodersFound() == kEncoders; }
};

/** Chain position of each encoder in the flattened order -> Ui's index. The
 *  slot column comes first, then NAV (it sits above MAIN), then MAIN. */
static constexpr int kEncoderOrderToUi[PanelMap::kEncoders] = {0, 1, 2, 3, 5, 4};

/** Build the map from the chain: kinds[i] and slots[i] for each of n
 *  satellites, in chain order. */
inline PanelMap MapPanel(const uint8_t* kinds, const uint8_t* slots, int n)
{
    PanelMap m;
    int      pots = 0, encs = 0;
    for(int i = 0; i < n; i++)
    {
        const uint8_t in = sat_kind_input(kinds[i]);
        for(int s = 0; s < slots[i]; s++)
        {
            if(in == SAT_IN_POT && pots < PanelMap::kPots)
            {
                m.pot[pots].sat  = static_cast<int8_t>(i);
                m.pot[pots].slot = static_cast<int8_t>(s);
                pots++;
            }
            else if(in == SAT_IN_ENCODER && encs < PanelMap::kEncoders)
            {
                PanelMap::Control& c = m.enc[kEncoderOrderToUi[encs]];
                c.sat                = static_cast<int8_t>(i);
                c.slot               = static_cast<int8_t>(s);
                encs++;
            }
        }
    }
    return m;
}
} // namespace rodeo002
