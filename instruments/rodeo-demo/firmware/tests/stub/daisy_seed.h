// Host stand-in for what synth.cpp takes from libDaisy: the SDRAM placement
// macro, and a clock for DropSamples()'s wait.
#pragma once
#include <stdint.h>
#define DSY_SDRAM_BSS
namespace daisy
{
struct System
{
    static uint32_t GetNow()
    {
        static uint32_t t;
        return t += 1;
    }
};
} // namespace daisy
