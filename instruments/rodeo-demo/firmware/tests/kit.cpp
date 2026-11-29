// A stand-in sample library: one drum kit, normalised to full scale as drum
// samples usually are. Kick on C2 (36), snare on D2 (38), hats on F#2 (42) and
// G#2 (44); no other key has a sample.
#include <math.h>
#include <stdlib.h>
#include <vector>
#include "samples.h"

namespace samples
{
namespace
{
Sound                kit = {"kit", true, 0, 4, true};
std::vector<int16_t> data[4];
Sample               smp[4];

void Make()
{
    if(!data[0].empty())
        return;
    const float sr = 48000.f;
    srand(1);
    for(int k = 0; k < 4; k++)
    {
        int                n = k == 0 ? 14400 : k == 1 ? 9600 : 3000;
        std::vector<float> f(n);
        float              ph = 0, peak = 0;
        for(int i = 0; i < n; i++)
        {
            float t = i / sr, x, noise = rand() / (float)RAND_MAX * 2 - 1;
            if(k == 0) // kick: a falling sine
            {
                ph += 2 * (float)M_PI * (50 + 120 * expf(-t * 30)) / sr;
                x = sinf(ph) * expf(-t * 8);
            }
            else if(k == 1) // snare: a tone and noise
            {
                ph += 2 * (float)M_PI * 190 / sr;
                x = (0.5f * sinf(ph) + noise) * expf(-t * 18);
            }
            else // hats: noise
                x = noise * expf(-t * (k == 2 ? 60 : 25));
            f[i] = x;
            peak = fmaxf(peak, fabsf(x));
        }
        data[k].resize(n);
        for(int i = 0; i < n; i++)
            data[k][i] = (int16_t)lrintf(f[i] / peak * 32767);
        smp[k] = {data[k].data(), (uint32_t)n, 1, 1.f};
    }
}
} // namespace

const Sample* ForNote(int, int note)
{
    Make();
    switch(note)
    {
        case 36: return &smp[0];
        case 38: return &smp[1];
        case 42: return &smp[2];
        case 44: return &smp[3];
    }
    return nullptr;
}

const Sound& GetSound(int) { return kit; }
} // namespace samples
