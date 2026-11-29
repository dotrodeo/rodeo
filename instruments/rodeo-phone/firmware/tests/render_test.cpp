// rodeo-phone's sound on the host: the arp's riff (src/arp.h) through the real
// synth (src/synth.cpp, rodeo-demo's) and real DaisySP, in 16-frame blocks as on
// the board, with the OUT 1/2 mix of main.cpp. Checks every shape, poly and mono,
// stays finite, sounds, and leaves headroom for the phone's return.
//
//   make test
#include <math.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cmath>
#include <initializer_list>
#include "arp.h"
#include "synth.h"

namespace
{
constexpr float  kRate  = 48000.f;
constexpr size_t kBlock = 16;

struct Result
{
    double rms_db = -200, peak = 0;
    long   nonfinite = 0;
};

// One render in a child process: the synth's state is global
Result Render(int shape, bool mono, arp::Pattern pattern, float seconds)
{
    int fd[2];
    if(pipe(fd) != 0)
        return {};
    pid_t pid = fork();
    if(pid == 0)
    {
        close(fd[0]);
        synth::Init(kRate);
        synth::Params p;
        p.shape = shape;
        p.mono  = mono;
        arp::Settings s;
        s.on      = true;
        s.pattern = pattern;
        arp::Arp a;
        a.Init(synth::NoteOn, synth::NoteOff);
        if(pattern != arp::kRiff)
        {
            a.KeyDown(57, 100); // A minor, an octave up
            a.KeyDown(60, 90);
            a.KeyDown(64, 110);
        }
        Result r;
        double sum = 0;
        long   n   = 0;
        float  l[kBlock], rr[kBlock];
        for(long f = 0; f < (long)(seconds * kRate); f += kBlock)
        {
            a.Advance(s, kBlock / kRate * s.bpm / 60.0);
            synth::Process(p, l, rr, kBlock);
            for(size_t i = 0; i < kBlock; i++)
                for(float x : {l[i], rr[i]})
                {
                    if(!std::isfinite(x))
                    {
                        r.nonfinite++;
                        continue;
                    }
                    sum += (double)x * x;
                    n++;
                    r.peak = fmax(r.peak, fabs(x));
                }
        }
        r.rms_db = 10 * log10(sum / (n ? n : 1) + 1e-20);
        if(write(fd[1], &r, sizeof r) != sizeof r)
            _exit(2);
        _exit(0);
    }
    close(fd[1]);
    Result r;
    if(read(fd[0], &r, sizeof r) != sizeof r)
        r.nonfinite = -1;
    close(fd[0]);
    waitpid(pid, nullptr, 0);
    return r;
}
} // namespace

int main()
{
    int failures = 0;
    for(int pattern : {(int)arp::kRiff, (int)arp::kUpDown})
        for(int mono = 0; mono < 2; mono++)
            for(int shape = 0; shape < synth::kShapes; shape++)
            {
                Result r  = Render(shape, mono, (arp::Pattern)pattern, 4.f);
                bool   ok = r.nonfinite == 0 && r.rms_db > -40 && r.peak < 0.95;
                printf("%s  %-9s %-4s %-12s  rms %6.1f dBFS  peak %.2f%s\n", ok ? "ok  " : "FAIL",
                       arp::PatternName(pattern), mono ? "mono" : "poly", synth::ShapeName(shape),
                       r.rms_db, r.peak, r.nonfinite ? "  NON-FINITE" : "");
                failures += !ok;
            }
    printf("%s\n", failures ? "render: FAILED" : "render: all passed");
    return failures ? 1 : 0;
}
