// rodeo-groovebox over MIDI. See remote.h.
#include "remote.h"

#include <math.h>
#include <stdio.h>
#include "daisy_seed.h"
#include "host.h"
#include "panel.h"
#include "params.h"
#include "samples.h"
#include "sound.h"
#include "store.h"
#include "synth.h"
#include "tusb.h"
#include "usb_port.h"

#ifndef BUILD_ID
#define BUILD_ID "unknown"
#endif

namespace remote
{
namespace
{
enum Cmd : uint8_t
{
    kPattern   = 0x20,
    kSetStep   = 0x21,
    kOp        = 0x22,
    kKits      = 0x23,
    kSave      = 0x24,
    kLoad      = 0x25,
    kTransport = 0x26,
    kScope     = 0x27,
    kProfile   = 0x28,
    kSelect    = 0x29,
    kMute      = 0x2A,
    kMeters    = 0x2B,
};

void (*say)(const char*) = nullptr;
seq::Sequencer* sq       = nullptr;

rodeo::Host host;
// Three times the SDK's: a pattern of 64 drum steps is about 5 KB, and the screen
// asks for all four tracks' at once
uint8_t memory[3 * rodeo::Host::kMemory] DSY_SDRAM_BSS;

// The MIDI out, from the audio callback: single producer, single consumer
struct Msg
{
    uint8_t status, d1, d2;
};
constexpr uint32_t kOut = 128;
Msg                out[kOut];
volatile uint32_t  out_head = 0, out_tail = 0;
uint32_t           out_dropped = 0;

bool in_sysex = false; // the last packet sent opened or continued a SysEx

void Pattern(rodeo::Host& h, uint8_t reply, int t, int n)
{
    const seq::Pattern& p = sq->Get(t, n);
    rodeo::HostWriter&  w = h.Begin(reply);
    w.Add("{\"t\":%d,\"n\":%d,\"rev\":%lu,\"len\":%d,\"s\":[", t, n, (unsigned long)sq->Rev(t),
          p.len);
    for(int i = 0; i < seq::kSteps; i++)
    {
        const seq::Step& s = p.s[i];
        if(s.note == 0)
            w.Add("%s[0]", i ? "," : "");
        else if(t == seq::kChords || (t != seq::kDrums && (s.more[0] || s.more[1])))
            // and its other two notes, the three notes' velocities, their gates (a
            // bass or lead step, only when it holds notes for its arpeggiator)
            w.Add("%s[%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d]", i ? "," : "", s.note, s.vel, s.gate, s.flags,
                  s.more[0], s.more[1], s.vels[0], s.vels[1], s.vels[2], s.gates[0], s.gates[1], s.gates[2]);
        else if(t == seq::kDrums) // and the eight lanes' velocities, then their gates
            w.Add("%s[%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d]", i ? "," : "", s.note, s.vel,
                  s.gate, s.flags, s.vels[0], s.vels[1], s.vels[2], s.vels[3], s.vels[4], s.vels[5], s.vels[6],
                  s.vels[7], s.gates[0], s.gates[1], s.gates[2], s.gates[3], s.gates[4], s.gates[5], s.gates[6],
                  s.gates[7]);
        else
            w.Add("%s[%d,%d,%d,%d]", i ? "," : "", s.note, s.vel, s.gate, s.flags);
    }
    w.Add("]}");
    h.End();
}

bool Valid(int t, int n)
{
    return t >= 0 && t < seq::kTracks && n >= 0 && n < seq::kPatterns;
}

struct App : rodeo::HostApp
{
    int  Get(const rodeo::HostParam& p) override { return params::Get(p.id); }
    void Set(const rodeo::HostParam& p, int v) override
    {
        params::Set(p.id, v);
        char buf[96];
        params::Describe(p.id, buf, sizeof buf);
        say(buf);
    }
    int Max(const rodeo::HostParam& p) override { return params::Max(p.id); }

    void Hello(rodeo::HostWriter& w) override
    {
        w.Add(",\"voices\":%d,\"tracks\":%d,\"steps\":%d,\"patterns\":%d,\"lanes\":%d",
              synth::kVoices, seq::kTracks, seq::kSteps, seq::kPatterns, seq::kLanes);
    }

    void State(rodeo::HostWriter& w) override
    {
        const panel::Cursor& c = panel::GetCursor();
        // No playhead here: it would change every step and keep the stream busy
        // while the pattern plays. MIDI clock and Start carry it (remote.h).
        int track = params::Get(params::kTrack);
        w.Add(",\"play\":%d,\"rec\":%d,\"cur\":%d,\"lane\":%d,\"pitch\":%d", sq->Playing() ? 1 : 0,
              c.rec ? 1 : 0, c.step, c.lane, c.note[track]);
        w.Add(",\"pat\":[%d,%d,%d,%d],\"next\":[%d,%d,%d,%d]", sq->PatternOf(0), sq->PatternOf(1),
              sq->PatternOf(2), sq->PatternOf(3), sq->Queued(0), sq->Queued(1), sq->Queued(2),
              sq->Queued(3));
        int mute = 0;
        for(int t = 0; t < seq::kTracks; t++)
            mute |= sq->Muted(t) << t;
        w.Add(",\"from\":[%ld,%ld,%ld,%ld]", (long)sq->From(0), (long)sq->From(1), (long)sq->From(2),
              (long)sq->From(3));
        w.Add(",\"mute\":%d,\"rev\":[%lu,%lu,%lu,%lu],\"kit\":\"", mute, (unsigned long)sq->Rev(0),
              (unsigned long)sq->Rev(1), (unsigned long)sq->Rev(2), (unsigned long)sq->Rev(3));
        int kit = params::Get(params::Id(seq::kDrums, params::kShape));
        w.Name(samples::Sounds() > kit ? samples::GetSound(kit).name : "");
        w.Add("\",\"panel\":%d,\"resets\":%lu,\"shed\":%d", panel::Found() ? 1 : 0,
              (unsigned long)synth::recoveries, sound::Shedding() ? 1 : 0);
    }

    bool Command(uint8_t cmd, const uint8_t* d, size_t len, rodeo::Host& h) override
    {
        uint8_t reply = cmd | rodeo::Host::kReply;
        switch(cmd)
        {
            case kPattern:
                if(len < 2 || !Valid(d[0], d[1]))
                    h.Error("pattern: track and pattern");
                else
                    Pattern(h, reply, d[0], d[1]);
                return true;
            case kSetStep:
                if(len < 8 || !Valid(d[0], d[1]) || d[2] >= seq::kSteps)
                    h.Error("set step: track, pattern, step, note (2), velocity, gate, flags");
                else
                {
                    seq::Step s;
                    s.note  = (uint8_t)(d[3] | (d[4] << 7));
                    s.vel   = d[5];
                    s.gate  = d[6];
                    s.flags = d[7];
                    // then, by track, what else the step holds; then the gate's
                    // high 7 bits and each note's own gate, two 7-bit bytes, low first
                    int at    = d[0] == seq::kChords ? 13 : d[0] == seq::kDrums ? 16 : 8;
                    int notes = d[0] == seq::kChords ? seq::kChordMax : d[0] == seq::kDrums ? seq::kLanes : 0;
                    if(d[0] == seq::kChords && len >= 10) // its other two notes, then velocities
                    {
                        s.more[0] = d[8], s.more[1] = d[9];
                        for(int i = 0; i < 3 && 10 + i < (int)len; i++)
                            s.vels[i] = d[10 + i];
                    }
                    if(d[0] == seq::kDrums) // the lanes' velocities
                    {
                        for(int i = 0; i < seq::kLanes && 8 + i < (int)len; i++)
                            s.vels[i] = d[8 + i];
                    }
                    if(at < (int)len)
                        s.gate = (uint16_t)(d[6] | (d[at] << 7));
                    for(int i = 0; i < notes && at + 2 + 2 * i < (int)len; i++)
                        s.gates[i] = (uint16_t)(d[at + 1 + 2 * i] | (d[at + 2 + 2 * i] << 7));
                    sq->SetStep(d[0], d[1], d[2], s);
                    Pattern(h, reply, d[0], d[1]);
                }
                return true;
            case kOp:
                if(len < 4 || !Valid(d[0], d[1]))
                    h.Error("pattern op: track, pattern, op, argument");
                else
                {
                    switch(d[2])
                    {
                        case 0: sq->Clear(d[0], d[1]); break;
                        case 1: sq->Copy(d[0], d[1], d[3]); break;
                        case 2: sq->Shift(d[0], d[1], -1); break;
                        case 3: sq->Shift(d[0], d[1], 1); break;
                        case 4: sq->SetLength(d[0], d[1], d[3]); break;
                        default: h.Error("no pattern op %d", d[2]); return true;
                    }
                    Pattern(h, reply, d[0], d[2] == 1 ? d[3] % seq::kPatterns : d[1]);
                }
                return true;
            case kKits:
            {
                rodeo::HostWriter& w = h.Begin(reply);
                w.Add("{\"kits\":[");
                for(int i = 0; i < samples::Sounds(); i++)
                {
                    w.Add("%s\"", i ? "," : "");
                    w.Name(samples::GetSound(i).name);
                    w.Add("\"");
                }
                w.Add("],\"lanes\":%d,\"first\":%d}", seq::kLanes, seq::kKitFirstNote);
                h.End();
                return true;
            }
            case kSave:
            case kLoad:
            {
                int  slot = len ? d[0] : 0;
                bool ok   = cmd == kSave ? store::Save(slot, *sq) : store::Load(slot, *sq);
                if(!ok)
                    h.Error("%s slot %d: %s", cmd == kSave ? "save" : "load", slot,
                            samples::GetStats().card ? "failed" : "no card");
                else
                {
                    rodeo::HostWriter& w = h.Begin(reply);
                    w.Add("{\"ok\":1,\"slot\":%d}", slot);
                    h.End();
                }
                return true;
            }
            case kScope:
            {
                // payload: how many points (to 256) and over how many samples, as
                // two 7-bit bytes each, low first; by default 128 over 1024
                int n    = len >= 2 ? d[0] | (d[1] << 7) : 128;
                int span = len >= 4 ? d[2] | (d[3] << 7) : 1024;
                n        = n < 8 ? 8 : n > 256 ? 256 : n;
                static int points[256];
                int        t = sound::Scope(points, n, span);
                rodeo::HostWriter& w = h.Begin(reply);
                // and the selected track's LFO: where in its cycle, and its value, in thousandths
                int sel = params::Get(params::kTrack);
                w.Add("{\"t\":%d,\"v\":%d,\"lp\":%d,\"lv\":%d,\"s\":[", t, sound::Active(),
                      (int)(sound::LfoPhase(sel) * 1000.0), (int)lroundf(sound::LfoValue(sel) * 1000.f));
                for(int k = 0; k < n; k++)
                    w.Add("%s%d", k ? "," : "", points[k]);
                w.Add("]}");
                h.End();
                return true;
            }
            case kProfile:
            {
                auto               p = sound::prof.Latest();
                rodeo::HostWriter& w = h.Begin(reply);
                w.Add("{\"mhz\":%d,\"avg\":%d,\"peak\":%d,\"blocks\":%lu,\"shed\":%d,\"s\":{",
                      (int)(daisy::System::GetSysClkFreq() / 1000000), (int)lroundf(p.total * 1000.f),
                      (int)lroundf(p.peak * 1000.f), (unsigned long)p.blocks, sound::Shedding() ? 1 : 0);
                for(int i = 0; i < sound::kSections; i++)
                    w.Add("%s\"%s\":%d", i ? "," : "", sound::SectionName(i),
                          (int)lroundf(p.share[i] * 1000.f));
                w.Add("}}");
                h.End();
                return true;
            }
            case kSelect: // as the panel's pattern encoder: at the next bar while playing
                if(len < 2 || !Valid(d[0], d[1]))
                    h.Error("select: track and pattern");
                else
                    sq->Select(d[0], d[1]);
                return true;
            case kMute:
                if(len < 2 || !Valid(d[0], 0))
                    h.Error("mute: track and 0 or 1");
                else
                    sq->SetMute(d[0], d[1] != 0);
                return true;
            case kMeters:
            {
                float peak[sound::kMeters];
                sound::Meters(peak);
                rodeo::HostWriter& w = h.Begin(reply);
                for(int i = 0; i < sound::kMeters; i++)
                {
                    const char* sep = i == 0                      ? "{\"in\":["
                                      : i == params::kTrackStrip  ? "],\"tr\":["
                                      : i == params::kMasterStrip ? "],\"out\":["
                                                                  : ",";
                    w.Add("%s%d", sep, (int)lroundf(fminf(peak[i], 9.999f) * 1000.f));
                }
                w.Add("]}");
                h.End();
                return true;
            }
            case kTransport:
                if(len < 1)
                    return true;
                switch(d[0])
                {
                    case 0: sq->Stop(); break;
                    case 1: sq->Play(); break;
                    case 2: panel::SetRecord(false); break;
                    case 3: panel::SetRecord(true); break;
                }
                return true;
        }
        return false;
    }
} app;

bool WritePacket(const uint8_t pk[4])
{
    return tud_midi_packet_write(pk);
}
} // namespace

void Init(void (*s)(const char*), seq::Sequencer& sequencer, const rodeo::SatChain& chain)
{
    say = s;
    sq  = &sequencer;
    rodeo::Host::Config cfg;
    cfg.firmware    = "rodeo-groovebox";
    cfg.build       = BUILD_ID;
    cfg.params      = params::Table();
    cfg.count       = params::Count();
    cfg.app         = &app;
    cfg.chain       = &chain;
    cfg.memory      = memory;
    cfg.memory_size = sizeof memory;
    host.Init(cfg);
}

bool Packet(const uint8_t packet[4])
{
    return host.Receive(packet, daisy::System::GetNow());
}

void Queue(uint8_t status, uint8_t d1, uint8_t d2)
{
    if(out_head - out_tail >= kOut)
    {
        out_dropped++;
        return;
    }
    out[out_head % kOut] = {status, d1, d2};
    __sync_synchronize();
    out_head = out_head + 1;
}

void Task(int cpu, void (*trs)(const uint8_t* bytes, int n))
{
    uint32_t now = daisy::System::GetNow();
    bool     usb = tud_midi_mounted();
    host.Connected(usb);
    host.Task(now, cpu);

    if(!usb)
        in_sysex = false; // the host's queue went with the computer: nothing is half sent

    // The sequencer's MIDI first: it's the one in a hurry, but nothing goes in
    // the middle of a SysEx message, clock included. MIDI allows a real-time byte
    // there, but mido throws away a SysEx with one inside, without a word: about
    // half of the 8 KB hello replies, with clock running. A reply takes ~20 ms,
    // so a clock tick can wait that long while the computer asks for something.
    while(out_tail != out_head)
    {
        __sync_synchronize();
        Msg  m        = out[out_tail % kOut];
        bool realtime = m.status >= 0xF8;
        if(usb)
        {
            if(in_sysex)
                break;
            uint8_t pk[4];
            if(realtime)
                pk[0] = 0x0F, pk[1] = m.status, pk[2] = 0, pk[3] = 0;
            else
                pk[0] = (uint8_t)(m.status >> 4), pk[1] = m.status, pk[2] = m.d1, pk[3] = m.d2;
            if(!WritePacket(pk))
                break; // full: next time round
        }
        if(trs && params::Get(params::kMirror))
        {
            uint8_t bytes[3] = {m.status, m.d1, m.d2};
            trs(bytes, realtime ? 1 : 3);
        }
        out_tail = out_tail + 1;
    }

    uint8_t pk[4];
    while(host.Peek(pk) && WritePacket(pk))
    {
        host.Pop();
        uint8_t cin = pk[0] & 0x0F;
        in_sysex    = cin == 0x4; // starts or continues; 5, 6 and 7 end it
    }
    if(host.DfuRequested())
        rodeo::RebootToBootloader();
}

void Said(const char* s)
{
    host.Say(s);
}
} // namespace remote
