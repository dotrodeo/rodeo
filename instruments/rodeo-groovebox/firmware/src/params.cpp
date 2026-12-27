// The parameters. See params.h.
#include "params.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "samples.h"
#include "lfo.h"
#include "seq.h"

namespace params
{
namespace
{
#define PERMILLE "\\u2030"

const char* const kShapeNames[] = {"saw", "square", "pulse", "triangle", "saw + sub", "square + sub", "fm"};
const char* const kOsc2Names[]  = {"off", "saw", "square", "pulse", "triangle", "sine"};
static_assert(sizeof kOsc2Names / sizeof *kOsc2Names == synth::kOsc2Shapes, "every shape");
const char* const kFilterNames[] = {"svf", "ladder", "ladder12"};
const char* const kChordNames[] = {"major", "minor", "sus2", "sus4", "maj7", "min7", "7", "power", "octave"};
const char* const kFxNames[]     = {"chorus", "reverb", "both"};
const char* const kTrackNames[]  = {"drums", "bass", "lead", "chords"};
const char* const kSyncNames[]   = {"internal", "midi"};
const char* const kOffOn[]       = {"off", "on"};
const char* const kPlaces[]      = {"off", "on", "mixer"};
const char* const kStripNames[]  = {"in1", "in2", "in3", "in4", "drums", "bass", "lead", "chords", "master"};
static_assert(sizeof kStripNames / sizeof *kStripNames == kStrips, "every strip");
const char* const kTrsOutNames[] = {"off", "clock", "all"}; // TrsOut::Mode
const char* const kLfoDests[]    = {"off", "cutoff", "pitch", "level", "pan"};
const char* const kInsTypes[]    = {"off", "delay", "chorus", "phaser"};
static_assert(sizeof kInsTypes / sizeof *kInsTypes == insert::kTypes, "every effect");
const char* const kLfoShapes[]   = {"sine", "triangle", "saw", "square", "random"};
const char* const kArpModes[]    = {"off", "up", "down", "up-down", "down-up", "random", "order"};
const char* const kArpRates[]    = {"1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4T", "1/4"};
static_assert(sizeof kArpModes / sizeof *kArpModes == seq::kArpModes, "every arp mode");
static_assert(sizeof kArpRates / sizeof *kArpRates == seq::kArpRates, "every arp rate");
static_assert(sizeof kLfoDests / sizeof *kLfoDests == lfo::kDests, "every destination");
static_assert(sizeof kLfoShapes / sizeof *kLfoShapes == lfo::kShapes, "every shape");
const char* const kViewNames[]   = {"steps", "roll"};
const char* const kMeterNames[]  = {"4/4", "3/4", "2/4", "6/8", "5/8", "7/8"};
static_assert(sizeof kMeterNames / sizeof *kMeterNames == seq::kMeters, "every meter");
static_assert(sizeof kShapeNames / sizeof *kShapeNames == synth::kShapes, "every shape");
static_assert(sizeof kChordNames / sizeof *kChordNames == seq::kChordShapes, "every chord");

enum Curve : uint8_t
{
    kLinear,
    kExp, // a time: the pot's travel on a log scale
};

// One parameter of a track's block: what it's called, its range and units.
struct Def
{
    uint8_t            offset;
    const char*        name;
    int16_t            min, max;
    const char*        unit;
    const char* const* names;
    Curve              curve;
};

const Def kSynthDefs[] = {
    {kShape, "shape", 0, synth::kShapes - 1, "", kShapeNames, kLinear},
    {kCutoff, "cutoff", 0, 1000, PERMILLE, nullptr, kLinear},
    {kRes, "resonance", 0, 1000, PERMILLE, nullptr, kLinear},
    {kEnv, "env", 0, 1000, PERMILLE, nullptr, kLinear},
    {kAttack, "attack", 1, 4000, "ms", nullptr, kExp},
    {kDecay, "decay", 1, 4000, "ms", nullptr, kExp},
    {kSustain, "sustain", 0, 1000, PERMILLE, nullptr, kLinear},
    {kRelease, "release", 5, 4000, "ms", nullptr, kExp},
    {kDrive, "drive", 0, 1000, PERMILLE, nullptr, kLinear},
    {kDetune, "detune", 0, 50, "cents", nullptr, kLinear},
    {kGlide, "glide", 0, 1000, "ms", nullptr, kExp},
    {kOctave, "octave", -2, 2, "", nullptr, kLinear},
    {kLevel, "level", 0, 1000, PERMILLE, nullptr, kLinear},
    {kPan, "pan", -100, 100, "", nullptr, kLinear},
    {kSend, "send", 0, 1000, PERMILLE, nullptr, kLinear},
    {kFilter, "filter", 0, 2, "", kFilterNames, kLinear},
};

const Def kFenvDefs[] = {
    {kFAttack, "fattack", 1, 4000, "ms", nullptr, kExp},
    {kFDecay, "fdecay", 1, 4000, "ms", nullptr, kExp},
    {kFSustain, "fsustain", 0, 1000, PERMILLE, nullptr, kLinear},
    {kFRelease, "frelease", 5, 4000, "ms", nullptr, kExp},
};

const Def kLfoDefs[] = {
    {kLfoDest, "lfodest", 0, lfo::kDests - 1, "", kLfoDests, kLinear},
    {kLfoShape, "lfoshape", 0, lfo::kShapes - 1, "", kLfoShapes, kLinear},
    {kLfoRate, "lforate", 0, lfo::kRateMax, "", nullptr, kLinear}, // lfo.h: a division every 100
    {kLfoDepth, "lfodepth", 0, 1000, PERMILLE, nullptr, kLinear},
};

const Def kInsDefs[] = {
    {kInsType, "fxtype", 0, insert::kTypes - 1, "", kInsTypes, kLinear},
    {kInsMix, "fxmix", 0, 1000, PERMILLE, nullptr, kLinear},
    {kInsA, "fxa", 0, 1000, "", nullptr, kLinear},     // insert.h: time or rate
    {kInsB, "fxb", 0, 1000, PERMILLE, nullptr, kLinear}, // feedback or depth
};

const Def kArpDefs[] = {
    {kArpMode, "arpmode", 0, seq::kArpModes - 1, "", kArpModes, kLinear},
    {kArpRate, "arprate", 0, seq::kArpRates - 1, "", kArpRates, kLinear},
    {kArpOctaves, "arpoctaves", 1, seq::kArpOctavesMax, "", nullptr, kLinear},
};

const Def kChordDef = {kChord, "chord", 0, seq::kChordShapes - 1, "", kChordNames, kLinear};

const Def kDrumDefs[] = {
    {kShape, "kit", 0, 0, "", nullptr, kLinear}, // max: the card's sounds, less one
    {kCutoff, "cutoff", 0, 1000, PERMILLE, nullptr, kLinear},
    {kRes, "resonance", 0, 1000, PERMILLE, nullptr, kLinear},
    {kEnv, "env", 0, 1000, PERMILLE, nullptr, kLinear}, // the filter envelope's amount
    {kDecay, "decay", 10, 4000, "ms", nullptr, kExp}, // 4000: the whole sample
    {kDrive, "drive", 0, 1000, PERMILLE, nullptr, kLinear},
    {kDetune, "tune", -12, 12, "st", nullptr, kLinear},
    {kLevel, "level", 0, 1000, PERMILLE, nullptr, kLinear},
    {kPan, "pan", -100, 100, "", nullptr, kLinear},
    {kSend, "send", 0, 1000, PERMILLE, nullptr, kLinear},
};

struct GlobalDef
{
    uint8_t            id;
    const char*        key;
    int16_t            min, max, def;
    const char*        unit;
    const char* const* names;
};
const GlobalDef kGlobals[] = {
    {kTempo, "tempo", 40, 240, 120, "BPM", nullptr},
    {kSwing, "swing", 0, 75, 0, "%", nullptr},
    {kFxType, "fx", 0, 2, 2, "", kFxNames},
    {kFxTime, "fxtime", 0, 1000, 500, PERMILLE, nullptr},
    {kMaster, "master", 0, 1000, 800, PERMILLE, nullptr},
    {kTrack, "track", 0, 3, 0, "", kTrackNames},
    {kPage, "page", 0, 8, 0, "", nullptr},
    {kSync, "sync", 0, 1, 0, "", kSyncNames},
    {kTrsOut, "trsout", 0, 2, 0, "", kTrsOutNames},
    {kView, "view", 0, 1, 0, "", kViewNames},
    {kMeter, "meter", 0, seq::kMeters - 1, 0, "", kMeterNames},
    {kMain, "main", 0, 2, 0, "", kPlaces},
    {kHdmi, "hdmi", 0, 1, 1, "", kOffOn},
    {kBars, "bars", 1, 4, 4, "", nullptr},
    {kStrip, "strip", 0, kStrips - 1, 0, "", kStripNames},
};

// The audio inputs. Down until they're wanted (nothing plugged in is only noise),
// and panned apart in pairs, as the jacks are: 1 left, 2 right, 3 left, 4 right
struct InputDef
{
    uint8_t            offset;
    const char*        name;
    int16_t            min, max;
    const char*        unit;
    const char* const* names;
};
const InputDef kInputDefs[] = {
    {kInLevel, "level", 0, 1000, PERMILLE, nullptr},
    {kInPan, "pan", -100, 100, "", nullptr},
    {kInSend, "send", 0, 1000, PERMILLE, nullptr},
    {kInMute, "mute", 0, 1, "", kOffOn},
};

// Each track's sound to start with: a kick-and-hats kit, a driven bass, a square
// lead, soft chords. The offsets missing here take the range's minimum.
struct Default
{
    uint8_t offset;
    int16_t value;
};
const Default kArpDefaults[] = {{kArpRate, 2}}; // off, 1/16, one octave
// The filter envelope: as it was before it had a page (the amp's attack and
// release, a 400 ms decay to a quarter); the drums' off until its amount is up
const Default kFenvDefaults[seq::kTracks][4] = {
    {{kFAttack, 1}, {kFDecay, 200}, {kFSustain, 0}, {kFRelease, 100}},
    {{kFAttack, 2}, {kFDecay, 400}, {kFSustain, 250}, {kFRelease, 80}},
    {{kFAttack, 5}, {kFDecay, 400}, {kFSustain, 250}, {kFRelease, 200}},
    {{kFAttack, 30}, {kFDecay, 400}, {kFSustain, 250}, {kFRelease, 600}},
};
const Default kLfoDefaults[] = {{kLfoRate, 700}, {kLfoDepth, 500}}; // off, sine, a bar, half
const Default kInsDefaults[] = {{kInsMix, 300}, {kInsA, 400}, {kInsB, 400}}; // off; a 1/8 delay
const Default kDrumDefaults[] = {{kCutoff, 1000}, {kDecay, 4000}, {kLevel, 850}, {kSend, 80}};
const Default kBassDefaults[] = {
    {kShape, synth::kSawSub}, {kCutoff, 330}, {kRes, 350}, {kEnv, 450}, {kAttack, 2},
    {kDecay, 250}, {kSustain, 400}, {kRelease, 80}, {kDrive, 250}, {kDetune, 5},
    {kGlide, 60}, {kLevel, 800}, {kSend, 40}, {kFilter, 1}};
const Default kLeadDefaults[] = {
    {kShape, synth::kSquare}, {kCutoff, 560}, {kRes, 250}, {kEnv, 350}, {kAttack, 5},
    {kDecay, 300}, {kSustain, 600}, {kRelease, 200}, {kDetune, 10}, {kGlide, 40},
    {kLevel, 650}, {kPan, 15}, {kSend, 300}};
const Default kChordDefaults[] = {
    {kShape, synth::kSaw}, {kCutoff, 450}, {kRes, 150}, {kEnv, 250}, {kAttack, 30},
    {kDecay, 600}, {kSustain, 500}, {kRelease, 600}, {kDetune, 15}, {kLevel, 750},
    {kPan, -15}, {kSend, 450}, {kChord, 1}};

constexpr int kMaxParams = 4 * kBlock + 20 + kInputs * kInputBlock;
rodeo::HostParam table[kMaxParams];
char             keys[kMaxParams][20];
Curve            curves[kMaxParams];
int              count = 0;

int16_t  value[kIds]; // by id
uint32_t rev = 0;

synth::Params synth_params[seq::kTracks];
TrackMix      mixes[seq::kTracks];
TrackMix      input_mixes[kInputs];
LfoSettings   lfos[seq::kTracks];
insert::Settings inserts[seq::kTracks];

int Index(int id)
{
    for(int i = 0; i < count; i++)
        if(table[i].id == id)
            return i;
    return -1;
}

void Add(int id, const char* key, int min, int max, const char* unit, const char* const* names,
         Curve curve)
{
    rodeo::HostParam& p = table[count];
    snprintf(keys[count], sizeof keys[count], "%s", key);
    p.id     = (uint16_t)id;
    p.key    = keys[count];
    p.min    = (int16_t)min;
    p.max    = (int16_t)max;
    p.def    = (int16_t)min;
    p.unit   = unit;
    p.names  = names;
    p.pot    = 0; // the pots follow the page: none is fixed
    curves[count++] = curve;
}

void AddTrack(int t, const Def* defs, int n, const Default* d, int nd)
{
    char key[20];
    for(int i = 0; i < n; i++)
    {
        snprintf(key, sizeof key, "%s.%s", kTrackNames[t], defs[i].name);
        Add(Id(t, defs[i].offset), key, defs[i].min, defs[i].max, defs[i].unit, defs[i].names,
            defs[i].curve);
    }
    for(int i = 0; i < nd; i++)
    {
        int k = Index(Id(t, d[i].offset));
        if(k >= 0)
            table[k].def = d[i].value;
    }
}

float Ms(int v)
{
    return v * 0.001f;
}

float Pm(int v) // per mille
{
    return v * 0.001f;
}

// The audio callback's copy of track t, from the values
void Apply(int t)
{
    synth::Params p;
    TrackMix      m;
    auto          v = [t](int offset) { return (int)value[Id(t, offset)]; };
    p.cutoff        = Pm(v(kCutoff));
    p.resonance     = Pm(v(kRes));
    p.drive         = Pm(v(kDrive));
    if(t == seq::kDrums)
    {
        p.layer      = synth::Layer::Sampler;
        p.filter     = synth::Filter::Ladder12; // the 12 dB ladder: stable at any cutoff (synth.cpp)
        p.sound      = v(kShape);
        p.tune       = (float)v(kDetune);
        p.attack     = 0.001f;
        p.env_amount = Pm(v(kEnv));
        // The decay shortens the hits; at the top, each sample plays out whole
        bool whole   = v(kDecay) >= 4000;
        p.decay      = Ms(v(kDecay));
        p.sustain    = whole ? 1.f : 0.f;
        p.release    = whole ? 0.05f : Ms(v(kDecay));
    }
    else
    {
        p.layer      = synth::Layer::Synth;
        p.shape      = v(kShape);
        p.env_amount = Pm(v(kEnv));
        p.attack     = Ms(v(kAttack));
        p.decay      = Ms(v(kDecay));
        p.sustain    = Pm(v(kSustain));
        p.release    = Ms(v(kRelease));
        p.detune     = v(kDetune) * 0.01f;
        p.glide      = Ms(v(kGlide));
        p.octave     = v(kOctave);
        p.filter     = (synth::Filter)v(kFilter);
        p.mono       = t != seq::kChords;
        if(HasOsc2(t))
        {
            p.osc2       = v(kOsc2);
            p.osc2_semi  = v(kOsc2Pitch_) + v(kOsc2Fine_) * 0.01f;
            p.osc2_level = Pm(v(kOsc2Level_));
        }
    }
    p.fattack   = Ms(v(kFAttack));
    p.fdecay    = Ms(v(kFDecay));
    p.fsustain  = Pm(v(kFSustain));
    p.frelease  = Ms(v(kFRelease));
    float level = Pm(v(kLevel));
    m.level     = level * level;
    m.pan       = 0.5f + v(kPan) * 0.005f;
    m.send      = Pm(v(kSend));
    synth_params[t] = p;
    mixes[t]        = m;
    LfoSettings l;
    l.dest  = v(kLfoDest);
    l.shape = v(kLfoShape);
    l.rate  = v(kLfoRate);
    l.depth = Pm(v(kLfoDepth));
    lfos[t] = l;
    insert::Settings ins;
    ins.type   = v(kInsType);
    ins.mix    = Pm(v(kInsMix));
    ins.a      = v(kInsA);
    ins.b      = v(kInsB);
    inserts[t] = ins;
}

void ApplyInput(int i)
{
    auto     v = [i](int offset) { return (int)value[InputId(i, offset)]; };
    TrackMix m;
    float    level = v(kInMute) ? 0.f : Pm(v(kInLevel));
    m.level        = level * level;
    m.pan          = 0.5f + v(kInPan) * 0.005f;
    m.send         = Pm(v(kInSend));
    input_mixes[i] = m;
}
} // namespace

void Init()
{
    count = 0;
    AddTrack(seq::kDrums, kDrumDefs, sizeof kDrumDefs / sizeof *kDrumDefs, kDrumDefaults,
             sizeof kDrumDefaults / sizeof *kDrumDefaults);
    const Default* defaults[] = {nullptr, kBassDefaults, kLeadDefaults, kChordDefaults};
    const int      ndefaults[] = {0, sizeof kBassDefaults / sizeof *kBassDefaults,
                                  sizeof kLeadDefaults / sizeof *kLeadDefaults,
                                  sizeof kChordDefaults / sizeof *kChordDefaults};
    for(int t = seq::kBass; t < seq::kTracks; t++)
    {
        int n = sizeof kSynthDefs / sizeof *kSynthDefs;
        if(t == seq::kChords)
        {
            char key[20];
            AddTrack(t, kSynthDefs, n, nullptr, 0);
            snprintf(key, sizeof key, "%s.%s", kTrackNames[t], kChordDef.name);
            Add(Id(t, kChord), key, kChordDef.min, kChordDef.max, kChordDef.unit,
                kChordDef.names, kChordDef.curve);
            AddTrack(t, kSynthDefs, 0, defaults[t], ndefaults[t]);
        }
        else
            AddTrack(t, kSynthDefs, n, defaults[t], ndefaults[t]);
    }
    for(int t = 0; t < seq::kTracks; t++)
        AddTrack(t, kFenvDefs, sizeof kFenvDefs / sizeof *kFenvDefs, kFenvDefaults[t], 4);
    for(int t = 0; t < seq::kTracks; t++)
        AddTrack(t, kLfoDefs, sizeof kLfoDefs / sizeof *kLfoDefs, kLfoDefaults,
                 sizeof kLfoDefaults / sizeof *kLfoDefaults);
    for(int t = seq::kBass; t < seq::kTracks; t++)
    {
        char key[20];
        AddTrack(t, kArpDefs, sizeof kArpDefs / sizeof *kArpDefs, kArpDefaults,
                 sizeof kArpDefaults / sizeof *kArpDefaults);
        snprintf(key, sizeof key, "%s.arpgate", kTrackNames[t]);
        Add(ArpGateId(t), key, 5, seq::kArpGateLegato, "%", nullptr, kLinear);
        table[count - 1].def = 50;
    }
    for(int t = seq::kBass; t < seq::kTracks; t++)
    {
        if(!HasOsc2(t))
            continue;
        struct
        {
            int         id;
            const char* name;
            int         min, max, def;
            const char* unit;
            const char* const* names;
        } const osc2[] = {
            {Id(t, kOsc2), "osc2", 0, synth::kOsc2Shapes - 1, synth::kOsc2Off, "", kOsc2Names},
            {Osc2Id(t, kOsc2Pitch), "osc2pitch", -24, 24, 0, "st", nullptr},
            {Osc2Id(t, kOsc2Fine), "osc2fine", -50, 50, 0, "cents", nullptr},
            {Osc2Id(t, kOsc2Level), "osc2level", 0, 1000, 500, PERMILLE, nullptr},
        };
        for(const auto& o : osc2)
        {
            char key[20];
            snprintf(key, sizeof key, "%s.%s", kTrackNames[t], o.name);
            Add(o.id, key, o.min, o.max, o.unit, o.names, kLinear);
            table[count - 1].def = (int16_t)o.def;
        }
    }
    for(int t = 0; t < seq::kTracks; t++)
        AddTrack(t, kInsDefs, sizeof kInsDefs / sizeof *kInsDefs, kInsDefaults,
                 sizeof kInsDefaults / sizeof *kInsDefaults);
    for(const GlobalDef& g : kGlobals)
    {
        Add(g.id, g.key, g.min, g.max, g.unit, g.names, kLinear);
        table[count - 1].def = g.def;
    }
    for(int i = 0; i < kInputs; i++)
        for(const InputDef& d : kInputDefs)
        {
            char key[20];
            snprintf(key, sizeof key, "%s.%s", kStripNames[i], d.name);
            Add(InputId(i, d.offset), key, d.min, d.max, d.unit, d.names, kLinear);
            table[count - 1].def = d.offset == kInPan ? (i % 2 ? 100 : -100) : 0;
        }
    Reset();
}

void Reset()
{
    for(auto& v : value)
        v = 0;
    for(int i = 0; i < count; i++)
        value[table[i].id] = table[i].def;
    for(int t = 0; t < seq::kTracks; t++)
        Apply(t);
    for(int i = 0; i < kInputs; i++)
        ApplyInput(i);
}

int Count()
{
    return count;
}

const rodeo::HostParam* Table()
{
    return table;
}

const rodeo::HostParam* Find(int id)
{
    int k = Index(id);
    return k >= 0 ? &table[k] : nullptr;
}

int Max(int id)
{
    if(id == Id(seq::kDrums, kShape))
    {
        int n = samples::Sounds();
        return n > 0 ? n - 1 : 0;
    }
    if(id == kPage)
        return PagesNow() - 1;
    const rodeo::HostParam* p = Find(id);
    return p ? p->max : 0;
}

uint32_t Rev()
{
    return rev;
}

int Get(int id)
{
    return id >= 0 && id < kIds ? value[id] : 0;
}

bool Set(int id, int v)
{
    const rodeo::HostParam* p = Find(id);
    if(!p)
        return false;
    int hi = Max(id);
    v      = v < p->min ? p->min : v > hi ? hi : v;
    if(value[id] != v && !Navigation(id))
        rev++;
    value[id] = (int16_t)v;
    if(id < kGlobal)
        Apply(id / kBlock);
    else if(id >= kInput)
        ApplyInput((id - kInput) / kInputBlock);
    // Each track remembers its page, and so do the Main page and the mixer: `page`
    // is the one showing's
    static int16_t page_of[seq::kTracks + 2] = {};
    int at = value[kMain] ? seq::kTracks + value[kMain] - 1 : value[kTrack];
    if(id == kPage)
        page_of[at] = (int16_t)v;
    if(id == kTrack || id == kMain)
        value[kPage] = (int16_t)(page_of[at] <= Max(kPage) ? page_of[at] : 0);
    return true;
}

int FromPot(int id, float x)
{
    int k = Index(id);
    if(k < 0)
        return 0;
    const rodeo::HostParam& p = table[k];
    int   hi = Max(id);
    x        = x < 0.f ? 0.f : x > 1.f ? 1.f : x;
    if(id % kBlock == kLfoRate && id < kGlobal)
        return lfo::RateFromPot(x); // detents at the synced divisions
    if(id % kBlock == kInsA && id < kGlobal && value[id - kInsA + kInsType] == insert::kDelay)
        return lfo::RateFromPot(x * insert::kDelayTimeMax / lfo::kRateMax); // a delay's time: detents too
    if(curves[k] == kExp)
    {
        float lo = p.min > 0 ? (float)p.min : 1.f;
        float v  = lo * powf((float)hi / lo, x);
        return (int)lroundf(p.min > 0 ? v : v - 1.f);
    }
    return p.min + (int)lroundf(x * (hi - p.min));
}

void Describe(int id, char* buf, size_t n)
{
    const rodeo::HostParam* p = Find(id);
    if(!p)
    {
        snprintf(buf, n, "no parameter %d", id);
        return;
    }
    int  v = value[id];
    char what[32];
    snprintf(what, sizeof what, "%s", p->key);
    for(char* c = what; *c; c++)
        if(*c == '.')
            *c = ' ';
    if(id < kGlobal && (id % kBlock == kInsA || id % kBlock == kInsB))
    {
        int type = value[id - id % kBlock + kInsType];
        if(id % kBlock == kInsA && type == insert::kDelay)
        {
            if(const char* name = lfo::RateName(v))
                snprintf(buf, n, "%s delay: %s", what, name);
            else
                snprintf(buf, n, "%s delay: %d ms", what, (int)lroundf(lfo::Beats(v) * 60000.f / Get(kTempo)));
        }
        else if(id % kBlock == kInsA)
            snprintf(buf, n, "%s rate: %.2f Hz", what, insert::RateHz(v));
        else
            snprintf(buf, n, "%s %s: %d %%", what, type == insert::kDelay ? "feedback" : "depth", (v + 5) / 10);
        return;
    }
    if(id < kGlobal && id % kBlock == kLfoRate)
    {
        if(const char* name = lfo::RateName(v))
            snprintf(buf, n, "%s: %s", what, name);
        else
            snprintf(buf, n, "%s: %.2f Hz", what, Get(kTempo) / 60.f / lfo::Beats(v));
        return;
    }
    if(id == Id(seq::kDrums, kShape))
        snprintf(buf, n, "%s: %s", what,
                 samples::Sounds() > 0 ? samples::GetSound(v).name : "(no card)");
    else if(p->names)
        snprintf(buf, n, "%s: %s", what, p->names[v - p->min]);
    else if(id < kGlobal && id % kBlock == kArpGate && v >= seq::kArpGateLegato)
        snprintf(buf, n, "%s: legato", what);
    else if(!strcmp(p->unit, PERMILLE))
        snprintf(buf, n, "%s: %d %%", what, (v + 5) / 10);
    else
        snprintf(buf, n, "%s: %d%s%s", what, v, p->unit[0] ? " " : "", p->unit);
}

const synth::Params& Synth(int track)
{
    return synth_params[track];
}

const TrackMix& Mix(int track)
{
    return mixes[track];
}

const TrackMix& InputMix(int i)
{
    return input_mixes[i];
}

const LfoSettings& Lfo(int track)
{
    return lfos[track];
}

const insert::Settings& Insert(int track)
{
    return inserts[track];
}

namespace
{
// The pages, by track: a name and the four sliders' offsets in the track's
// block (kFxTime, the shared send's size, is a global: kMixSize stands for it)
constexpr uint8_t kMixSize = 0xFF;
struct Page
{
    const char* name;
    uint8_t     offset[4];
};
const Page kEnvelopePage  = {"ENVELOPE", {kAttack, kDecay, kSustain, kRelease}};
const Page kFilterPage    = {"FILTER", {kCutoff, kRes, kEnv, kDrive}};
const Page kFilterEnvPage = {"FILTER ENV", {kFAttack, kFDecay, kFSustain, kFRelease}};
const Page kArpPage       = {"ARP", {kArpMode, kArpRate, kArpOctaves, kArpGate}};
const Page kLfoPage       = {"LFO", {kLfoDest, kLfoShape, kLfoRate, kLfoDepth}};
const Page kFxPage        = {"FX", {kInsType, kInsA, kInsB, kInsMix}};
const Page kMixPage       = {"MIX", {kLevel, kPan, kSend, kMixSize}};
const Page kDrumPages[]   = {{"KIT", {kShape, kDetune, kDecay, kLevel}}, kFilterPage, kFilterEnvPage,
                             kLfoPage, kFxPage, kMixPage};
const Page kBassPages[]   = {kEnvelopePage, kFilterPage, kFilterEnvPage,
                             {"OSC", {kShape, kDetune, kOctave, kGlide}},
                             {"OSC 2", {kOsc2, kOsc2Pitch_, kOsc2Fine_, kOsc2Level_}},
                             kArpPage, kLfoPage, kFxPage, kMixPage};
// The chords glide nowhere: OSC's fourth slider is the chord's shape
const Page kChordPages[]  = {kEnvelopePage, kFilterPage, kFilterEnvPage,
                             {"OSC", {kShape, kDetune, kOctave, kChord}},
                             kArpPage, kLfoPage, kFxPage, kMixPage};

const Page* PagesOf(int track, int* n)
{
    if(track == seq::kDrums)
        return *n = sizeof kDrumPages / sizeof *kDrumPages, kDrumPages;
    if(track == seq::kChords)
        return *n = sizeof kChordPages / sizeof *kChordPages, kChordPages;
    return *n = sizeof kBassPages / sizeof *kBassPages, kBassPages; // bass and lead
}
} // namespace

int Pages(int track)
{
    int n;
    PagesOf(track, &n);
    return n;
}

const char* PageName(int track, int page)
{
    int         n;
    const Page* pages = PagesOf(track, &n);
    return page >= 0 && page < n ? pages[page].name : "?";
}

int PagesNow()
{
    return value[kMain] == kOnMixer ? kMixerPages : value[kMain] ? kMainPages : Pages(value[kTrack]);
}

const char* PageNow()
{
    static const char* const kMainNames[kMainPages] = {"PLAY", "SETUP", "OUTPUT"};
    static const char* const kMixerNames[kMixerPages] = {"LEVEL", "PAN", "SEND"};
    int page = value[kPage];
    if(value[kMain] == kOnMixer)
        return page >= 0 && page < kMixerPages ? kMixerNames[page] : "?";
    if(value[kMain])
        return page >= 0 && page < kMainPages ? kMainNames[page] : "?";
    return PageName(value[kTrack], page);
}

int SliderNow(int k)
{
    static const int16_t kMainIds[kMainPages][4] = {{kTempo, kSwing, kMeter, kBars},
                                                    {kMaster, kFxType, kSync, kTrsOut},
                                                    {kHdmi, -1, -1, -1}};
    int page = value[kPage];
    if(!value[kMain])
        return PageParam(value[kTrack], page, k);
    if(value[kMain] == kOnMixer)
        return k >= 0 && k < kInputs ? StripParam(k, page) : -1;
    if(page < 0 || page >= kMainPages || k < 0 || k > 3)
        return -1;
    return kMainIds[page][k];
}

int StripParam(int strip, int page)
{
    static const uint8_t kIn[kMixerPages]  = {kInLevel, kInPan, kInSend};
    static const uint8_t kTrk[kMixerPages] = {kLevel, kPan, kSend};
    if(strip < 0 || strip >= kStrips || page < 0 || page >= kMixerPages)
        return -1;
    if(strip == kMasterStrip)
        return page == 0 ? (int)kMaster : -1;
    return strip < kTrackStrip ? InputId(strip, kIn[page]) : Id(strip - kTrackStrip, kTrk[page]);
}

int PageParam(int track, int page, int k)
{
    int         n;
    const Page* pages = PagesOf(track, &n);
    if(page < 0 || page >= n || k < 0 || k > 3)
        return -1;
    int offset = pages[page].offset[k];
    return offset == kMixSize ? kFxTime : Id(track, offset);
}
} // namespace params
