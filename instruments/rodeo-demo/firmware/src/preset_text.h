// A preset file's text, both ways: Parse() reads what presets.h describes, and
// Format() writes a synth::Params as a file Parse() reads back the same. Kept
// apart from the card (presets.cpp) so it is host-tested (tests/preset_test.cpp).
#pragma once
#include <stddef.h>
#include "synth.h"

namespace presets
{
/** What one file says. */
struct Text
{
    synth::Params p;         // the defaults, with what the file sets
    char          sound[32]; // by name, or empty
    unsigned      pots;      // the PotBits (presets.h) the file sets
};

/** Read text (changed in place: comments and line ends cut) into t, which
 *  starts as Text(). problem, if not null, hears each line it can't read. */
void Parse(char* text, Text& t, void (*problem)(int line, const char* s, void* ctx), void* ctx);

/** p as a preset file, every key, with the sound by name (null or empty: none),
 *  into buf. Returns the length, or 0 if it didn't fit. */
size_t Format(const synth::Params& p, const char* sound, char* buf, size_t n);

/** Lower case, without spaces, into to: "Saw + Sub" matches "saw+sub". */
void Squash(char* to, const char* from, size_t n);

/** Whether name will do as a preset's name, which is its file's: 1..31
 *  printable ASCII characters that a FAT file name may hold, not starting or
 *  ending with a space or a dot, and without # or ; (a comment, in a
 *  preset file's sound line). */
bool ValidName(const char* name);
} // namespace presets
