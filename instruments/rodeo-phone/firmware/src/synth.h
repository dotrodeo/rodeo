// The sound: eight voices of a small subtractive synth, a chorus and a reverb.
// Copied from rodeo-demo (2026-11-29) without its sampler.
//
// A voice is two oscillators (and a sub an octave down, for the shapes that have
// one) or an FM pair, through a resonant low-pass with its own envelope, then an
// amp envelope. The low-pass is a 12 dB state-variable filter, or a ladder at 24
// or 12 dB with drive for the heavier sounds; an optional high-pass goes before
// it. The synth can be monophonic, with glide.
//
// Threading: notes arrive in the main loop (MIDI) and sound in the audio
// interrupt. NoteOn() and friends only queue an event; Process() takes them at
// the start of each block. Params are plain values the main loop writes and
// Process() reads once a block.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace synth
{
constexpr int kVoices = 8;

enum class Filter : uint8_t
{
    Svf,      // 12 dB state-variable
    Ladder,   // 24 dB ladder
    Ladder12, // the ladder's 12 dB tap: rawer, and it screams at the top
};

enum class Fx : uint8_t
{
    Chorus,
    Reverb,
    Both,
};

/** The synth's waveforms, chosen on E1 while the synth is playing. */
enum Shape : uint8_t
{
    kSaw,
    kSquare,
    kPulse,
    kTriangle,
    kSawSub,
    kSquareSub,
    kFm,       // two sine pairs, FM: a body whose brightness is the filter
               // envelope (pot 3) and a short bright tine; velocity drives both
    kShapes,
};
const char* ShapeName(int shape);

struct Params
{
    int   shape     = kSaw;
    float detune    = 0.08f; // semitones between the two oscillators
    int   octave    = 0;    // -2..2
    float attack    = 0.005f; // seconds
    float release   = 0.3f;   // seconds
    float cutoff    = 0.6f;   // 0..1, exponential 20 Hz..20 kHz
    float resonance = 0.2f;   // 0..1
    float env_amount = 0.3f;  // 0..1: up to 5 octaves of filter envelope
    bool  lfo       = false;  // a slow filter sweep and a touch of vibrato

    // Set by presets, MIDI, and the second pot and encoder banks (panel.h)
    float decay      = 0.2f;  // amp envelope, seconds
    float sustain    = 0.85f; // 0..1
    float fattack    = -1.f;  // filter envelope, seconds; below 0 it follows attack
    float fdecay     = 0.4f;
    float fsustain   = 0.25f;
    Filter filter    = Filter::Svf;
    float drive      = 0.f;   // 0..1, into the low-pass
    float hpf        = 0.f;   // high-pass corner, Hz; 0 for none
    float keytrack   = 0.f;   // 0..1: how far the cutoff follows the key, from middle C
    bool  mono       = false; // one voice, last key wins, legato
    float glide      = 0.f;   // seconds, in mono
    Fx    fx        = Fx::Both;
    float fx_mix    = 0.f;    // 0..1: off, since the phone is the effects unit
};

void Init(float sample_rate);

void NoteOn(int note, int velocity);
void NoteOff(int note);
void Sustain(bool down);
void PitchBend(float semitones);
void AllNotesOff();

/** One block of the stereo mix, the parameters as they stand. From the audio callback. */
void Process(const Params& p, float* left, float* right, size_t frames);

/** Voices sounding now, for the panel's LED. */
int Active();
} // namespace synth
