// The panel. See panel.h. The chain handling is rodeo-demo's.
#include "panel.h"

#include <math.h>
#include <stdio.h>
#include "daisy_seed.h"

namespace panel
{
namespace
{
constexpr int kPotBanks = 2;
int           pot_bank[kPotBanks] = {-1, -1}, enc_bank = -1; // where on the chain, or -1
char          said[128];

// A pot sets its parameter only when it has moved this far from where it last
// did, so a value from MIDI stays until the pot is turned, and the readings'
// last-bit flicker doesn't count as a move.
constexpr float kMove = 0.004f;
float           last[4 * kPotBanks] = {-1.f, -1.f, -1.f, -1.f, -1.f, -1.f, -1.f, -1.f};

struct Encoder
{
    bool was_down = false;
    bool turned   = false; // while held
};
Encoder enc[4];

uint32_t last_step = 0, step_at = 0; // for the arp LED's flash

int Wrap(int x, int n)
{
    return ((x % n) + n) % n;
}

float Clamp(float x, float lo, float hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

int Pct(float x)
{
    return (int)lroundf(x * 100.f);
}

void Find(rodeo::SatChain& chain)
{
    int pots = 0;
    pot_bank[0] = pot_bank[1] = enc_bank = -1;
    for(int i = 0; i < chain.Satellites(); i++)
    {
        uint8_t kind = chain.Satellite(i).kind;
        if(kind == SAT_KIND_POT_BANK_4 && pots < kPotBanks)
            pot_bank[pots++] = i;
        if(kind == SAT_KIND_ENC_BANK_4 && enc_bank < 0)
            enc_bank = i;
    }
    for(auto& l : last)
        l = -1.f; // a bank found again starts from where its pots are
}

// Pot k (0-7) at x (0..1) into its parameter
void Pot(int k, float x, synth::Params& p, Mix& mix)
{
    switch(k)
    {
        case 0: mix.dry = Level(x); break;
        case 1: mix.wet = Level(x); break;
        case 2: mix.master = Level(x); break;
        case 3: p.cutoff = x; break;
        case 4: p.resonance = x; break;
        case 5: p.env_amount = x; break;
        case 6: p.attack = 0.001f * powf(4000.f, x); break; // 1 ms .. 4 s
        case 7: p.release = 0.005f * powf(800.f, x); break; // 5 ms .. 4 s
    }
}

void Turn(int e, int steps, bool held, synth::Params& p, arp::Settings& a)
{
    switch(e)
    {
        case 0:
            if(held)
            {
                p.octave = (int)Clamp(p.octave + steps, -2, 2);
                snprintf(said, sizeof said, "octave: %+d", p.octave);
            }
            else
            {
                p.shape = Wrap(p.shape + steps, synth::kShapes);
                snprintf(said, sizeof said, "shape: %s", synth::ShapeName(p.shape));
            }
            break;
        case 1:
            a.bpm = Clamp(roundf(a.bpm) + steps, 40.f, 240.f);
            snprintf(said, sizeof said, "tempo: %d BPM", (int)a.bpm);
            break;
        case 2:
            a.pattern = (arp::Pattern)Wrap(a.pattern + steps, arp::kPatterns);
            snprintf(said, sizeof said, "arp pattern: %s", arp::PatternName(a.pattern));
            break;
        case 3:
            a.gate = Clamp(a.gate + 0.05f * steps, 0.05f, 1.f);
            snprintf(said, sizeof said, "gate: %d %%", Pct(a.gate));
            break;
    }
}

void Tap(int e, synth::Params& p, arp::Settings& a)
{
    switch(e)
    {
        case 0:
            p.mono = !p.mono;
            snprintf(said, sizeof said, "mono: %s", p.mono ? "on" : "off");
            break;
        case 1:
            a.on = !a.on;
            snprintf(said, sizeof said, "arpeggiator: %s", a.on ? "on" : "off");
            break;
        case 2:
            a.latch = !a.latch;
            snprintf(said, sizeof said, "latch: %s", a.latch ? "on" : "off");
            break;
        case 3:
            a.rate = (arp::Rate)Wrap(a.rate + 1, arp::kRates);
            snprintf(said, sizeof said, "rate: %s", arp::RateName(a.rate));
            break;
    }
}
} // namespace

const char* Update(rodeo::SatChain& chain, synth::Params& p, arp::Settings& a, Mix& mix,
                   uint32_t arp_steps, int streams)
{
    said[0] = 0;
    if(chain.Changed())
        Find(chain);

    uint8_t pot_level = synth::Active() > 0 ? 255 : 20;
    uint8_t pot_mode  = streams >= 2 ? SAT_LED_STEADY : streams == 1 ? SAT_LED_SLOW_BLINK
                                                                      : SAT_LED_FAST_BLINK;
    for(int b = 0; b < kPotBanks; b++)
    {
        if(pot_bank[b] < 0)
            continue;
        for(int i = 0; i < 4; i++)
        {
            int   k = 4 * b + i;
            float x = chain.Pot(pot_bank[b], i);
            if(last[k] >= 0.f && fabsf(x - last[k]) < kMove)
                continue;
            last[k] = x;
            Pot(k, x, p, mix);
        }
        chain.SetLed(pot_bank[b], pot_level, pot_mode);
    }

    if(enc_bank >= 0)
    {
        for(int e = 0; e < 4; e++)
        {
            Encoder& n       = enc[e];
            bool     down    = chain.Pressed(enc_bank, e);
            int      steps   = chain.EncoderSteps(enc_bank, e);
            int      presses = chain.Presses(enc_bank, e); // catches a press too quick to see
            if(steps)
            {
                Turn(e, steps, down, p, a);
                if(down)
                    n.turned = true;
            }
            if(!down && (n.was_down || presses > 0) && !n.turned)
                Tap(e, p, a);
            if(!down)
                n.turned = false;
            n.was_down = down;
        }

        uint32_t now = daisy::System::GetNow();
        if(arp_steps != last_step)
        {
            last_step = arp_steps;
            step_at   = now;
        }
        uint8_t level = !a.on || now - step_at < 40 ? 255 : 30;
        chain.SetLed(enc_bank, level, SAT_LED_STEADY);
    }
    return said[0] ? said : nullptr;
}

bool Found()
{
    return pot_bank[0] >= 0 && enc_bank >= 0;
}

int PotBanks()
{
    return (pot_bank[0] >= 0) + (pot_bank[1] >= 0);
}
} // namespace panel
