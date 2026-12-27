// rodeo-groovebox's sound on the host: the starter patterns (src/starter.h)
// through the sequencer, the four engines (src/synth.cpp, rodeo-demo's synth) and
// the mix (src/sound.cpp), with real DaisySP, in 16-frame blocks as on the board.
// The SD card's kit is stood in for by four made-up drum samples.
//
// Checks: the mix stays finite and out of the soft clip but for rare peaks; each
// track sounds on its own; a note goes out as MIDI for every note played; random
// settings never produce NaN; the audio inputs reach the mix as the mixer has them;
// what the card saves (store_text.cpp) reads back
// the same.
//
//   make test
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "params.h"
#include "samples.h"
#include "seq.h"
#include "insert.h"
#include "sound.h"
#include "starter.h"
#include "store.h"
#include "synth.h"

// ---- stand-ins for what the board has --------------------------------------------

namespace remote
{
int ons = 0, offs = 0, clocks = 0;
void Queue(uint8_t status, uint8_t, uint8_t d2)
{
    if((status & 0xF0) == 0x90 && d2 > 0)
        ons++;
    else if((status & 0xF0) == 0x80)
        offs++;
    else if(status == 0xF8)
        clocks++;
}
} // namespace remote

namespace samples
{
namespace
{
constexpr int      kLen = 24000; // half a second each
int16_t            data[4][kLen];
Sample             kit[4];
Sound              sound = {"test kit", true, 0, 4, true};

void Make()
{
    uint32_t rng = 1;
    auto     noise = [&]() {
        rng = rng * 1664525u + 1013904223u;
        return (int)(rng >> 16) / 32768.f - 1.f;
    };
    for(int i = 0; i < kLen; i++)
    {
        float t = i / 48000.f;
        // kick: a falling sine; snare: noise and a tone; hats: short and long noise
        data[0][i] = (int16_t)(30000 * expf(-t * 12) * sinf(2 * M_PI * (50 + 120 * expf(-t * 30)) * t));
        data[1][i] = (int16_t)(26000 * expf(-t * 18) * (0.6f * noise() + 0.4f * sinf(2 * M_PI * 190 * t)));
        data[2][i] = (int16_t)(20000 * expf(-t * 60) * noise());
        data[3][i] = (int16_t)(20000 * expf(-t * 8) * noise());
    }
    for(int k = 0; k < 4; k++)
        kit[k] = {data[k], kLen, 1, 1.f};
}
} // namespace

int Sounds()
{
    return 1;
}
const Sound& GetSound(int)
{
    return sound;
}
const Sample* ForNote(int, int note)
{
    int k = note - kKitFirstNote;
    return k >= 0 && k < 4 ? &kit[k] : nullptr;
}
Stats GetStats()
{
    return {};
}
const char* Root()
{
    return "0:/";
}
} // namespace samples

// ---- the test ---------------------------------------------------------------------

namespace
{
constexpr float  kRate  = 48000.f;
constexpr size_t kBlock = 16;

int failures = 0;
void Check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

struct Result
{
    double rms_db = -200, peak = 0, clipped = 0; // clipped: the share of samples above 0.9
    double bright_db = -200; // the RMS of the left's sample-to-sample change: the highs
    long   nonfinite = 0;
};

seq::Sequencer S;

Result Render(float seconds, int solo = -1)
{
    for(int t = 0; t < seq::kTracks; t++)
        S.SetMute(t, solo >= 0 && t != solo);
    S.Play();
    Result r;
    double sum = 0, dsum = 0;
    float  prev = 0.f;
    long   n = 0, over = 0;
    float  l[kBlock], rr[kBlock];
    long   blocks = (long)(seconds * kRate / kBlock);
    for(long b = 0; b < blocks; b++)
    {
        S.Advance(kBlock / kRate * S.bpm / 60.0);
        sound::Render(l, rr, kBlock);
        for(size_t i = 0; i < kBlock; i++)
        {
            if(std::isfinite(l[i]))
                dsum += (double)(l[i] - prev) * (l[i] - prev), prev = l[i];
            for(float x : {l[i], rr[i]})
            {
                if(!std::isfinite(x))
                {
                    r.nonfinite++;
                    continue;
                }
                sum += (double)x * x;
                n++;
                over += fabsf(x) > 0.9f;
                if(fabsf(x) > r.peak)
                    r.peak = fabsf(x);
            }
        }
    }
    S.Stop();
    S.Advance(0);
    for(int b = 0; b < 2 * (int)(kRate / kBlock); b++) // two seconds to ring out
    {
        S.Advance(kBlock / kRate * S.bpm / 60.0);
        sound::Render(l, rr, kBlock);
    }
    r.rms_db  = 10 * log10(sum / (n ? n : 1) + 1e-20);
    r.bright_db = 10 * log10(dsum / (n ? n / 2 : 1) + 1e-20);
    r.clipped = (double)over / (n ? n : 1);
    return r;
}

// The saved text: every parameter, pattern, note gate, the patterns playing and
// the mutes, out and back in the same
void TestStore()
{
    static seq::Sequencer a, b;
    a.Init(nullptr);
    starter::Load(a);
    seq::Step c;
    c.note = 60, c.more[0] = 64, c.more[1] = 67, c.gate = seq::kGateMax, c.gates[2] = 40, c.vels[1] = 30;
    a.SetStep(seq::kChords, 3, 5, c);
    seq::Step d;
    d.note = 0b10000001, d.gate = 3, d.gates[7] = 200;
    a.SetLength(seq::kDrums, 2, seq::kSteps); // four bars, a hit in the last
    a.SetStep(seq::kDrums, 2, 15, d);
    a.SetStep(seq::kDrums, 2, 62, d);
    for(int t = 0; t < seq::kTracks; t++) // and every pattern four bars, full: the most there is
        for(int k = 4; k < seq::kPatterns; k++)
        {
            a.SetLength(t, k, seq::kSteps);
            for(int i = 0; i < seq::kSteps; i++)
            {
                seq::Step f;
                f.note = t == seq::kDrums ? 255 : 100, f.vel = 127, f.gate = seq::kGateMax;
                f.more[0] = f.more[1] = 101;
                for(int l = 0; l < seq::kLanes; l++)
                    f.vels[l] = 127, f.gates[l] = seq::kGateMax;
                a.SetStep(t, k, i, f);
            }
        }
    a.SetLength(seq::kBass, 1, 12);
    a.Select(seq::kLead, 4);
    a.SetMute(seq::kChords, true);
    params::Set(params::kMeter, seq::k78);
    params::Set(params::Id(seq::kBass, params::kCutoff), 123);
    params::Set(params::Id(seq::kBass, params::kArpMode), seq::kArpUpDown);
    params::Set(params::ArpGateId(seq::kLead), seq::kArpGateLegato);
    params::Set(params::Id(seq::kLead, params::kOsc2), synth::kOsc2Pulse);
    params::Set(params::Osc2Id(seq::kLead, params::kOsc2Pitch), -12);
    params::Set(params::kMain, 1);
    params::Set(params::kStrip, 3);
    params::Set(params::InputId(1, params::kInLevel), 640);
    params::Set(params::InputId(1, params::kInPan), -20);
    static char text[96 * 1024];
    size_t n = store::Format(text, sizeof text, a);
    Check(n > 0 && n < sizeof text, "store: the text fits");
    Check(!strstr(text, "\nmain ") && !strstr(text, "\ntrack ") && !strstr(text, "\nstrip "), "store: where the panel is isn't saved");
    params::Set(params::kMeter, seq::k44);
    params::Set(params::Id(seq::kBass, params::kCutoff), 900);
    params::Set(params::Id(seq::kBass, params::kArpMode), seq::kArpOff);
    params::Set(params::ArpGateId(seq::kLead), 50);
    params::Set(params::Id(seq::kLead, params::kOsc2), synth::kOsc2Off);
    params::Set(params::Osc2Id(seq::kLead, params::kOsc2Pitch), 0);
    params::Set(params::InputId(1, params::kInLevel), 0);
    params::Set(params::InputId(1, params::kInPan), 100);
    b.Init(nullptr);
    store::Parse(text, b);
    Check(params::Get(params::InputId(1, params::kInLevel)) == 640 && params::Get(params::InputId(1, params::kInPan)) == -20
              && fabsf(params::InputMix(1).level - 0.4096f) < 1e-4f,
          "store: an input's level and pan back, and in the mix");
    bool same = true;
    for(int t = 0; t < seq::kTracks; t++)
        for(int k = 0; k < seq::kPatterns; k++)
        {
            const seq::Pattern &x = a.Get(t, k), &y = b.Get(t, k);
            same = same && x.len == y.len;
            for(int i = 0; i < seq::kSteps; i++)
            {
                const seq::Step &u = x.s[i], &v = y.s[i];
                if(u.note == 0 && v.note == 0)
                    continue;
                same = same && u.note == v.note && u.vel == v.vel && u.gate == v.gate && u.flags == v.flags
                       && !memcmp(u.more, v.more, sizeof u.more) && !memcmp(u.vels, v.vels, sizeof u.vels)
                       && !memcmp(u.gates, v.gates, sizeof u.gates);
            }
        }
    Check(same, "store: every pattern and step back the same, gates too");
    Check(b.PatternOf(seq::kLead) == 4 && b.Muted(seq::kChords) && !b.Muted(seq::kBass),
          "store: the patterns playing and the mutes back");
    Check(params::Get(params::kMeter) == seq::k78 && params::Get(params::Id(seq::kBass, params::kCutoff)) == 123,
          "store: the parameters back, the meter too");
    Check(params::Get(params::Id(seq::kBass, params::kArpMode)) == seq::kArpUpDown
              && params::Get(params::ArpGateId(seq::kLead)) == seq::kArpGateLegato,
          "store: the arpeggiators' settings back");
    Check(params::Get(params::Id(seq::kLead, params::kOsc2)) == synth::kOsc2Pulse
              && params::Get(params::Osc2Id(seq::kLead, params::kOsc2Pitch)) == -12
              && params::Synth(seq::kLead).osc2 == synth::kOsc2Pulse && params::Synth(seq::kLead).osc2_semi == -12.f,
          "store: the second oscillator back, and in the lead's sound");
    Check(!strcmp(params::PageName(seq::kLead, 5), "ARP") && params::PageParam(seq::kLead, 5, 3) == params::ArpGateId(seq::kLead)
              && !strcmp(params::PageName(seq::kChords, 4), "ARP")
              && params::PageParam(seq::kChords, 4, 3) == params::ArpGateId(seq::kChords)
              && params::PageParam(seq::kChords, 3, 3) == params::Id(seq::kChords, params::kChord),
          "params: the ARP page after OSC (and OSC 2), its gate the fourth slider");
    Check(params::Pages(seq::kBass) == 9 && params::Pages(seq::kChords) == 8 && params::Pages(seq::kDrums) == 6
              && !strcmp(params::PageName(seq::kBass, 4), "OSC 2")
              && params::PageParam(seq::kBass, 4, 0) == params::Id(seq::kBass, params::kOsc2)
              && params::PageParam(seq::kBass, 4, 3) == params::Osc2Id(seq::kBass, params::kOsc2Level)
              && !strcmp(params::PageName(seq::kBass, 8), "MIX") && !strcmp(params::PageName(seq::kChords, 7), "MIX")
              && params::PageParam(seq::kBass, 8, 3) == params::kFxTime,
          "params: bass and lead have an OSC 2 page after OSC, the chords don't");
    bool fenv = true;
    for(int t = 0; t < seq::kTracks; t++)
        fenv = fenv && !strcmp(params::PageName(t, 2), "FILTER ENV")
               && params::PageParam(t, 2, 0) == params::Id(t, params::kFAttack)
               && params::PageParam(t, 2, 3) == params::Id(t, params::kFRelease)
               && params::PageParam(t, 1, 2) == params::Id(t, params::kEnv);
    Check(fenv, "params: every track has a FILTER ENV page after FILTER, and an amount on FILTER");
    params::Set(params::kMain, 1);
    params::Set(params::kPage, 0);
    bool play = params::SliderNow(3) == params::kBars && params::Get(params::kBars) == 4;
    params::Set(params::kPage, 2);
    Check(play && !strcmp(params::PageNow(), "OUTPUT") && params::SliderNow(0) == params::kHdmi && params::SliderNow(1) == -1,
          "params: BARS on Main's PLAY, four to start; HDMI on OUTPUT, alone");
    params::Set(params::kPage, 0);
    params::Set(params::kMain, 0);
    {
        const rodeo::HostParam* tbl = params::Table();
        bool unique = true;
        for(int i = 0; i < params::Count(); i++)
            for(int j = i + 1; j < params::Count(); j++)
                unique = unique && tbl[i].id != tbl[j].id && strcmp(tbl[i].key, tbl[j].key);
        Check(unique && params::Count() > 128, "params: more than 128, every id and key once");
    }
    params::Set(params::Id(seq::kLead, params::kOsc2), synth::kOsc2Off);
    params::Set(params::Osc2Id(seq::kLead, params::kOsc2Pitch), 0);
    params::Set(params::Id(seq::kBass, params::kArpMode), seq::kArpOff);
    params::Set(params::kMain, 0);
    params::Set(params::kMeter, seq::k44);
}
// The audio inputs: a 1 kHz tone on one of them, the tracks silent, through the mix
struct Tone
{
    double l = 0, r = 0; // the RMS out, against the tone's
    float  jump = 0;     // the biggest step from one sample to the next
};
Tone RenderInput(int input, float seconds, float amp = 0.1f)
{
    static long at = 0;
    float  x[params::kInputs][kBlock] = {}, l[kBlock], r[kBlock];
    const float* in[params::kInputs];
    for(int i = 0; i < params::kInputs; i++)
        in[i] = x[i];
    Tone       out;
    static float prev = 0.f;
    long       n = 0;
    for(long b = 0; b < (long)(seconds * kRate / kBlock); b++)
    {
        for(size_t i = 0; i < kBlock; i++)
            x[input][i] = amp * sinf(2 * (float)M_PI * (at++ % 48) / 48.f);
        sound::Render(l, r, kBlock, in);
        for(size_t i = 0; i < kBlock; i++, n++)
        {
            out.l += (double)l[i] * l[i], out.r += (double)r[i] * r[i];
            out.jump = fmaxf(out.jump, fabsf(l[i] - prev));
            prev     = l[i];
        }
    }
    out.l = sqrt(2 * out.l / n) / amp, out.r = sqrt(2 * out.r / n) / amp;
    return out;
}

void TestInputs()
{
    using namespace params;
    Set(kMaster, 790); // 0.79 squared times 1.6: about unity
    bool quiet = true;
    RenderInput(0, 5.f); // what the last test left in the reverb rings out
    float peaks[sound::kMeters];
    sound::Meters(peaks);
    for(int i = 0; i < kInputs; i++)
    {
        Tone t = RenderInput(i, 0.1f);
        printf("      in %d down: %.5f of it comes out\n", i + 1, fmax(t.l, t.r));
        quiet = quiet && t.l < 0.001 && t.r < 0.001; // the tracks' own tails, at most
    }
    Check(quiet, "inputs: down to start with, silent");
    sound::Meters(peaks);
    Check(peaks[0] > 0.099f && peaks[0] < 0.101f && peaks[3] > 0.099f && peaks[kMasterStrip] < 0.001f,
          "meters: an input shows what comes in, its level down");
    sound::Meters(peaks);
    Check(peaks[0] == 0.f, "meters: from the last ask");

    bool sides = true;
    for(int i = 0; i < kInputs; i++)
    {
        Set(InputId(i, kInLevel), 707);
        RenderInput(i, 0.2f); // the level glides up
        Tone t = RenderInput(i, 0.1f);
        printf("      in %d at 71 %%: left %.2f, right %.2f\n", i + 1, t.l, t.r);
        double loud = i % 2 ? t.r : t.l, other = i % 2 ? t.l : t.r;
        sides = sides && loud > 0.9 && loud < 1.1 && other < 0.001;
        Set(InputId(i, kInPan), 0);
        RenderInput(i, 0.2f);
        t     = RenderInput(i, 0.1f);
        sides = sides && fabs(t.l - loud) < 0.02 && fabs(t.r - loud) < 0.02;
        Set(InputId(i, kInLevel), 0);
        RenderInput(i, 0.2f);
    }
    Check(sides, "inputs: 1 and 3 left, 2 and 4 right, at unity at 71 %; panned to the middle, both sides");

    Set(InputId(0, kInLevel), 707);
    RenderInput(0, 0.2f);
    Tone on = RenderInput(0, 0.1f);
    Set(InputId(0, kInMute), 1);
    Tone going = RenderInput(0, 0.2f), off = RenderInput(0, 0.1f);
    printf("      muted: %.5f; the biggest step %.4f playing, %.4f muting\n", off.l, on.jump, going.jump);
    Check(off.l < 0.001 && off.r < 0.001 && going.jump < on.jump * 1.2f, "inputs: a mute is silent, and doesn't click");
    Set(InputId(0, kInMute), 0);
    Set(InputId(0, kInSend), 1000);
    RenderInput(0, 0.5f);
    Set(InputId(0, kInLevel), 0);
    RenderInput(0, 0.05f);
    Tone tail = RenderInput(0, 0.1f, 0.0001f); // the reverb rings on, against a hundredth of the tone
    Check(tail.l * 0.0001 > 0.0005, "inputs: the send reaches the reverb");
    for(int i = 0; i < kInputs; i++)
        for(int o : {kInLevel, kInPan, kInSend, kInMute})
            Set(InputId(i, o), Find(InputId(i, o))->def);
    Set(kMaster, Find(kMaster)->def);
    RenderInput(0, 3.f);

    // The mixer's pages and strips
    Set(kMain, kOnMixer);
    Set(kPage, 1);
    Check(!strcmp(PageNow(), "PAN") && PagesNow() == 3 && SliderNow(2) == InputId(2, kInPan)
              && StripParam(kTrackStrip + 3, 2) == Id(seq::kChords, kSend) && StripParam(kMasterStrip, 0) == kMaster
              && StripParam(kMasterStrip, 1) == -1,
          "mixer: LEVEL, PAN and SEND over the inputs and the tracks; the master a level only");
    Set(kMain, kOnMain);
    bool own = Get(kPage) == 0;
    Set(kMain, kOnMixer);
    Check(own && Get(kPage) == 1, "mixer: it remembers its page, and Main its own");
    Set(kPage, 0);
    Set(kMain, kOnTrack);
}
} // namespace

int main()
{
    samples::Make();
    params::Init();
    sound::Init(kRate);
    S.Init(sound::SeqOutput());
    TestStore();
    params::Reset();
    starter::Load(S);

    Result all = Render(16.f); // eight bars
    printf("      the mix: %.1f dBFS RMS, peak %.2f, %.3f %% above 0.9\n", all.rms_db, all.peak,
           100 * all.clipped);
    Check(all.nonfinite == 0, "mix: finite");
    Check(all.rms_db > -26 && all.rms_db < -10, "mix: between -26 and -10 dBFS RMS");
    Check(all.clipped < 0.001, "mix: under 0.1 % of samples in the soft clip");
    Check(remote::ons > 0 && remote::ons == remote::offs, "MIDI out: every note on has its off");
    Check(remote::clocks >= 16 * 2 * 24, "MIDI out: clock, 24 a beat");

    for(int t = 0; t < seq::kTracks; t++)
    {
        Result r = Render(4.f, t);
        char   what[96];
        printf("      %s alone: %.1f dBFS RMS, peak %.2f\n", seq::TrackName(t), r.rms_db, r.peak);
        snprintf(what, sizeof what, "%s: sounds on its own, finite", seq::TrackName(t));
        Check(r.nonfinite == 0 && r.rms_db > -40, what);
    }

    // The second oscillator: on, the bass sounds different, finite and about as loud
    {
        Result off = Render(4.f, seq::kBass);
        params::Set(params::Id(seq::kBass, params::kOsc2), synth::kOsc2Square);
        params::Set(params::Osc2Id(seq::kBass, params::kOsc2Pitch), 7);
        params::Set(params::Osc2Id(seq::kBass, params::kOsc2Fine), 12);
        params::Set(params::Osc2Id(seq::kBass, params::kOsc2Level), 1000);
        Check(params::Synth(seq::kBass).osc2_semi > 7.11f && params::Synth(seq::kBass).osc2_semi < 7.13f
                  && params::Synth(seq::kBass).osc2_level == 1.f,
              "osc 2: its settings reach the bass's sound, from the drum track's block");
        Result on = Render(4.f, seq::kBass);
        printf("      bass, osc 2 off: %.1f dBFS RMS, peak %.2f; on (square, a fifth up, full): %.1f, peak %.2f\n",
               off.rms_db, off.peak, on.rms_db, on.peak);
        Check(on.nonfinite == 0 && fabs(on.rms_db - off.rms_db) > 0.05 && fabs(on.rms_db - off.rms_db) < 4,
              "osc 2: on, the bass changes, finite, within 4 dB");
        for(int w = params::kOsc2Pitch; w <= params::kOsc2Level; w++)
            params::Set(params::Osc2Id(seq::kBass, w), params::Find(params::Osc2Id(seq::kBass, w))->def);
        params::Set(params::Id(seq::kBass, params::kOsc2), synth::kOsc2Off);
    }

    // The filter envelope: held open, the bass is brighter, so louder through its filter
    {
        params::Set(params::Id(seq::kBass, params::kFDecay), 1);
        params::Set(params::Id(seq::kBass, params::kFSustain), 0);
        Result was = Render(4.f, seq::kBass);
        params::Set(params::Id(seq::kBass, params::kFSustain), 1000);
        params::Set(params::Id(seq::kBass, params::kFRelease), 2000);
        Check(params::Synth(seq::kBass).fsustain == 1.f && params::Synth(seq::kBass).frelease == 2.f,
              "filter envelope: its settings reach the bass's sound");
        Result open = Render(4.f, seq::kBass);
        printf("      bass, filter envelope sustain 0 %%: highs %.1f dB; 100 %%: %.1f dB\n", was.bright_db, open.bright_db);
        Check(open.nonfinite == 0 && open.bright_db > was.bright_db + 3, "filter envelope: sustained, the bass opens up");
        for(int o : {params::kFDecay, params::kFSustain, params::kFRelease})
            params::Set(params::Id(seq::kBass, o), params::Find(params::Id(seq::kBass, o))->def);
    }

    TestInputs();

    // The scope: the selected track's own output, from a rising zero crossing
    {
        params::Set(params::kTrack, seq::kBass);
        for(int t = 0; t < seq::kTracks; t++)
            S.SetMute(t, t != seq::kBass);
        S.Play();
        float l[kBlock], rr[kBlock];
        for(int b = 0; b < (int)(0.3f * kRate / kBlock); b++) // into the first bass note
        {
            S.Advance(kBlock / kRate * S.bpm / 60.0);
            sound::Render(l, rr, kBlock);
        }
        int pts[128], t = sound::Scope(pts, 128, 1024), peak = 0;
        for(int p : pts)
            peak = p > peak ? p : -p > peak ? -p : peak;
        Check(t == seq::kBass && peak > 50, "scope: the selected track's waveform");
        Check(pts[0] >= 0 && pts[0] < 200, "scope: starting at a rising zero crossing");
        S.Stop();
        S.Advance(0);
    }

    // The delay: an impulse comes back a beat later (1/4 at 120 BPM: 24000 samples)
    {
        insert::Settings d;
        d.type = insert::kDelay, d.a = 500, d.b = 0, d.mix = 1.f;
        std::vector<float> l(48000), r(48000);
        l[0] = r[0] = 1.f;
        // let the time glide to its setting first, on silence
        std::vector<float> zl(48000 * 2), zr(48000 * 2);
        for(size_t i = 0; i < zl.size(); i += kBlock)
            insert::Process(1, d, 120.f, &zl[i], &zr[i], kBlock);
        for(size_t i = 0; i < l.size(); i += kBlock)
            insert::Process(1, d, 120.f, &l[i], &r[i], kBlock);
        size_t at = 1;
        for(size_t i = 1; i < l.size(); i++)
            if(fabsf(l[i]) > fabsf(l[at]))
                at = i;
        Check(at >= 23990 && at <= 24010 && fabsf(l[at]) > 0.5f, "delay: a 1/4 echo a beat later");
        // Off, the line isn't written; back on, nothing stale comes out of it
        {
            insert::Settings off = d;
            off.type             = insert::kOff;
            std::vector<float> nl(4800, 0.5f), nr(4800, 0.5f), sl(48000), sr(48000);
            for(size_t i = 0; i < nl.size(); i += kBlock)
                insert::Process(1, off, 120.f, &nl[i], &nr[i], kBlock);
            float most = 0.f;
            for(size_t i = 0; i < sl.size(); i += kBlock)
                insert::Process(1, d, 120.f, &sl[i], &sr[i], kBlock);
            for(float x : sl)
                most = fabsf(x) > most ? fabsf(x) : most;
            Check(most == 0.f, "delay: back on, no stale echoes");
        }
        insert::Settings c;
        c.type = insert::kPhaser, c.a = 500, c.b = 700, c.mix = 0.5f;
        bool fine = true;
        for(size_t i = 0; i < l.size(); i += kBlock)
            insert::Process(2, c, 120.f, &l[i], &r[i], kBlock);
        c.type = insert::kChorus;
        for(size_t i = 0; i < l.size(); i += kBlock)
            insert::Process(3, c, 120.f, &l[i], &r[i], kBlock);
        for(float x : l)
            fine &= std::isfinite(x);
        Check(fine, "phaser and chorus: finite");
    }

    // Every parameter random, eight times over: nothing goes to NaN
    srand(3);
    long bad = 0;
    for(int round = 0; round < 8; round++)
    {
        for(int i = 0; i < params::Count(); i++)
        {
            const rodeo::HostParam& p = params::Table()[i];
            if(p.id == params::kSync)
                continue; // the clock stays internal: nothing sends pulses here
            params::Set(p.id, p.min + rand() % (params::Max(p.id) - p.min + 1));
        }
        S.bpm   = (float)params::Get(params::kTempo);
        S.swing = params::Get(params::kSwing) * 0.01f;
        S.chord = params::Get(params::Id(seq::kChords, params::kChord));
        bad += Render(2.f).nonfinite;
    }
    Check(bad == 0, "random settings: always finite");
    Check(synth::recoveries == 0, "random settings: no filter or effect needed resetting");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
