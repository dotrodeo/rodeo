#pragma once
//
// A pot reading, from the ADC to the POT slot's 0..65535.
//
// The satellite sends the RAW reading, unfiltered: the Seed does all of the
// smoothing and the dead zones (rodeo-sdk/common/pot_condition.h, contract
// §3.1), so a knob's feel is tuned by flashing the Seed, never the satellites.
// Decided 2026-12-04; until then the satellite smoothed lightly here.
// The reading is ratiometric: the pot and the ADC's reference are the same 3V3,
// so supply drop along the chain cancels out.
//
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** A 10-bit reading stretched to 16 bits, so 0 -> 0 and 1023 -> 65535. */
static inline uint16_t pot_scale10(uint16_t x)
{
    return (uint16_t)((x << 6) | (x >> 4));
}

#ifdef __cplusplus
}
#endif
