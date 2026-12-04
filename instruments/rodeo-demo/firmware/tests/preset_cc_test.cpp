// rodeo-demo's CC map and preset text on the host (cc.cpp, preset_text.cpp):
//
//   CC map       every CC's value maps onto its parameter and back again, so the
//                CC Rodeo sends for a control is the one that sets it there; and
//                the map still reads the protocol's first fourteen CCs as it did
//   Presets      a sound saved as a preset file reads back as the same sound,
//                and the presets shipped on the card read without a problem
//
//   make test
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "cc.h"
#include "preset_text.h"

namespace
{
int failures = 0;

void Check(bool ok, const char* what)
{
    if(!ok)
    {
        printf("  FAIL %s\n", what);
        failures++;
    }
}

bool Near(float a, float b, float tol)
{
    return fabsf(a - b) <= tol;
}

void CcRoundTrip()
{
    int checked = 0;
    for(int i = 0; i < cc::Count(); i++)
    {
        const cc::Map& m = cc::At(i);
        for(int choices : {1, 4, 30})
        {
            if(m.curve != cc::Curve::Choice || m.hi > 0)
                choices = -1;
            for(int v = 0; v < 128; v++)
            {
                int value = cc::ToValue(m, v, choices);
                int back  = cc::ToCc(m, value, choices);
                // the value the CC sent sets is the value it was sent for
                char what[96];
                snprintf(what, sizeof what, "CC %d: %d -> %d -> CC %d -> %d", m.cc, v, value, back,
                         cc::ToValue(m, back, choices));
                Check(cc::ToValue(m, back, choices) == value, what);
                checked++;
            }
            if(choices < 0)
                break;
        }
        Check(cc::ForCc(m.cc) == &m, "a CC number is in the map once");
        Check(cc::ForId(m.id) == &m, "a parameter has one CC");
    }
    // The protocol's original map, as remote.cpp had it
    Check(cc::ToValue(*cc::ForCc(74), 127) == 1000, "CC 74 127 is cutoff 1000");
    Check(cc::ToValue(*cc::ForCc(72), 0) == 5 && cc::ToValue(*cc::ForCc(72), 127) == 4000,
          "CC 72 is release 5 ms .. 4 s");
    Check(cc::ToValue(*cc::ForCc(73), 64) == (int)lroundf(powf(4000.f, 64 / 127.f)),
          "CC 73 is attack as pot 5 turns");
    Check(cc::ToValue(*cc::ForCc(102), 0) == -2 && cc::ToValue(*cc::ForCc(102), 64) == 0
              && cc::ToValue(*cc::ForCc(102), 127) == 2,
          "CC 102 is octave -2..2");
    Check(cc::ToValue(*cc::ForCc(105), 127, 4) == 3 && cc::ToValue(*cc::ForCc(105), 127, 0) == 0,
          "CC 105 splits over the card's sounds");
    Check(cc::ToValue(*cc::ForCc(106), 63) == 0 && cc::ToValue(*cc::ForCc(106), 64) == 1,
          "CC 106 is the LFO switch");
    Check(cc::ToValue(*cc::ForCc(110), 0) == 0 && cc::ToValue(*cc::ForCc(110), 1) == 20
              && cc::ToValue(*cc::ForCc(110), 127) == 2000,
          "CC 110 is high-pass: off, then 20 Hz .. 2 kHz");
    Check(cc::ForCc(64) == nullptr && cc::ForCc(123) == nullptr, "64 and 123 stay main.cpp's");
    printf("CC map: %d CCs, %d values there and back\n", cc::Count(), checked);
}

void Same(const synth::Params& a, const synth::Params& b, const char* name)
{
    char what[96];
    auto at = [&](const char* k) {
        snprintf(what, sizeof what, "%s: %s comes back", name, k);
        return what;
    };
    Check(a.layer == b.layer, at("layer"));
    Check(a.shape == b.shape, at("shape"));
    Check(Near(a.detune, b.detune, 0.0006f), at("detune"));
    Check(a.octave == b.octave, at("octave"));
    Check(Near(a.cutoff, b.cutoff, 0.0006f), at("cutoff"));
    Check(Near(a.resonance, b.resonance, 0.0006f), at("resonance"));
    Check(Near(a.env_amount, b.env_amount, 0.0006f), at("env"));
    Check(Near(a.drive, b.drive, 0.0006f), at("drive"));
    Check(Near(a.keytrack, b.keytrack, 0.0006f), at("keytrack"));
    Check(Near(a.hpf, b.hpf, 0.06f), at("hpf"));
    Check((a.fattack < 0) == (b.fattack < 0) && (a.fattack < 0 || Near(a.fattack, b.fattack, 0.00006f)),
          at("fattack"));
    Check(Near(a.fdecay, b.fdecay, 0.00006f), at("fdecay"));
    Check(Near(a.fsustain, b.fsustain, 0.0006f), at("fsustain"));
    Check(Near(a.attack, b.attack, 0.00006f), at("attack"));
    Check(Near(a.decay, b.decay, 0.00006f), at("decay"));
    Check(Near(a.sustain, b.sustain, 0.0006f), at("sustain"));
    Check(Near(a.release, b.release, 0.00006f), at("release"));
    Check(a.mono == b.mono, at("mono"));
    Check(Near(a.glide, b.glide, 0.00006f), at("glide"));
    Check(a.lfo == b.lfo, at("lfo"));
    Check(a.fx == b.fx, at("fx"));
    Check(Near(a.fx_mix, b.fx_mix, 0.0006f), at("mix"));
    Check(a.filter == b.filter, at("filter"));
}

void Problem(int line, const char* s, void* ctx)
{
    printf("  FAIL %s, line %d: can't read \"%s\"\n", (const char*)ctx, line, s);
    failures++;
}

void PresetRoundTrip()
{
    // The defaults, and a sound with every field off its default, at the
    // resolution the pots and encoders reach
    synth::Params a;
    synth::Params b;
    b.layer = synth::Layer::Both, b.shape = synth::kFm, b.detune = 0.37f, b.octave = -2;
    b.cutoff = 0.412f, b.resonance = 0.999f, b.env_amount = 0.001f, b.drive = 0.33f;
    b.keytrack = 0.66f, b.hpf = 63.2f, b.fattack = 0.0137f, b.fdecay = 7.3f, b.fsustain = 0.05f;
    b.attack = 0.00137f, b.decay = 9.999f, b.sustain = 0.5f, b.release = 3.2f, b.mono = true;
    b.glide = 0.0055f, b.lfo = true, b.fx = synth::Fx::Chorus, b.fx_mix = 1.f;
    b.filter = synth::Filter::Ladder12;
    int n = 0;
    for(const synth::Params& p : {a, b})
    {
        char   text[2048];
        size_t len = presets::Format(p, n ? "808 kit" : "", text, sizeof text);
        Check(len > 0 && len < sizeof text, "a preset fits its file");
        presets::Text t = presets::Text();
        presets::Parse(text, t, Problem, (void*)"a saved preset");
        Same(p, t.p, n ? "every field" : "the defaults");
        Check(!strcmp(t.sound, n ? "808 kit" : ""), "the sound by name");
        Check(t.pots == 0xFF, "a saved preset holds every pot");
        n++;
    }
    char small[64];
    Check(presets::Format(a, "", small, sizeof small) == 0, "a buffer too small says so");

    Check(presets::ValidName("pad 2"), "\"pad 2\" will do");
    for(const char* bad : {"", " pad", "pad.", "a/b", "a:b", "a#b", "a;b", "\x7f",
                           "0123456789012345678901234567890123"})
    {
        char what[64];
        snprintf(what, sizeof what, "\"%s\" won't do", bad);
        Check(!presets::ValidName(bad), what);
    }
    printf("Presets: the defaults and every field, saved and read back\n");
}

void ShippedPresets()
{
    const char* dir_path = "../../sd-card/presets";
    DIR*        dir      = opendir(dir_path);
    Check(dir != nullptr, "the card's presets folder");
    if(!dir)
        return;
    int count = 0;
    while(dirent* e = readdir(dir))
    {
        std::string name = e->d_name;
        if(name.size() < 5 || name.substr(name.size() - 4) != ".txt")
            continue;
        std::string path = std::string(dir_path) + "/" + name;
        FILE*       f    = fopen(path.c_str(), "rb");
        char        text[4096];
        size_t      got = fread(text, 1, sizeof text - 1, f);
        fclose(f);
        text[got]       = 0;
        presets::Text t = presets::Text();
        presets::Parse(text, t, Problem, (void*)name.c_str());
        // and what Format() makes of it reads back the same
        char again[2048];
        Check(presets::Format(t.p, t.sound, again, sizeof again) > 0, "a shipped preset formats");
        presets::Text u = presets::Text();
        presets::Parse(again, u, Problem, (void*)name.c_str());
        Same(t.p, u.p, name.c_str());
        count++;
    }
    closedir(dir);
    printf("Shipped presets: %d read, saved and read again\n", count);
}
} // namespace

int main()
{
    CcRoundTrip();
    PresetRoundTrip();
    ShippedPresets();
    if(failures)
    {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("CC map and presets: all good\n");
    return 0;
}
