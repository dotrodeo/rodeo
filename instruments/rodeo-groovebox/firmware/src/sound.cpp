// The tracks, mixed. See sound.h.
#include "sound.h"

#include "params.h"
#include "remote.h"
#include "synth.h"

namespace sound
{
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

synth::Engine engines[seq::kTracks];
float         track_l[kMaxFrames], track_r[kMaxFrames], send[kMaxFrames];

struct Out : seq::Output
{
    void NoteOn(int t, int note, int vel) override
    {
        engines[t].On(params::Synth(t), note, vel);
        remote::Queue((uint8_t)(0x90 | t), (uint8_t)note, (uint8_t)vel);
    }
    void NoteOff(int t, int note) override
    {
        engines[t].Off(note);
        remote::Queue((uint8_t)(0x80 | t), (uint8_t)note, 0);
    }
    void Clock() override { remote::Queue(0xF8); }
    void Start() override { remote::Queue(0xFA); }
    void Stop() override { remote::Queue(0xFC); }
} out;

int Chord(int note, int* notes)
{
    return seq::ChordNotes(params::Get(params::Id(seq::kChords, params::kChord)), note, notes);
}
} // namespace

void Init(float sample_rate)
{
    synth::Init(sample_rate);
    synth::fx::Init(sample_rate);
    for(int t = 0; t < seq::kTracks; t++)
        engines[t].Init(sample_rate, kFirstVoice[t], kVoiceCount[t]);
}

seq::Output* SeqOutput()
{
    return &out;
}

void Render(float* l, float* r, size_t frames)
{
    if(frames > kMaxFrames)
        frames = kMaxFrames;
    for(size_t i = 0; i < frames; i++)
        l[i] = r[i] = send[i] = 0.f;
    for(int t = 0; t < seq::kTracks; t++)
    {
        for(size_t i = 0; i < frames; i++)
            track_l[i] = track_r[i] = 0.f;
        engines[t].Process(params::Synth(t), track_l, track_r, frames);
        const params::TrackMix& m = params::Mix(t);
        float g  = m.level * kTrackGain[t] * kBusGain;
        float gl = g * 2.f * (1.f - m.pan), gr = g * 2.f * m.pan;
        float gs = g * m.send * 0.5f;
        for(size_t i = 0; i < frames; i++)
        {
            l[i] += track_l[i] * gl;
            r[i] += track_r[i] * gr;
            send[i] += (track_l[i] + track_r[i]) * gs;
        }
    }
    synth::fx::Process(params::Get(params::kFxType), params::Get(params::kFxTime) * 0.001f, send,
                       l, r, frames);
    float master = params::Get(params::kMaster) * 0.001f;
    master *= master * 1.6f; // the travel squared: 80 % is about unity
    for(size_t i = 0; i < frames; i++)
    {
        l[i] = synth::SoftClip(l[i] * master);
        r[i] = synth::SoftClip(r[i] * master);
    }
}

void KeyOn(int t, int note, int vel)
{
    if(t == seq::kChords)
    {
        int notes[3], n = Chord(note, notes);
        for(int i = 0; i < n; i++)
            engines[t].KeyOn(notes[i], vel);
    }
    else
        engines[t].KeyOn(note, vel);
}

void KeyOff(int t, int note)
{
    if(t == seq::kChords)
    {
        int notes[3], n = Chord(note, notes);
        for(int i = 0; i < n; i++)
            engines[t].KeyOff(notes[i]);
    }
    else
        engines[t].KeyOff(note);
}

void AllOff()
{
    for(auto& e : engines)
        e.KeyAllOff();
}

int Active()
{
    int n = 0;
    for(auto& e : engines)
        n += e.Active();
    return n;
}
} // namespace sound
