// The sound: rodeo-demo's synth and sampler (instruments/rodeo-demo), split into
// one engine per track, and its chorus and reverb as a send the tracks share.
//
// An engine is some of the eight voices with parameters of its own: the drum
// track's plays a kit from the SD card, the other three the synth. A voice is two
// detuned oscillators (and a sub an octave down, for the shapes that have one),
// an FM pair, or a sample; then, if it's on, a second oscillator of its own shape
// and pitch (bass and lead), through a resonant low-pass with its own envelope, then an
// amp envelope. rodeo-demo's synth.h says more; what changed here is only that
// what was global is an Engine's, and the effects are the Fx bus's.
//
// Threading: the audio callback owns the engines. Notes from the main loop (keys
// played live) go through Key*(), which only queue; the sequencer runs inside
// the audio callback and calls On() and Off() directly, before Process().
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace synth
{
constexpr int kVoices = 8; // in all, shared out between the engines

enum class Layer : uint8_t
{
    Synth,
    Sampler,
    Both,
};

enum class Filter : uint8_t
{
    Svf,      // 12 dB state-variable
    Ladder,   // 24 dB ladder
    Ladder12, // the ladder's 12 dB tap
};

enum Shape : uint8_t
{
    kSaw,
    kSquare,
    kPulse,
    kTriangle,
    kSawSub,
    kSquareSub,
    kFm,
    kShapes,
};
const char* ShapeName(int shape);

/** The second oscillator's shapes (bass and lead): off, or one of these, on top
 *  of the first's (the shape above, the detuned pair and its sub). */
enum Osc2Shape : uint8_t
{
    kOsc2Off,
    kOsc2Saw,
    kOsc2Square,
    kOsc2Pulse,
    kOsc2Triangle,
    kOsc2Sine,
    kOsc2Shapes,
};

struct Params
{
    Layer layer      = Layer::Synth;
    int   shape      = kSaw;
    int   sound      = 0;      // the sample library's sound, for the sampler layer
    float detune     = 0.08f;  // semitones between the two oscillators
    int   octave     = 0;      // -2..2
    float attack     = 0.005f; // seconds
    float decay      = 0.2f;
    float sustain    = 0.85f;  // 0..1
    float release    = 0.3f;
    float cutoff     = 0.6f;   // 0..1, exponential 20 Hz..20 kHz
    float resonance  = 0.2f;   // 0..1
    float env_amount = 0.3f;   // 0..1: up to 5 octaves of filter envelope
    float fattack    = -1.f;   // filter envelope; below 0 it follows attack
    float fdecay     = 0.4f;
    float fsustain   = 0.25f;
    float frelease   = -1.f;   // below 0 it follows release
    Filter filter    = Filter::Svf;
    float drive      = 0.f;
    float hpf        = 0.f;    // Hz; 0 for none
    float keytrack   = 0.f;
    bool  mono       = false;  // one voice, last key wins, legato
    float glide      = 0.f;    // seconds, in mono
    bool  lfo        = false;
    float tune       = 0.f;    // semitones, a kit's samples (the drum track)
    int   osc2       = kOsc2Off; // the second oscillator: Osc2Shape
    float osc2_semi  = 0.f;    // its pitch from the first's, in semitones (and cents)
    float osc2_level = 0.5f;   // 0..1, mixed in with the first
};

struct Voice; // synth.cpp

/** What a track's LFO does to its engine this block (sound.cpp). */
struct Mod
{
    float cutoff_oct = 0.f; // added to the cutoff, in octaves
    float pitch_semi = 0.f; // added to every note, a sample's speed too
};

class Engine
{
  public:
    /** `voices` of the eight, from `first`. */
    void Init(float sample_rate, int first, int voices);

    // From the main loop: queued for the next block
    void KeyOn(int note, int velocity);
    void KeyOff(int note);
    void KeyAllOff();

    // From the audio callback, before Process()
    void On(const Params& p, int note, int velocity);
    void Off(int note);
    void AllOff();

    /** Add one block of this engine into left and right, at about unity for one
     *  voice. From the audio callback. */
    void Process(const Params& p, float* left, float* right, size_t frames, const Mod& mod = Mod());

    /** Silence every voice playing a sample: before the library is rewritten. */
    void DropSamples();

    int Active() const;

  private:
    enum class Ev : uint8_t
    {
        On,
        Off,
        AllOff,
    };
    struct Event
    {
        Ev      type;
        uint8_t note, velocity;
    };
    static constexpr uint32_t kQueue = 32;

    void   Take(const Params& p);
    void   Start(const Params& p, int note, int velocity);
    void   MonoStart(int note, int velocity);
    void   Forget(int note);
    Voice* Allocate(int note);
    bool   Mono(const Params& p) const;

    float    sr_ = 48000.f;
    int      engine_id_ = 0;
    Voice*   v_  = nullptr;
    int      n_  = 0;
    uint32_t note_count_ = 0;
    int      held_[16];
    int      n_held_  = 0;
    bool     in_mono_ = false;
    float    lfo_phase_ = 0.f, vib_phase_ = 0.f;

    Event             queue_[kQueue];
    volatile uint32_t q_head_ = 0, q_tail_ = 0;
};

/** The chorus and reverb, on a send from every track. */
namespace fx
{
enum Type : uint8_t
{
    kChorus,
    kReverb,
    kBoth,
};
const char* TypeName(int type);

void Init(float sample_rate);
/** The send's return, added into left and right: `send` is the tracks' sends
 *  summed, mono. From the audio callback. */
void Process(int type, float time, const float* send, float* left, float* right, size_t frames);
} // namespace fx

void Init(float sample_rate); // the tables every engine shares

/** How many times a voice's filter or the effects blew up (NaN, or running away)
 *  and were reset. Each was heard as a glitch; before 2026-12-02 one stuck the
 *  reverb at NaN and silenced the outputs for good. */
extern volatile uint32_t recoveries;
/** The last reset, for finding out why: the track, the note, whether it was a
 *  runaway (1) or NaN (0), the filter (Filter), a sample playing, and the
 *  track's cutoff, resonance and drive in per mille. */
struct ResetInfo
{
    int track, note, runaway, filter, sample, cutoff, res, drive;
};
extern ResetInfo last_reset;
extern uint32_t  reset_by_engine[4];

inline float SoftClip(float x)
{
    if(x > 3.f)
        return 1.f;
    if(x < -3.f)
        return -1.f;
    return x * (27.f + x * x) / (27.f + 9.f * x * x);
}
} // namespace synth
