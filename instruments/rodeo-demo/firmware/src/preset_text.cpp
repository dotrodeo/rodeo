// A preset file's text. See preset_text.h, and presets.h for the format.
#include "preset_text.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "presets.h"

namespace presets
{
void Squash(char* to, const char* from, size_t n)
{
    size_t k = 0;
    for(; *from && k < n - 1; from++)
        if(!isspace((unsigned char)*from))
            to[k++] = (char)tolower((unsigned char)*from);
    to[k] = 0;
}

namespace
{
bool Number(const char* v, float lo, float hi, float* out)
{
    char* end;
    float x = strtof(v, &end);
    if(end == v || *end)
        return false;
    *out = x < lo ? lo : (x > hi ? hi : x);
    return true;
}

// One `key = value`; false if it means nothing.
bool Set(Text& pr, const char* key, const char* value)
{
    char k[16], v[32];
    Squash(k, key, sizeof k);
    Squash(v, value, sizeof v);
    synth::Params& p = pr.p;
    float          x;
    if(!strcmp(k, "layer"))
    {
        if(!strcmp(v, "synth"))
            p.layer = synth::Layer::Synth;
        else if(!strcmp(v, "sampler"))
            p.layer = synth::Layer::Sampler;
        else if(!strcmp(v, "both"))
            p.layer = synth::Layer::Both;
        else
            return false;
        return true;
    }
    if(!strcmp(k, "shape"))
    {
        for(int s = 0; s < synth::kShapes; s++)
        {
            char name[16];
            Squash(name, synth::ShapeName(s), sizeof name);
            if(!strcmp(v, name))
            {
                p.shape = s;
                return true;
            }
        }
        return false;
    }
    if(!strcmp(k, "sound"))
    {
        // the name as written (spaces and case kept for the message), trimmed
        strncpy(pr.sound, value, sizeof pr.sound - 1);
        pr.sound[sizeof pr.sound - 1] = 0;
        return pr.sound[0] != 0;
    }
    if(!strcmp(k, "lfo"))
    {
        if(strcmp(v, "on") && strcmp(v, "off"))
            return false;
        p.lfo = !strcmp(v, "on");
        return true;
    }
    if(!strcmp(k, "fx"))
    {
        if(!strcmp(v, "chorus"))
            p.fx = synth::Fx::Chorus;
        else if(!strcmp(v, "reverb"))
            p.fx = synth::Fx::Reverb;
        else if(!strcmp(v, "both"))
            p.fx = synth::Fx::Both;
        else
            return false;
        return true;
    }
    if(!strcmp(k, "mono"))
    {
        if(strcmp(v, "on") && strcmp(v, "off"))
            return false;
        p.mono = !strcmp(v, "on");
        return true;
    }
    if(!strcmp(k, "filter"))
    {
        if(!strcmp(v, "svf"))
            p.filter = synth::Filter::Svf;
        else if(!strcmp(v, "ladder"))
            p.filter = synth::Filter::Ladder;
        else if(!strcmp(v, "ladder12"))
            p.filter = synth::Filter::Ladder12;
        else
            return false;
        return true;
    }
    if(!strcmp(k, "decay") && Number(v, 1.f, 10000.f, &x))
        return p.decay = x / 1000.f, pr.pots |= kDecay, true;
    if(!strcmp(k, "sustain") && Number(v, 0.f, 100.f, &x))
        return p.sustain = x / 100.f, pr.pots |= kSustain, true;
    if(!strcmp(k, "fattack") && Number(v, 1.f, 4000.f, &x))
        return p.fattack = x / 1000.f, true;
    if(!strcmp(k, "fdecay") && Number(v, 1.f, 10000.f, &x))
        return p.fdecay = x / 1000.f, true;
    if(!strcmp(k, "fsustain") && Number(v, 0.f, 100.f, &x))
        return p.fsustain = x / 100.f, true;
    if(!strcmp(k, "drive") && Number(v, 0.f, 100.f, &x))
        return p.drive = x / 100.f, pr.pots |= kDrive, true;
    if(!strcmp(k, "hpf") && Number(v, 0.f, 2000.f, &x))
        return p.hpf = x, true;
    if(!strcmp(k, "keytrack") && Number(v, 0.f, 100.f, &x))
        return p.keytrack = x / 100.f, true;
    if(!strcmp(k, "glide") && Number(v, 0.f, 2000.f, &x))
        return p.glide = x / 1000.f, true;
    if(!strcmp(k, "detune") && Number(v, 0.f, 50.f, &x))
        return p.detune = x / 100.f, true;
    if(!strcmp(k, "octave") && Number(v, -2.f, 2.f, &x))
        return p.octave = (int)lroundf(x), true;
    if(!strcmp(k, "attack") && Number(v, 1.f, 4000.f, &x))
        return p.attack = x / 1000.f, pr.pots |= kAttack, true;
    if(!strcmp(k, "release") && Number(v, 5.f, 4000.f, &x))
        return p.release = x / 1000.f, pr.pots |= kRelease, true;
    if(!strcmp(k, "cutoff") && Number(v, 0.f, 100.f, &x))
        return p.cutoff = x / 100.f, pr.pots |= kCutoff, true;
    if(!strcmp(k, "resonance") && Number(v, 0.f, 100.f, &x))
        return p.resonance = x / 100.f, pr.pots |= kResonance, true;
    if(!strcmp(k, "env") && Number(v, 0.f, 100.f, &x))
        return p.env_amount = x / 100.f, pr.pots |= kEnv, true;
    if(!strcmp(k, "mix") && Number(v, 0.f, 100.f, &x))
        return p.fx_mix = x / 100.f, true;
    return false;
}

char* Trim(char* s)
{
    while(isspace((unsigned char)*s))
        s++;
    char* e = s + strlen(s);
    while(e > s && isspace((unsigned char)e[-1]))
        *--e = 0;
    return s;
}

} // namespace

void Parse(char* text, Text& pr, void (*problem)(int line, const char* s, void* ctx), void* ctx)
{
    int   line = 0;
    char* next = text;
    while(next && *next)
    {
        char* s = next;
        next    = strchr(s, '\n');
        if(next)
            *next++ = 0;
        line++;
        char* c = strpbrk(s, "#;");
        if(c)
            *c = 0;
        s = Trim(s);
        if(!*s)
            continue;
        char* eq = strchr(s, '=');
        if(eq)
            *eq = 0;
        if((!eq || !Set(pr, Trim(s), Trim(eq + 1))) && problem)
            problem(line, s, ctx);
    }
}

namespace
{
struct Out
{
    char*  buf;
    size_t n, len;
    bool   full;
    void   Add(const char* fmt, ...) __attribute__((format(printf, 2, 3)))
    {
        if(full)
            return;
        va_list ap;
        va_start(ap, fmt);
        int k = vsnprintf(buf + len, n - len, fmt, ap);
        va_end(ap);
        if(k < 0 || (size_t)k >= n - len)
            full = true;
        else
            len += (size_t)k;
    }
    // A number to a tenth, without a trailing ".0": the pots' resolution is 0.1 %.
    // In whole numbers: the firmware's printf (newlib-nano) has no %f.
    void Num(const char* key, float x, const char* unit)
    {
        long t = lroundf(x * 10.f);
        char v[24];
        if(t % 10 == 0)
            snprintf(v, sizeof v, "%ld", t / 10);
        else
            snprintf(v, sizeof v, "%s%ld.%ld", t < 0 ? "-" : "", labs(t) / 10, labs(t) % 10);
        if(unit[0])
            Add("%-9s = %-7s # %s\n", key, v, unit);
        else
            Add("%-9s = %s\n", key, v);
    }
    void Word(const char* key, const char* v) { Add("%-9s = %s\n", key, v); }
};
} // namespace

size_t Format(const synth::Params& p, const char* sound, char* buf, size_t n)
{
    if(!buf || n == 0)
        return 0;
    Out o{buf, n, 0, false};
    const char* const layers[] = {"synth", "sampler", "both"};
    const char* const fxs[]    = {"chorus", "reverb", "both"};
    const char* const filters[] = {"svf", "ladder", "ladder12"};
    o.Add("# Saved on the Rodeo. The format is in rodeo-demo's presets.h.\n");
    o.Word("layer", layers[(int)p.layer]);
    o.Word("shape", synth::ShapeName(p.shape));
    if(sound && sound[0])
        o.Word("sound", sound);
    o.Num("detune", p.detune * 100.f, "cents");
    o.Add("%-9s = %d\n", "octave", p.octave);
    o.Word("filter", filters[(int)p.filter]);
    o.Num("cutoff", p.cutoff * 100.f, "%");
    o.Num("resonance", p.resonance * 100.f, "%");
    o.Num("env", p.env_amount * 100.f, "%");
    o.Num("drive", p.drive * 100.f, "%");
    o.Num("keytrack", p.keytrack * 100.f, "%");
    o.Num("hpf", p.hpf, "Hz");
    if(p.fattack >= 0.f)
        o.Num("fattack", p.fattack * 1000.f, "ms");
    else
        o.Add("# fattack left out: the filter follows attack\n");
    o.Num("fdecay", p.fdecay * 1000.f, "ms");
    o.Num("fsustain", p.fsustain * 100.f, "%");
    o.Num("attack", p.attack * 1000.f, "ms");
    o.Num("decay", p.decay * 1000.f, "ms");
    o.Num("sustain", p.sustain * 100.f, "%");
    o.Num("release", p.release * 1000.f, "ms");
    o.Word("mono", p.mono ? "on" : "off");
    o.Num("glide", p.glide * 1000.f, "ms");
    o.Word("lfo", p.lfo ? "on" : "off");
    o.Word("fx", fxs[(int)p.fx]);
    o.Num("mix", p.fx_mix * 100.f, "%");
    return o.full ? 0 : o.len;
}

bool ValidName(const char* name)
{
    size_t k = name ? strlen(name) : 0;
    if(k == 0 || k > 31 || name[0] == ' ' || name[0] == '.' || name[k - 1] == ' '
       || name[k - 1] == '.')
        return false;
    for(size_t i = 0; i < k; i++)
    {
        unsigned char c = (unsigned char)name[i];
        if(c < 0x20 || c > 0x7E || strchr("\\/:*?\"<>|#;", c))
            return false;
    }
    return true;
}
} // namespace presets
