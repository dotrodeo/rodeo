// The tracks, mixed. See sound.h.
#include "sound.h"

#include <math.h>

#include "insert.h"
#include "lfo.h"
#include "params.h"
#include "remote.h"
#include "synth.h"

namespace sound
{
TrsOut trs_out;

namespace
{
constexpr size_t kMaxFrames = 64;
constexpr int    kFirstVoice[seq::kTracks] = {0, 3, 4, 5};
constexpr int    kVoiceCount[seq::kTracks] = {3, 1, 1, 3};

// One voice at full velocity reaches an engine's output at about unity. A
// three-voice track comes down as rodeo-demo's eight did (about 1/sqrt(n)), and
// the four tracks' sum by 0.8 (the render test: about -19 dBFS RMS, peaks near 0.8).
constexpr float kTrackGain[seq::kTracks] = {0.6f, 1.f, 1.f, 0.6f};
constexpr float kBusGain                 = 0.8f;
// An input at 71 % of its level's travel is at unity; at the top, 6 dB more, for a
// source quieter than line level
constexpr float kInputGain = 2.f;

synth::Engine engines[seq::kTracks];
lfo::Lfo      lfos[seq::kTracks];
float         lfo_now[seq::kTracks];
bool          shedding = false; // the effects are off: the CPU is nearly out

// The selected track's own output, before its level and pan: the screens' scope
constexpr uint32_t kScope = 2048; // 43 ms
float             scope[kScope];
volatile uint32_t scope_w = 0;
volatile int      scope_track = -1;
float         sample_rate = 48000.f;

// An input's gains glide to where the mixer has them (about 5 ms): it's a steady
// sound, so a mute or a level's jump would click
struct InputGains
{
    float l = 0.f, r = 0.f, send = 0.f;
};
InputGains input_gains[params::kInputs];
constexpr float kGlide = 0.065f; // of the way there every 16 samples

volatile float peaks[kMeters]; // the callback raises them, Meters() takes them

void Meter(int k, float x)
{
    if(x > peaks[k])
        peaks[k] = x;
}

float         track_l[kMaxFrames], track_r[kMaxFrames], send[kMaxFrames];

struct Out : seq::Output
{
    // As MIDI, over USB and out of the TRS jack
    void Send(uint8_t status, uint8_t d1 = 0, uint8_t d2 = 0)
    {
        remote::Queue(status, d1, d2);
        trs_out.Queue(status, d1, d2);
    }
    void NoteOn(int t, int note, int vel) override
    {
        engines[t].On(params::Synth(t), note, vel);
        Send((uint8_t)(0x90 | t), (uint8_t)note, (uint8_t)vel);
    }
    void NoteOff(int t, int note) override
    {
        engines[t].Off(note);
        Send((uint8_t)(0x80 | t), (uint8_t)note, 0);
    }
    void Clock() override { Send(0xF8); }
    void Start() override
    {
        for(auto& l : lfos) // the LFOs start their cycle with the pattern
            l.Reset();
        Send(0xFA);
    }
    void Stop() override { Send(0xFC); }
} out;

void MixInputs(const float* const* in, float* l, float* r, size_t frames)
{
    float share = frames == 16 ? kGlide : 1.f - powf(1.f - kGlide, frames / 16.f);
    for(int i = 0; i < params::kInputs; i++)
    {
        const params::TrackMix& m = params::InputMix(i);
        InputGains&             g = input_gains[i];
        const float*            x = in[i];
        float                   level = m.level * kInputGain;
        InputGains              to;
        to.l    = level * (m.pan > 0.5f ? 2.f * (1.f - m.pan) : 1.f); // a balance: the middle is full both sides
        to.r    = level * (m.pan < 0.5f ? 2.f * m.pan : 1.f);
        to.send = level * m.send;
        float peak = 0.f;
        for(size_t k = 0; k < frames; k++)
            peak = fmaxf(peak, fabsf(x[k]));
        Meter(i, peak);
        auto step = [share, frames](float from, float target) {
            float d = target - from;
            return (fabsf(d) < 1e-4f ? d : d * share) / frames; // the last of it at once, so off is off
        };
        float dl = step(g.l, to.l), dr = step(g.r, to.r), ds = step(g.send, to.send);
        if(g.l == 0.f && g.r == 0.f && g.send == 0.f && dl == 0.f && dr == 0.f && ds == 0.f)
            continue; // down
        for(size_t k = 0; k < frames; k++)
        {
            g.l += dl, g.r += dr, g.send += ds;
            l[k] += x[k] * g.l;
            r[k] += x[k] * g.r;
            send[k] += x[k] * g.send;
        }
        if(fabsf(to.l - g.l) < 1e-5f)
            g.l = to.l;
        if(fabsf(to.r - g.r) < 1e-5f)
            g.r = to.r;
        if(fabsf(to.send - g.send) < 1e-5f)
            g.send = to.send;
    }
}

} // namespace

rodeo::AudioProfile<kSections> prof;

const char* SectionName(int s)
{
    static const char* const kNames[kSections]
        = {"usb in", "sequencer", "drums",  "bass",   "lead", "chords", "drums fx",
           "bass fx", "lead fx",  "chords fx", "mix", "send fx", "out"};
    return s >= 0 && s < kSections ? kNames[s] : "?";
}

void Init(float rate)
{
    sample_rate = rate;
    synth::Init(sample_rate);
    synth::fx::Init(sample_rate);
    insert::Init(sample_rate);
    for(int t = 0; t < seq::kTracks; t++)
        engines[t].Init(sample_rate, kFirstVoice[t], kVoiceCount[t]);
}

seq::Output* SeqOutput()
{
    return &out;
}

void Render(float* l, float* r, size_t frames, const float* const* in)
{
    if(frames > kMaxFrames)
        frames = kMaxFrames;
    for(size_t i = 0; i < frames; i++)
        l[i] = r[i] = send[i] = 0.f;
    for(int t = 0; t < seq::kTracks; t++)
    {
        for(size_t i = 0; i < frames; i++)
            track_l[i] = track_r[i] = 0.f;
        // the track's LFO, once a block
        const params::LfoSettings& ls = params::Lfo(t);
        double beats = frames / sample_rate * params::Get(params::kTempo) / 60.0;
        float  x     = lfos[t].Advance(ls.shape, ls.rate, beats);
        lfo_now[t]   = x;
        float  amt   = ls.dest == lfo::kOff ? 0.f : x * ls.depth;
        synth::Mod mod;
        if(ls.dest == lfo::kCutoff)
            mod.cutoff_oct = 3.f * amt;
        else if(ls.dest == lfo::kPitch)
            mod.pitch_semi = 12.f * amt;
        engines[t].Process(params::Synth(t), track_l, track_r, frames, mod);
        prof.Mark(kEngine + t);
        if(!shedding)
            insert::Process(t, params::Insert(t), (float)params::Get(params::kTempo), track_l, track_r, frames);
        prof.Mark(kInsert + t);
        if(t == params::Get(params::kTrack))
        {
            uint32_t w = scope_w;
            for(size_t i = 0; i < frames; i++)
                scope[(w + i) % kScope] = 0.5f * (track_l[i] + track_r[i]);
            scope_track = t;
            scope_w     = w + (uint32_t)frames;
        }
        float peak = 0.f;
        for(size_t i = 0; i < frames; i++)
            peak = fmaxf(peak, fmaxf(fabsf(track_l[i]), fabsf(track_r[i])));
        Meter(params::kTrackStrip + t, peak * kTrackGain[t]);
        const params::TrackMix& m = params::Mix(t);
        float level = m.level;
        float pan   = m.pan;
        if(ls.dest == lfo::kLevel) // full at the top of the wave, down by the depth at the bottom
            level *= 1.f - ls.depth * (0.5f - 0.5f * x);
        else if(ls.dest == lfo::kPan)
        {
            pan += 0.5f * amt;
            pan = pan < 0.f ? 0.f : pan > 1.f ? 1.f : pan;
        }
        float g  = level * kTrackGain[t] * kBusGain;
        float gl = g * 2.f * (1.f - pan), gr = g * 2.f * pan;
        float gs = g * m.send * 0.5f;
        for(size_t i = 0; i < frames; i++)
        {
            l[i] += track_l[i] * gl;
            r[i] += track_r[i] * gr;
            send[i] += (track_l[i] + track_r[i]) * gs;
        }
        prof.Mark(kMix);
    }
    if(in)
        MixInputs(in, l, r, frames);
    prof.Mark(kMix);
    synth::fx::Process(params::Get(params::kFxType), params::Get(params::kFxTime) * 0.001f, send,
                       l, r, frames);
    prof.Mark(kBus);
    float master = params::Get(params::kMaster) * 0.001f;
    master *= master * 1.6f; // the travel squared: 80 % is about unity
    for(size_t i = 0; i < frames; i++)
    {
        float a = l[i] * master, b = r[i] * master;
        l[i]    = fabsf(a) < 64.f ? synth::SoftClip(a) : 0.f; // never NaN out of here
        r[i]    = fabsf(b) < 64.f ? synth::SoftClip(b) : 0.f;
        Meter(params::kMasterStrip, fabsf(l[i]));
        Meter(params::kMasterStrip + 1, fabsf(r[i]));
    }
    prof.Mark(kMix);
}

void Meters(float* out)
{
    for(int k = 0; k < kMeters; k++)
    {
        out[k]   = peaks[k];
        peaks[k] = 0.f;
    }
}

void KeyOn(int t, int note, int vel)
{
    engines[t].KeyOn(note, vel);
}

void KeyOff(int t, int note)
{
    engines[t].KeyOff(note);
}

void AllOff()
{
    for(auto& e : engines)
        e.KeyAllOff();
}

void Load(float cpu)
{
    // Past 95 % the audio callback starves the main loop and the Rodeo stops
    // answering (four DaisySP phasers did, 2026-12-05): the tracks' effects go
    // until the load is back under 80 %
    if(cpu > 0.95f)
        shedding = true;
    else if(cpu < 0.8f)
        shedding = false;
}

bool Shedding()
{
    return shedding;
}

int Scope(int* out, int n, int span)
{
    if(span > (int)kScope / 2)
        span = kScope / 2;
    uint32_t end = scope_w; // the newest sample
    // A rising zero crossing in the older half, so the window after it is whole:
    // the waveform holds still from one look to the next, as on a scope
    uint32_t start = end - kScope + 1, found = start;
    for(uint32_t i = start; i + span < end; i++)
        if(scope[i % kScope] <= 0.f && scope[(i + 1) % kScope] > 0.f)
        {
            found = i + 1;
            break;
        }
    for(int k = 0; k < n; k++)
    {
        float x = scope[(found + (uint32_t)((int64_t)k * span / n)) % kScope] * 1000.f;
        out[k]  = x > 1000.f ? 1000 : x < -1000.f ? -1000 : (int)lroundf(x);
    }
    return scope_track;
}

float LfoValue(int track)
{
    return lfo_now[track];
}

double LfoPhase(int track)
{
    return lfos[track].Phase();
}

int Active()
{
    int n = 0;
    for(auto& e : engines)
        n += e.Active();
    return n;
}
} // namespace sound
