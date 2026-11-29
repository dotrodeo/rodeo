// rodeo-demo's synth on the host: the real synth.cpp, the real DaisySP, a dense
// part through it, and the output measured. Guards three things that went wrong
// on the board (2026-11-28):
//
//   Headroom   eight voices and a full-scale drum kit summed to several times
//              full scale, and the final soft clip flattened most of a dense
//              sequence: it sounded crushed.
//   Stability  DaisySP's Svf, left at its default drive, went to NaN at a high
//              cutoff with resonance and filter envelope, and stayed dead.
//   Levels     the ladder's drive raised the level up to 10 dB; a mono patch,
//              one voice, sat under the eight-voice headroom.
//
//   make test
//
// Each render runs in a child process: a voice whose filter went to NaN stays
// that way, and the synth's state is global.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>
#include "synth.h"

using synth::Params;

namespace
{
struct Result
{
    double rms_db    = 0; // dBFS, over both channels
    double peak      = 0;
    double over90    = 0; // share of samples at or above 0.9, the soft clip's top
    long   nonfinite = 0;
};

struct Ev
{
    double t;
    int    note, vel;
};

// 140 BPM: a four-note chord held each half bar, a bass on every eighth, a
// sixteenth arpeggio above, and with `drums` a kit (kick, hats, snare): up to
// eight voices at once, like the editor's sequences.
Result Render(const Params& p, int vel, bool drums, int bars)
{
    const float  sr = 48000.f;
    const size_t blk = 48;
    synth::Init(sr);
    const double     beat = 60.0 / 140;
    std::vector<Ev>  on, off;
    const int        chords[4][4] = {{48, 55, 60, 64}, {45, 52, 57, 60}, {41, 48, 53, 57}, {43, 50, 55, 59}};
    auto note = [&](double t, int n, double len) {
        on.push_back({t, n, vel});
        off.push_back({t + len, n, 0});
    };
    for(int bar = 0; bar < bars; bar++)
        for(int half = 0; half < 2; half++)
        {
            double     t0 = (bar * 4 + half * 2) * beat;
            const int* c  = chords[(bar * 2 + half) % 4];
            for(int k = 0; k < 4; k++)
                note(t0, c[k], 2 * beat - 0.01);
            for(int e = 0; e < 4; e++)
                note(t0 + e * beat / 2, c[0] - 12, beat / 2 - 0.01);
            for(int s = 0; s < 8; s++)
                note(t0 + s * beat / 4, c[s % 4] + 12, beat / 4 - 0.01);
            if(drums)
                for(int e = 0; e < 4; e++)
                {
                    note(t0 + e * beat / 2, e == 0 ? 36 : e == 2 ? 38 : 42, 0.05);
                    note(t0 + e * beat / 2 + beat / 4, 44, 0.05);
                }
        }
    auto by_t = [](const Ev& a, const Ev& b) { return a.t < b.t; };
    std::stable_sort(on.begin(), on.end(), by_t);
    std::stable_sort(off.begin(), off.end(), by_t);

    std::vector<float> L(blk), R(blk);
    size_t             i_on = 0, i_off = 0, n = 0, n90 = 0;
    Result             r;
    double             sum2 = 0, end = bars * 4 * beat + 1.0;
    for(double t = 0; t < end; t += blk / sr)
    {
        while(i_off < off.size() && off[i_off].t <= t)
            synth::NoteOff(off[i_off++].note);
        while(i_on < on.size() && on[i_on].t <= t)
        {
            synth::NoteOn(on[i_on].note, on[i_on].vel);
            i_on++;
        }
        std::fill(L.begin(), L.end(), 0.f);
        std::fill(R.begin(), R.end(), 0.f);
        synth::Process(p, L.data(), R.data(), blk);
        if(t < 0.5) // the first chord's attack
            continue;
        for(size_t i = 0; i < blk; i++)
            for(float x : {L[i], R[i]})
            {
                if(!std::isfinite(x))
                {
                    r.nonfinite++;
                    continue;
                }
                double a = fabs(x);
                n++;
                sum2 += x * x;
                r.peak = std::max(r.peak, a);
                n90 += a >= 0.9;
            }
    }
    r.rms_db = n ? 10 * log10(sum2 / n + 1e-30) : -999;
    r.over90 = n ? (double)n90 / n : 0;
    return r;
}

// Render in a child process, so one setting's state can't reach the next.
Result Isolated(const Params& p, int vel, bool drums, int bars)
{
    int fd[2];
    if(pipe(fd))
        abort();
    pid_t pid = fork();
    if(pid == 0)
    {
        Result r = Render(p, vel, drums, bars);
        if(write(fd[1], &r, sizeof r) != (ssize_t)sizeof r)
            _exit(1);
        _exit(0);
    }
    close(fd[1]);
    Result r;
    if(read(fd[0], &r, sizeof r) != (ssize_t)sizeof r)
        r.nonfinite = -1; // the child crashed
    close(fd[0]);
    waitpid(pid, nullptr, 0);
    return r;
}

Params Brass()
{
    Params p;
    p.shape = synth::kSaw, p.detune = 0.12f, p.filter = synth::Filter::Ladder;
    p.cutoff = 0.39f, p.resonance = 0.10f, p.env_amount = 0.60f, p.keytrack = 0.5f;
    p.fattack = 0.070f, p.fdecay = 0.7f, p.fsustain = 0.45f, p.attack = 0.025f;
    p.decay = 1.2f, p.sustain = 0.9f, p.release = 0.35f, p.fx = synth::Fx::Reverb, p.fx_mix = 0.2f;
    return p;
}

Params Epiano()
{
    Params p;
    p.shape = synth::kFm, p.detune = 0.06f, p.cutoff = 0.95f, p.resonance = 0;
    p.env_amount = 0.55f, p.fattack = 0.001f, p.fdecay = 1.2f, p.fsustain = 0.15f;
    p.attack = 0.001f, p.decay = 3.5f, p.sustain = 0, p.release = 0.4f;
    p.fx = synth::Fx::Both, p.fx_mix = 0.25f;
    return p;
}

Params FatMonoLead()
{
    Params p;
    p.mono = true, p.glide = 0.06f, p.shape = synth::kSawSub, p.detune = 0.08f;
    p.filter = synth::Filter::Ladder, p.drive = 0.3f, p.cutoff = 0.46f, p.resonance = 0.35f;
    p.env_amount = 0.5f, p.keytrack = 0.66f, p.fattack = 0.001f, p.fdecay = 0.6f;
    p.fsustain = 0.55f, p.attack = 0.004f, p.decay = 3.f, p.sustain = 1.f, p.release = 0.12f;
    p.fx = synth::Fx::Reverb, p.fx_mix = 0.15f;
    return p;
}

Params ScreamingMono()
{
    Params p;
    p.mono = true, p.glide = 0.02f, p.shape = synth::kSaw, p.detune = 0.04f;
    p.filter = synth::Filter::Ladder12, p.drive = 0.6f, p.hpf = 120.f, p.cutoff = 0.35f;
    p.resonance = 0.7f, p.env_amount = 0.7f, p.keytrack = 0.5f, p.fattack = 0.001f;
    p.fdecay = 0.3f, p.fsustain = 0.2f, p.attack = 0.002f, p.decay = 0.6f, p.sustain = 0.8f;
    p.release = 0.12f, p.fx = synth::Fx::Reverb, p.fx_mix = 0.1f;
    return p;
}

int failures = 0;

void Check(bool ok, const char* what, const Result& r)
{
    printf("%s  %-58s rms %6.1f dBFS  peak %4.2f  >=0.9 %5.2f%%\n", ok ? "ok  " : "FAIL", what,
           r.rms_db, r.peak, 100 * r.over90);
    failures += !ok;
}
} // namespace

int main()
{
    // Stability: every filter, at the top of cutoff and resonance, with the
    // filter envelope and drive, poly and mono, all with the kit at full velocity.
    int stable = 0, total = 0;
    for(int f = 0; f < 3; f++)
        for(float cutoff : {0.6f, 0.8f, 1.f})
            for(float res : {0.5f, 1.f})
                for(int shape : {(int)synth::kSaw, (int)synth::kSawSub, (int)synth::kFm})
                    for(float env : {0.3f, 1.f})
                        for(float drive : {0.f, 1.f})
                            for(bool mono : {false, true})
                            {
                                Params p;
                                p.filter     = (synth::Filter)f;
                                p.cutoff     = cutoff;
                                p.resonance  = res;
                                p.shape      = shape;
                                p.env_amount = env;
                                p.drive      = drive;
                                p.mono       = mono;
                                p.layer      = mono ? synth::Layer::Synth : synth::Layer::Both;
                                Result r     = Isolated(p, 127, !mono, 2);
                                total++;
                                if(r.nonfinite == 0)
                                    stable++;
                                else
                                    printf("FAIL  NaN/inf: filter %d cutoff %.1f res %.1f shape %d env %.1f "
                                           "drive %.0f%s\n",
                                           f, cutoff, res, shape, env, drive, mono ? " mono" : "");
                            }
    printf("%s  stability: %d of %d settings stay finite\n", stable == total ? "ok  " : "FAIL",
           stable, total);
    failures += stable != total;

    // Headroom: the densest, hottest poly settings stay out of the soft clip.
    Params hot;
    hot.layer     = synth::Layer::Both;
    hot.filter    = synth::Filter::Ladder;
    hot.drive     = 1.f;
    hot.resonance = 1.f;
    Result r = Isolated(hot, 127, true, 4);
    Check(r.over90 < 0.01, "headroom: 8 voices + full-scale kit, vel 127, ladder driven", r);
    for(auto [name, p] : {std::make_pair("headroom: brass + kit, vel 127", Brass()),
                          std::make_pair("headroom: e-piano + kit, vel 127", Epiano())})
    {
        p.layer = synth::Layer::Both;
        r       = Isolated(p, 127, true, 4);
        Check(r.over90 < 0.01, name, r);
    }

    // Levels: every preset lands in one band, so none is buried or hot.
    Result poly = Isolated(Params(), 110, false, 4);
    Check(poly.rms_db > -22 && poly.rms_db < -12, "level: poly default, between -22 and -12 dBFS", poly);
    struct
    {
        const char* name;
        Params      p;
    } presets[] = {{"level: brass, within 4 dB of poly default", Brass()},
                   {"level: e-piano, within 4 dB of poly default", Epiano()},
                   {"level: fat mono lead, within 4 dB of poly default", FatMonoLead()},
                   {"level: screaming mono, within 4 dB of poly default", ScreamingMono()}};
    for(auto& pr : presets)
    {
        r = Isolated(pr.p, 110, false, 4);
        Check(fabs(r.rms_db - poly.rms_db) < 4, pr.name, r);
    }

    // Drive changes the tone, not the level, on both ladders.
    for(auto f : {synth::Filter::Ladder, synth::Filter::Ladder12})
    {
        Params p;
        p.filter = f;
        Result clean = Isolated(p, 110, false, 4);
        p.drive      = 1.f;
        Result driven = Isolated(p, 110, false, 4);
        char what[80];
        snprintf(what, sizeof what, "drive: %s at full drive within 1.5 dB of none (%.1f)",
                 f == synth::Filter::Ladder ? "ladder" : "ladder 12", clean.rms_db);
        Check(fabs(driven.rms_db - clean.rms_db) < 1.5, what, driven);
    }

    printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
    return failures ? 1 : 0;
}
