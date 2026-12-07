// rodeo-demo over MIDI: rodeo-demo's side of the SDK's host protocol, its CC map
// both ways, and the TRS jack's share of it. See remote.h and
// planning/RODEO_DEMO_MIDI_PROTOCOL.md.
#include "remote.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "daisy_seed.h"
#include "host.h"
#include "tusb.h"
#include "usb_port.h"
#include "cc.h"
#include "disk.h"
#include "panel.h"
#include "params.h"
#include "presets.h"
#include "samples.h"
#include "trs.h"

#ifndef BUILD_ID
#define BUILD_ID "unknown"
#endif

namespace remote
{
namespace
{
// rodeo-demo's own commands, in the range the SDK leaves to a firmware
enum Cmd : uint8_t
{
    kPresets = 0x20, // the preset list
    kLoad    = 0x21, // load preset n: two 7-bit bytes, low first
    kSounds  = 0x22, // the sounds on the card
    kSave    = 0x23, // save the sound as a preset: its name, ASCII; none: over the current one
    kRemove  = 0x24, // delete preset n from the card: two 7-bit bytes, low first
};

// The channel Rodeo's CCs and Program Changes go out on: 1. It listens on all.
constexpr uint8_t kChannel = 0;

void (*say)(const char*) = nullptr;
synth::Params* params    = nullptr;

// One Host for USB and one for the TRS jack, each answering where it was asked
rodeo::Host usb, jack;
uint8_t     usb_memory[rodeo::Host::kMemory] DSY_SDRAM_BSS; // out of DTCM, which holds the stack
uint8_t     jack_memory[rodeo::Host::kMemory] DSY_SDRAM_BSS;

char said[96];

// What a set did, to the serial port and back to the computer
void Tell(const char* s)
{
    if(s)
        say(s);
}

// The preset list, as the reply to cmd: 0x60 for the list, a save and a removal
// alike, so a computer keeps one copy of it
void PresetList(rodeo::Host& h, uint8_t cmd)
{
    rodeo::HostWriter& w = h.Begin(cmd | rodeo::Host::kReply);
    w.Add("{\"presets\":[");
    for(int i = 0; i < presets::Count(); i++)
    {
        w.Add("%s\"", i ? "," : "");
        w.Name(presets::Name(i));
        w.Add("\"");
    }
    w.Add("],\"current\":%d}", panel::Preset());
    h.End();
}

// Why the card can't be written now, or null
const char* CardBusy()
{
    if(disk::Active())
        return "the card is the computer's (disk mode)";
    if(!samples::GetStats().card)
        return "no SD card";
    return nullptr;
}

struct App : rodeo::HostApp
{
    int Get(const rodeo::HostParam& p) override { return params::Get(p, *params); }
    // As if its control had moved there (panel::Set): a pot's is held until the pot moves
    void Set(const rodeo::HostParam& p, int v) override { Tell(panel::Set(p.id, v, *params)); }
    int  Max(const rodeo::HostParam& p) override { return params::Max(p); }
    uint32_t Held() override { return panel::Held(); }

    void Hello(rodeo::HostWriter& w) override { w.Add(",\"voices\":%d", synth::kVoices); }

    void State(rodeo::HostWriter& w) override
    {
        samples::Stats s    = samples::GetStats();
        int            card = disk::Active() ? 2 : s.card ? 1 : 0;
        w.Add(",\"preset\":%d,\"name\":\"", panel::Preset());
        w.Name(panel::Preset() >= 0 ? presets::Name(panel::Preset()) : "");
        w.Add("\",\"voices\":%d,\"card\":%d,\"sounds\":%d,\"loaded\":%d,\"samples\":%d,"
              "\"panel\":%d",
              synth::Active(), card, s.sounds, s.loaded, s.samples, panel::Found() ? 1 : 0);
    }

    bool Command(uint8_t cmd, const uint8_t* data, size_t len, rodeo::Host& h) override
    {
        switch(cmd)
        {
            case kPresets: PresetList(h, cmd); return true;
            case kLoad:
                if(len >= 2)
                {
                    int i = data[0] | (data[1] << 7);
                    if(const char* s = panel::LoadPreset(i, *params))
                        say(s);
                    else
                        h.Error("no preset %d", i);
                }
                return true;
            case kSounds:
            {
                rodeo::HostWriter& w = h.Begin(cmd | rodeo::Host::kReply);
                w.Add("{\"sounds\":[");
                for(int i = 0; i < samples::Sounds(); i++)
                {
                    const samples::Sound& s = samples::GetSound(i);
                    w.Add("%s{\"name\":\"", i ? "," : "");
                    w.Name(s.name);
                    w.Add("\",\"kit\":%d,\"ready\":%d}", s.kit ? 1 : 0, s.ready ? 1 : 0);
                }
                w.Add("]}");
                h.End();
                return true;
            }
            case kSave:
            {
                char name[32];
                size_t n = len < sizeof name - 1 ? len : sizeof name - 1;
                memcpy(name, data, n);
                name[n] = 0;
                const char* error = nullptr;
                if(!Save(name, &error))
                    h.Error("%s", error);
                else
                    PresetList(h, kPresets); // the new list as 0x60, the saved one current
                return true;
            }
            case kRemove:
                if(len >= 2)
                {
                    int         i     = data[0] | (data[1] << 7);
                    const char* error = CardBusy();
                    char        name[32];
                    snprintf(name, sizeof name, "%s", presets::Name(i));
                    if(!error && presets::Remove(i, &error))
                    {
                        panel::Removed(i);
                        snprintf(said, sizeof said, "removed preset: %s", name);
                        say(said);
                        PresetList(h, kPresets);
                    }
                    else
                        h.Error("%s", error ? error : "can't remove it");
                }
                return true;
        }
        return false;
    }
} app;

//------------- Channel messages out: CCs and Program Change -------------//

// What's waiting for one way out. A CC waiting is replaced by a newer value of
// the same CC, so a pot turned while the line is busy sends where it ended up.
// They go between the Host's messages, never inside one: a channel message in
// the middle of SysEx would end it.
struct Out
{
    int8_t cc[128];
    int    pc       = -1;
    bool   any      = false;
    bool   in_sysex = false; // part way through a Host message

    Out() { Clear(); }
    void Clear()
    {
        memset(cc, -1, sizeof cc);
        pc  = -1;
        any = false;
    }
    void Cc(int n, int v)
    {
        cc[n] = (int8_t)v;
        any   = true;
    }

    // Send what's waiting through put(bytes, n), which says whether it took
    // them. False if it stopped for want of room; the rest waits.
    template <typename Put>
    bool Flush(Put put)
    {
        if(!any)
            return true;
        if(pc >= 0)
        {
            uint8_t m[2] = {(uint8_t)(0xC0 | kChannel), (uint8_t)pc};
            if(!put(m, 2))
                return false;
            pc = -1;
        }
        for(int n = 0; n < 128; n++)
            if(cc[n] >= 0)
            {
                uint8_t m[3] = {(uint8_t)(0xB0 | kChannel), (uint8_t)n, (uint8_t)cc[n]};
                if(!put(m, 3))
                    return false;
                cc[n] = -1;
            }
        any = false;
        return true;
    }
};
Out to_usb, to_jack;

// The last value each CC was sent with, the parameter's value then, and which
// way it last moved, so a pot resting on the edge between two values doesn't
// send them by turns
int8_t  last[128];
int8_t  last_way[128];
int16_t last_value[128];

bool UsbPut(const uint8_t* m, size_t n)
{
    uint8_t packet[4] = {(uint8_t)(m[0] >> 4), m[0], m[1], n > 2 ? m[2] : (uint8_t)0};
    return tud_midi_packet_write(packet);
}

bool JackPut(const uint8_t* m, size_t n)
{
    return trs::Write(m, n);
}

// The USB side: the Host's messages and ours, as fast as the computer takes them
void UsbTask(uint32_t now, int cpu)
{
    bool mounted = tud_midi_mounted();
    usb.Connected(mounted);
    usb.Task(now, cpu);
    if(!mounted)
    {
        to_usb.Clear();
        to_usb.in_sysex = false;
    }
    else
        for(;;)
        {
            if(!to_usb.in_sysex && to_usb.any)
            {
                if(!to_usb.Flush(UsbPut))
                    break;
                continue;
            }
            uint8_t packet[4];
            if(!usb.Peek(packet) || !tud_midi_packet_write(packet))
                break;
            usb.Pop();
            to_usb.in_sysex = (packet[0] & 0x0F) == 0x4;
        }
    if(usb.DfuRequested())
        rodeo::RebootToBootloader(); // lets the reply leave first
}

// The jack's side: the same, at 31250 baud. The Host only writes the state for
// the stream when what it wrote last has gone, so the line carries the newest
// state rather than a queue of old ones.
void JackTask(uint32_t now, int cpu)
{
    uint8_t packet[4];
    jack.Connected(true); // no way to know who's listening: the Host only answers
    if(!jack.Peek(packet))
        jack.Task(now, cpu);
    for(;;)
    {
        if(!to_jack.in_sysex && to_jack.any)
        {
            if(!to_jack.Flush(JackPut))
                break;
            continue;
        }
        if(!jack.Peek(packet))
            break;
        uint8_t cin = packet[0] & 0x0F;
        size_t  n   = cin == 0x4 ? 3 : cin - 0x4;
        if(!trs::Write(packet + 1, n))
            break;
        jack.Pop();
        to_jack.in_sysex = cin == 0x4;
    }
    trs::Pump();
    if(jack.DfuRequested())
        rodeo::RebootToBootloader();
}
} // namespace

void Init(void (*s)(const char*), synth::Params& p, const rodeo::SatChain& chain)
{
    say    = s;
    params = &p;
    memset(last, -1, sizeof last);
    memset(last_way, 0, sizeof last_way);
    params::Init();
    rodeo::Host::Config cfg;
    cfg.firmware    = "rodeo-demo";
    cfg.build       = BUILD_ID;
    cfg.params      = params::Table();
    cfg.count       = params::Count();
    cfg.app         = &app;
    cfg.chain       = &chain;
    cfg.memory      = usb_memory;
    cfg.memory_size = sizeof usb_memory;
    usb.Init(cfg);
    cfg.memory      = jack_memory;
    cfg.memory_size = sizeof jack_memory;
    jack.Init(cfg);
}

bool Packet(const uint8_t packet[4])
{
    return usb.Receive(packet, daisy::System::GetNow());
}

void JackSysex(const uint8_t* m, size_t n)
{
    // As USB-MIDI packets, which is what the Host reads
    uint32_t now = daisy::System::GetNow();
    for(size_t i = 0; i < n; i += 3)
    {
        size_t  k         = n - i < 3 ? n - i : 3;
        bool    end       = i + k == n;
        uint8_t packet[4] = {(uint8_t)(end ? 0x4 + k : 0x4), m[i], k > 1 ? m[i + 1] : (uint8_t)0,
                             k > 2 ? m[i + 2] : (uint8_t)0};
        jack.Receive(packet, now);
    }
}

bool Cc(int n, int v)
{
    const cc::Map* m = cc::ForCc(n);
    if(!m)
        return false;
    Tell(panel::Set(m->id, cc::ToValue(*m, v, m->id == 12 ? samples::Sounds() : -1), *params));
    return true;
}

void Panel(const synth::Params& was, const synth::Params& now, bool loaded)
{
    if(loaded)
    {
        // A held E1 turn loaded a preset: its Program Change says all of it
        if(panel::Preset() >= 0 && panel::Preset() < 128)
            to_usb.pc = to_jack.pc = panel::Preset(), to_usb.any = to_jack.any = true;
        return;
    }
    for(int i = 0; i < cc::Count(); i++)
    {
        const cc::Map&      m    = cc::At(i);
        const params::Info* info = params::Find(m.id);
        if(!info)
            continue;
        int a = params::Get(*info, was), b = params::Get(*info, now);
        if(a == b)
            continue;
        int v = cc::ToCc(m, b, m.id == 12 ? samples::Sounds() : -1);
        int d = v - last[m.cc];
        if(d == 0)
            continue;
        int way = d > 0 ? 1 : -1;
        // A pot turned back the way it came waits for a second step, in the CC
        // and in the parameter both: sustain's 0..100 steps coarser than CC
        // 109's 0..127, so its 49 <-> 50 % is CC 62 <-> 64, two at once
        if(info->pot && last[m.cc] >= 0 && way != last_way[m.cc]
           && (abs(d) < 2 || abs(b - last_value[m.cc]) < 2))
            continue;
        last[m.cc]       = (int8_t)v;
        last_way[m.cc]   = (int8_t)way;
        last_value[m.cc] = (int16_t)b;
        to_usb.Cc(m.cc, v);
        to_jack.Cc(m.cc, v);
    }
}

void Task(int cpu)
{
    uint32_t now = daisy::System::GetNow();
    UsbTask(now, cpu);
    JackTask(now, cpu);
}

void Said(const char* s)
{
    usb.Say(s);
    jack.Say(s);
}

bool Save(const char* name, const char** error)
{
    const char* e = CardBusy();
    if(!e && !name[0])
    {
        if(panel::Preset() >= 0)
            name = presets::Name(panel::Preset());
        else
            e = "no preset loaded to save over: give it a name";
    }
    // Copied: saving over the current preset rewrites the list's own name
    char keep[32];
    snprintf(keep, sizeof keep, "%s", name);
    int i = e ? -1 : presets::Save(keep, *params, &e);
    if(i < 0)
    {
        if(error)
            *error = e;
        return false;
    }
    panel::LoadPreset(i, *params); // the saved one is current, its pots held as a preset's
    snprintf(said, sizeof said, "saved preset %d: %s", i + 1, presets::Name(i));
    say(said);
    return true;
}
} // namespace remote
