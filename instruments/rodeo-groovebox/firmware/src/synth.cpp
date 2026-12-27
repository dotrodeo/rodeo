// The sound. See synth.h. The voice, the ladder and the FM shape are rodeo-demo's
// (instruments/rodeo-demo/firmware/src/synth.cpp), unchanged but for where their
// state lives.
#include "synth.h"

#include <math.h>
#include <string.h>
#include <new>
#include "daisysp.h"
#include "daisysp-lgpl.h"
#include "samples.h"
#include "daisy_seed.h" // DSY_SDRAM_BSS (tests/stub/ on the host)

using namespace daisysp;

namespace synth
{
namespace
{
constexpr size_t kControl = 8; // samples between filter updates

// A ladder low-pass: four one-pole stages with feedback, zero-delay (rodeo-demo's)
struct Ladder
{
    float s[4] = {};
    float G = 0.f, k = 0.f, drive = 1.f;
    bool  two_pole = false;

    void SetFreq(float fc, float rate)
    {
        float g = tanf((float)M_PI * fc / rate);
        G       = g / (1.f + g);
    }
    void SetRes(float res) { k = 4.f * res; }

    float Process(float x)
    {
        x *= drive;
        float b = 1.f - G, G2 = G * G, G4 = G2 * G2;
        float S  = G2 * G * b * s[0] + G2 * b * s[1] + G * b * s[2] + b * s[3];
        float in = x * (1.f + 0.5f * k);
        float y4 = (G4 * in + S) / (1.f + k * G4);
        float u  = SoftClip(in - k * y4);
        float y  = u, tap = 0.f;
        for(int i = 0; i < 4; i++)
        {
            float v = (y - s[i]) * G;
            y       = v + s[i];
            s[i]    = y + v;
            if(i == 1)
                tap = y;
        }
        return two_pole ? tap : y;
    }
};

constexpr int kSine = 512;
float         sine_table[kSine + 1];
float         tine_fall = 0.f;

inline float Sine(float phase)
{
    float x = phase * kSine;
    int   i = (int)x;
    return sine_table[i] + (x - i) * (sine_table[i + 1] - sine_table[i]);
}

inline float Wrap(float phase)
{
    phase -= (int)phase;
    return phase < 0.f ? phase + 1.f : phase;
}
} // namespace

struct Voice
{
    Oscillator osc[2], sub, osc2;
    Svf        filter;
    Ladder     ladder;
    Adsr       amp, fenv;

    int      note  = -1;
    float    level = 0.f;
    float    pan   = 0.5f;
    bool     gate  = false;
    bool     key   = false;
    uint32_t started = 0;
    bool     use_osc = false, use_sample = false;

    const samples::Sample* smp = nullptr;
    uint32_t pos  = 0;
    float    frac = 0.f;
    float    speed = 1.f, speed0 = 1.f; // now, and as the note started (before the LFO)
    bool     one_shot = false;

    float pitch = 0.f;
    float hp_x = 0.f, hp_y = 0.f;
    float ph[4] = {};
    float tine  = 0.f;
    float vel   = 0.f;
    float env[8] = {-1.f};

    void Init(float rate)
    {
        for(auto& o : osc)
            o.Init(rate);
        sub.Init(rate);
        sub.SetWaveform(Oscillator::WAVE_SIN);
        osc2.Init(rate);
        filter.Init(rate);
        filter.SetDrive(0.5f); // the SDK's fix for DaisySP's Svf going to NaN
        amp.Init(rate);
        fenv.Init(rate);
    }

    bool Active() const { return note >= 0; }

    // A filter that has blown up (NaN or runaway) is reset, and the voice stopped
    void Recover(float rate)
    {
        filter.Init(rate);
        filter.SetDrive(0.5f);
        ladder = Ladder();
        hp_x = hp_y = 0.f;
        note = -1, gate = false, key = false;
        use_sample = false, smp = nullptr;
    }

    bool SampleFrame(float& l, float& r)
    {
        if(!smp || pos + 1 >= smp->frames)
            return false;
        const int16_t* d = smp->data;
        float          a, b;
        if(smp->channels == 2)
        {
            a = d[2 * pos] + frac * (d[2 * pos + 2] - d[2 * pos]);
            b = d[2 * pos + 1] + frac * (d[2 * pos + 3] - d[2 * pos + 1]);
        }
        else
            a = b = d[pos] + frac * (d[pos + 1] - d[pos]);
        l = a * (1.f / 32768.f);
        r = b * (1.f / 32768.f);
        frac += speed;
        uint32_t whole = (uint32_t)frac;
        pos += whole;
        frac -= (float)whole;
        return true;
    }
};

volatile uint32_t recoveries = 0;
ResetInfo         last_reset = {-1, 0, 0, 0, 0, 0, 0, 0};
uint32_t          reset_by_engine[4];

namespace
{
Voice voices[kVoices];

void SetShape(Voice& v, int shape)
{
    static const uint8_t kWave[kShapes] = {
        Oscillator::WAVE_POLYBLEP_SAW, Oscillator::WAVE_POLYBLEP_SQUARE,
        Oscillator::WAVE_POLYBLEP_SQUARE, Oscillator::WAVE_POLYBLEP_TRI,
        Oscillator::WAVE_POLYBLEP_SAW, Oscillator::WAVE_POLYBLEP_SQUARE,
        Oscillator::WAVE_SIN,
    };
    for(auto& o : v.osc)
    {
        o.SetWaveform(kWave[shape]);
        o.SetPw(shape == kPulse ? 0.25f : 0.5f);
    }
}

void SetOsc2(Voice& v, int shape)
{
    static const uint8_t kWave[kOsc2Shapes] = {
        Oscillator::WAVE_SIN, // off: not played
        Oscillator::WAVE_POLYBLEP_SAW, Oscillator::WAVE_POLYBLEP_SQUARE,
        Oscillator::WAVE_POLYBLEP_SQUARE, Oscillator::WAVE_POLYBLEP_TRI,
        Oscillator::WAVE_SIN,
    };
    v.osc2.SetWaveform(kWave[shape]);
    v.osc2.SetPw(shape == kOsc2Pulse ? 0.25f : 0.5f);
}
} // namespace

const char* ShapeName(int shape)
{
    static const char* const kNames[kShapes]
        = {"saw", "square", "pulse", "triangle", "saw + sub", "square + sub", "fm"};
    return shape >= 0 && shape < kShapes ? kNames[shape] : "?";
}

void Init(float sample_rate)
{
    for(int i = 0; i <= kSine; i++)
        sine_table[i] = sinf(2.f * (float)M_PI * i / kSine);
    tine_fall = expf(-1.f / (0.04f * sample_rate));
    for(int i = 0; i < kVoices; i++)
    {
        voices[i].Init(sample_rate);
        voices[i].pan = i % 2 ? 0.4f : 0.6f;
    }
}

// ---- an engine -------------------------------------------------------------------

void Engine::Init(float sample_rate, int first, int n)
{
    engine_id_ = first == 0 ? 0 : first == 3 ? 1 : first == 4 ? 2 : 3; // the track, by its voices
    sr_ = sample_rate;
    v_  = &voices[first];
    n_  = n;
}

void Engine::KeyOn(int note, int velocity)
{
    if(velocity == 0)
        return KeyOff(note);
    if(q_head_ - q_tail_ >= kQueue)
        return;
    queue_[q_head_ % kQueue] = {Ev::On, (uint8_t)note, (uint8_t)velocity};
    __sync_synchronize();
    q_head_ = q_head_ + 1;
}

void Engine::KeyOff(int note)
{
    if(q_head_ - q_tail_ >= kQueue)
        return;
    queue_[q_head_ % kQueue] = {Ev::Off, (uint8_t)note, 0};
    __sync_synchronize();
    q_head_ = q_head_ + 1;
}

void Engine::KeyAllOff()
{
    if(q_head_ - q_tail_ >= kQueue)
        return;
    queue_[q_head_ % kQueue] = {Ev::AllOff, 0, 0};
    __sync_synchronize();
    q_head_ = q_head_ + 1;
}

int Engine::Active() const
{
    int k = 0;
    for(int i = 0; i < n_; i++)
        k += v_[i].Active();
    return k;
}

bool Engine::Mono(const Params& p) const
{
    return (p.mono || n_ == 1) && p.layer == Layer::Synth;
}

Voice* Engine::Allocate(int note)
{
    for(int i = 0; i < n_; i++)
        if(v_[i].note == note)
            return &v_[i];
    for(int i = 0; i < n_; i++)
        if(!v_[i].Active())
            return &v_[i];
    Voice* oldest = nullptr;
    for(int i = 0; i < n_; i++)
        if(!v_[i].gate && (!oldest || v_[i].started < oldest->started))
            oldest = &v_[i];
    if(oldest)
        return oldest;
    oldest = &v_[0];
    for(int i = 0; i < n_; i++)
        if(v_[i].started < oldest->started)
            oldest = &v_[i];
    return oldest;
}

void Engine::Forget(int note)
{
    int k = 0;
    for(int i = 0; i < n_held_; i++)
        if(held_[i] != note)
            held_[k++] = held_[i];
    n_held_ = k;
}

void Engine::MonoStart(int note, int velocity)
{
    Forget(note);
    if(n_held_ == 16)
        Forget(held_[0]);
    held_[n_held_++] = note;

    Voice& v      = v_[0];
    bool   legato = v.Active() && v.gate;
    if(note_count_ == 0 || !v.Active())
        v.pitch = note;
    v.note       = note;
    v.key        = true;
    v.gate       = true;
    v.use_osc    = true;
    v.use_sample = false;
    v.smp        = nullptr;
    if(legato)
        return;
    float vel = velocity / 127.f;
    v.vel     = vel;
    v.level   = 0.2f + 0.8f * vel * vel;
    v.started = ++note_count_;
    v.tine    = 0.35f * vel;
    for(auto& x : v.ph)
        x = 0.f;
    v.amp.Retrigger(false);
    v.fenv.Retrigger(false);
}

void Engine::Start(const Params& p, int note, int velocity)
{
    if(Mono(p))
        return MonoStart(note, velocity);

    bool want_osc    = p.layer != Layer::Sampler;
    bool want_sample = p.layer != Layer::Synth;
    const samples::Sample* smp = want_sample ? samples::ForNote(p.sound, note) : nullptr;
    if(!want_osc && !smp)
        return;

    Voice& v     = *Allocate(note);
    v.note       = note;
    v.key        = true;
    v.gate       = true;
    v.started    = ++note_count_;
    v.pitch      = note;
    float vel    = velocity / 127.f;
    v.vel        = vel;
    v.tine       = 0.35f * vel;
    for(auto& x : v.ph)
        x = 0.f;
    v.level      = 0.2f + 0.8f * vel * vel;
    v.use_osc    = want_osc;
    v.use_sample = smp != nullptr;
    v.smp        = smp;
    v.pos        = 0;
    v.frac       = 0.f;
    if(smp)
    {
        bool kit   = samples::GetSound(p.sound).kit;
        v.one_shot = kit;
        float from = kit ? p.tune : (float)(note - samples::kRootNote + 12 * p.octave);
        v.speed = v.speed0 = smp->speed * powf(2.f, from / 12.f);
    }
    v.amp.Retrigger(false);
    v.fenv.Retrigger(false);
}

void Engine::On(const Params& p, int note, int velocity)
{
    Take(p); // keys queued before this, first
    if(velocity > 0)
        Start(p, note, velocity);
    else
        Off(note);
}

void Engine::Off(int note)
{
    if(in_mono_)
    {
        Forget(note);
        Voice& v = v_[0];
        if(v.note != note || !v.key)
            return;
        if(n_held_ > 0)
            v.note = held_[n_held_ - 1];
        else
        {
            v.key  = false;
            v.gate = false;
        }
        return;
    }
    for(int i = 0; i < n_; i++)
        if(v_[i].note == note && v_[i].key)
        {
            v_[i].key  = false;
            v_[i].gate = false;
        }
}

void Engine::AllOff()
{
    n_held_ = 0;
    for(int i = 0; i < n_; i++)
    {
        v_[i].key  = false;
        v_[i].gate = false;
    }
}

void Engine::DropSamples()
{
    for(int i = 0; i < n_; i++)
    {
        Voice& v     = v_[i];
        v.use_sample = false;
        v.smp        = nullptr;
        if(!v.use_osc)
            v.gate = false, v.note = -1;
    }
}

void Engine::Take(const Params& p)
{
    if(Mono(p) != in_mono_)
    {
        in_mono_ = Mono(p);
        AllOff();
    }
    while(q_tail_ != q_head_)
    {
        __sync_synchronize();
        Event e = queue_[q_tail_ % kQueue];
        q_tail_ = q_tail_ + 1;
        switch(e.type)
        {
            case Ev::On: Start(p, e.note, e.velocity); break;
            case Ev::Off: Off(e.note); break;
            case Ev::AllOff: AllOff(); break;
        }
    }
}

void Engine::Process(const Params& p, float* left, float* right, size_t frames, const Mod& mod)
{
    Take(p);

    float block = frames / sr_;
    lfo_phase_ += 0.35f * block;
    vib_phase_ += 5.5f * block;
    lfo_phase_ -= floorf(lfo_phase_);
    vib_phase_ -= floorf(vib_phase_);
    float lfo_oct  = p.lfo ? 1.5f * (fabsf(2.f * lfo_phase_ - 1.f) * 2.f - 1.f) : 0.f;
    float vib_semi = p.lfo ? 0.08f * sinf(2.f * (float)M_PI * vib_phase_) : 0.f;
    float cutoff   = 20.f * powf(2.f, p.cutoff * 10.f + lfo_oct + mod.cutoff_oct);
    float speed_by = mod.pitch_semi != 0.f ? powf(2.f, mod.pitch_semi / 12.f) : 1.f;
    float res      = p.resonance * 0.9f;
    bool  fm       = p.shape == kFm;
    float env_oct  = fm ? 0.f : p.env_amount * 5.f;
    bool  sub      = p.shape == kSawSub || p.shape == kSquareSub;
    bool  ladder   = p.filter != Filter::Svf;
    bool  open     = p.cutoff >= 0.99f && p.resonance < 0.02f && p.env_amount <= 0.f && p.drive <= 0.f
                && mod.cutoff_oct == 0.f;
    float drive    = 1.f + 6.f * p.drive;
    float drive_out  = 1.f / (1.f + 1.5f * p.drive);
    float ladder_out = 1.f / (1.f + 2.5f * p.drive);
    float hp_a     = p.hpf > 0.f ? expf(-2.f * (float)M_PI * p.hpf / sr_) : 0.f;
    float glide    = p.glide > 0.f ? expf(-block / p.glide) : 0.f;
    float body_idx = p.env_amount * 0.6f;
    float det_up   = powf(2.f, p.detune / 24.f), det_down = 1.f / det_up; // once a block, not a voice
    bool  osc2     = p.osc2 > kOsc2Off && p.osc2 < kOsc2Shapes && p.layer != Layer::Sampler;
    float osc2_by  = osc2 ? powf(2.f, p.osc2_semi / 12.f) : 1.f;
    // The second oscillator adds to the first, as loud at the top of its level;
    // the two come down together so a voice keeps about its loudness (the RMS
    // of two unrelated waves)
    float osc1_gain = 1.f / sqrtf(1.f + p.osc2_level * p.osc2_level);
    float osc2_gain = p.osc2_level * osc1_gain;
    const float env[8] = {p.attack, p.decay, p.sustain, p.release,
                          p.fattack < 0.f ? p.attack : p.fattack, p.fdecay, p.fsustain,
                          p.frelease < 0.f ? p.release : p.frelease};

    for(int k = 0; k < n_; k++)
    {
        Voice& v = v_[k];
        if(!v.Active())
            continue;
        SetShape(v, p.shape);
        if(osc2)
            SetOsc2(v, p.osc2);
        if(memcmp(v.env, env, sizeof env))
        {
            memcpy(v.env, env, sizeof env);
            v.amp.SetTime(ADSR_SEG_ATTACK, env[0]);
            v.amp.SetTime(ADSR_SEG_DECAY, env[1]);
            v.amp.SetSustainLevel(env[2]);
            v.amp.SetTime(ADSR_SEG_RELEASE, env[3]);
            v.fenv.SetTime(ADSR_SEG_ATTACK, env[4]);
            v.fenv.SetTime(ADSR_SEG_DECAY, env[5]);
            v.fenv.SetSustainLevel(env[6]);
            v.fenv.SetTime(ADSR_SEG_RELEASE, env[7]);
        }
        if(ladder)
        {
            v.ladder.two_pole = p.filter == Filter::Ladder12;
            v.ladder.SetRes(p.resonance * 1.05f);
            v.ladder.drive = 1.f + 3.f * p.drive;
        }
        else
            v.filter.SetRes(res);

        v.pitch    = v.note + (v.pitch - v.note) * glide;
        float note = v.pitch + 12.f * p.octave + vib_semi + mod.pitch_semi;
        v.speed    = v.speed0 * speed_by;
        float f    = mtof(note);
        float f0 = f * det_down, f1 = f * det_up;
        v.osc[0].SetFreq(f0);
        v.osc[1].SetFreq(f1);
        v.sub.SetFreq(f * 0.5f);
        if(osc2)
            v.osc2.SetFreq(f * osc2_by);
        float key_oct = p.keytrack * (v.pitch - 60.f) / 12.f;
        float d0 = f0 / sr_, d1 = f1 / sr_, bidx = body_idx * v.vel;
        float gl = v.level * (1.f - v.pan) * 2.f, gr = v.level * v.pan * 2.f;

        for(size_t i = 0; i < frames; i++)
        {
            float fe = v.fenv.Process(v.gate);
            float l = 0.f, r = 0.f;
            if(v.use_osc && fm)
            {
                float body = Sine(Wrap(v.ph[0] + bidx * fe * Sine(v.ph[1])));
                float tine = Sine(Wrap(v.ph[2] + v.tine * Sine(v.ph[3])));
                v.tine *= tine_fall;
                v.ph[0] = Wrap(v.ph[0] + d0);
                v.ph[1] = Wrap(v.ph[1] + d0);
                v.ph[2] = Wrap(v.ph[2] + d1);
                v.ph[3] = Wrap(v.ph[3] + 14.f * d1);
                l = r = 0.35f * body + 0.15f * tine;
            }
            else if(v.use_osc)
            {
                float o = 0.5f * (v.osc[0].Process() + v.osc[1].Process());
                if(sub)
                    o = 0.7f * o + 0.5f * v.sub.Process();
                l = r = o;
            }
            if(v.use_osc && osc2)
            {
                float o2 = v.osc2.Process();
                l = l * osc1_gain + o2 * osc2_gain;
                r = r * osc1_gain + o2 * osc2_gain;
            }
            if(v.use_sample)
            {
                float sl, sr2;
                if(v.SampleFrame(sl, sr2))
                {
                    l += sl;
                    r += sr2;
                }
                else
                {
                    v.use_sample = false;
                    if(!v.use_osc)
                        v.gate = false, v.note = -1;
                }
                if(v.one_shot && !v.use_osc)
                    v.gate = v.use_sample; // a kit hit holds until its sample ends
            }
            if(!v.Active())
                break;

            if(i % kControl == 0)
            {
                float fc = cutoff * powf(2.f, env_oct * fe + key_oct);
                // DaisySP's state-variable filter ran away on the Rodeo near the
                // top (the drums' samples, cutoff all but open, resonance 0;
                // 2026-12-02): it stops at 12 kHz. The ladder is stable anywhere.
                float top = ladder ? 18000.f : 12000.f;
                fc        = fc < top ? fc : top;
                if(ladder)
                    v.ladder.SetFreq(fc, sr_);
                else
                    v.filter.SetFreq(fc);
            }
            float mid = 0.5f * (l + r), side = 0.5f * (l - r);
            if(hp_a > 0.f)
            {
                v.hp_y = hp_a * (v.hp_y + mid - v.hp_x);
                v.hp_x = mid;
                mid    = v.hp_y;
            }
            float lp;
            if(open) // fully open, no resonance: no filter at all
                lp = mid;
            else if(ladder)
                lp = v.ladder.Process(mid) * ladder_out;
            else
            {
                v.filter.Process(p.drive > 0.f ? SoftClip(mid * drive) * drive_out : mid);
                lp = v.filter.Low();
            }
            float a = v.amp.Process(v.gate);
            float m = lp * a;
            float s = side * a;
            if(!(fabsf(m) < 64.f) || !(fabsf(s) < 64.f)) // NaN, or running away
            {
                last_reset = {engine_id_, v.note, m == m ? 1 : 0, (int)ladder, v.use_sample ? 1 : 0,
                              (int)lroundf(p.cutoff * 1000), (int)lroundf(p.resonance * 1000),
                              (int)lroundf(p.drive * 1000)};
                reset_by_engine[engine_id_ & 3]++;
                v.Recover(sr_);
                recoveries++;
                break;
            }
            left[i] += (m + s) * gl;
            right[i] += (m - s) * gr;
        }
        if(v.Active() && !v.amp.IsRunning())
            v.note = -1;
    }
}

// ---- the effects -------------------------------------------------------------------

namespace fx
{
namespace
{
// In the SDRAM: ReverbSc's delay lines are about 400 KB
alignas(ReverbSc) uint8_t reverb_mem[sizeof(ReverbSc)] DSY_SDRAM_BSS;
alignas(Chorus) uint8_t   chorus_mem[sizeof(Chorus)] DSY_SDRAM_BSS;
ReverbSc*                 reverb = nullptr;
Chorus*                   chorus = nullptr;
float                     last_time = -1.f;
float                     sr_fx     = 48000.f;
} // namespace

const char* TypeName(int type)
{
    static const char* const kNames[] = {"chorus", "reverb", "both"};
    return type >= 0 && type < 3 ? kNames[type] : "?";
}

void Init(float sr)
{
    sr_fx     = sr;
    last_time = -1.f; // Process() sets the reverb's time again
    chorus    = new(chorus_mem) Chorus;
    chorus->Init(sr);
    chorus->SetLfoFreq(0.33f, 0.4f);
    chorus->SetLfoDepth(0.6f);
    chorus->SetDelayMs(9.f, 12.f);
    chorus->SetFeedback(0.1f);
    reverb = new(reverb_mem) ReverbSc;
    reverb->Init(sr);
    reverb->SetFeedback(0.86f);
    reverb->SetLpFreq(9000.f);
}

void Process(int type, float time, const float* send, float* left, float* right, size_t frames)
{
    if(time != last_time)
    {
        last_time = time; // 0..1: a short room to a long hall
        reverb->SetFeedback(0.7f + 0.27f * time);
    }
    bool use_chorus = type != kReverb, use_reverb = type != kChorus;
    bool bad        = false;
    for(size_t i = 0; i < frames; i++)
    {
        float x = send[i], l = 0.f, r = 0.f;
        if(!(fabsf(x) < 64.f))
            x = 0.f; // one bad sample would stay in the reverb's delay lines for ever
        if(use_chorus)
        {
            chorus->Process(x);
            l += chorus->GetLeft();
            r += chorus->GetRight();
        }
        if(use_reverb)
        {
            float wl, wr;
            reverb->Process(x, x, &wl, &wr);
            l += wl;
            r += wr;
        }
        if(!(fabsf(l) < 64.f) || !(fabsf(r) < 64.f))
        {
            bad = true;
            continue;
        }
        left[i] += l;
        right[i] += r;
    }
    if(bad) // clear the effects' state: a glitch now, rather than silence for ever
    {
        Init(sr_fx);
        recoveries++;
    }
}
} // namespace fx
} // namespace synth
