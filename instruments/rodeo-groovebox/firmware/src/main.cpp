// rodeo-groovebox: a four-track groovebox on Rev B. A Raspberry Pi draws its
// screen over USB (planning/RODEO_GROOVEBOX_PLAN.md); without one it is a whole
// instrument, played from the panel and TRS MIDI.
//
//   Track 1  drums   a kit from the SD card (/kits/<name>/), 3 voices
//   Track 2  bass    the synth, mono with glide, 1 voice
//   Track 3  lead    the synth, mono with glide, 1 voice
//   Track 4  chords  the synth, 3 voices
//
// What runs where: the audio callback (1/3 ms blocks) runs the sequencer's clock
// (seq.h), so a step lands within one block whatever the main loop is doing, and
// makes the sound; it sends the MIDI the sequencer plays out of the TRS jack
// (trs_out.h) and queues it for the main loop to send over USB. The main loop
// services USB, MIDI in, the protocol (remote.h), the chain and the panel
// (panel.h), and loads the samples.
//
//   OUT 1/2       the mix
//   IN 1..4       into the mix, each with a level, pan and send (the mixer: params.h)
//   OUT 3/4       what the USB host plays (as rodeo-demo)
//   USB in 1/2    the mix, for the Pi's visuals or a computer to record
//   USB MIDI out  the sequencer's notes, channel = track, and MIDI clock
//   TRS MIDI in   keys play (and record into) the selected track; clock with sync on
//   TRS MIDI out  with trsout on: MIDI clock (sync), or the notes too
//
// The serial port: 's' prints the state; 'B' reboots into the bootloader for
// `make flash` (the SDK's, in rodeo::UsbTask).
#include <stdio.h>
#include "daisy_seed.h"
#include "board.h"
#include "board_daisy.h"
#include "audio_4x4.h"
#include "sat_chain.h"
#include "sat_chain_port.h"
#include "tusb.h"
#include "usb_port.h"

#include "panel.h"
#include "params.h"
#include "remote.h"
#include "samples.h"
#include "seq.h"
#include "sound.h"
#include "starter.h"
#include "store.h"
#include "synth.h"
#include "usb_audio.h"

using namespace daisy;

namespace
{
constexpr size_t kBlock = 16;

DaisySeed           hw;
MidiUartHandler     trs_midi;
rodeo::SatChain     chain;
rodeo::SatChainPort chain_port;
CpuLoadMeter        cpu;
float               sample_rate = 48000.f;

seq::Sequencer sequencer;
// The patterns: 64 KB, too much for the DTCM where statics live. Raw bytes, so
// nothing writes them before the SDRAM is up; Sequencer::Init() clears them.
alignas(seq::Pattern) uint8_t pattern_bytes[seq::kTracks * seq::kPatterns * sizeof(seq::Pattern)] DSY_SDRAM_BSS;

volatile uint32_t ext_pulses = 0; // MIDI clock pulses: the main loop counts them
uint32_t          ext_taken  = 0; // and the callback takes them

float from_computer[usb_audio::kChannels][kBlock];

void AudioCallback(AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t frames)
{
    cpu.OnBlockStart();
    sound::prof.Start();
    float* pc[usb_audio::kChannels]
        = {from_computer[0], from_computer[1], from_computer[2], from_computer[3]};
    usb_audio::Receive(pc, frames);
    sound::prof.Mark(sound::kUsbIn);

    sound::trs_out.SetMode(params::Get(params::kTrsOut));
    // The clock: MIDI's, when sync says so, else the tempo
    if(params::Get(params::kSync))
    {
        uint32_t pulses = ext_pulses;
        while(ext_taken != pulses)
        {
            ext_taken++;
            sequencer.ExternalPulse();
        }
    }
    else
        sequencer.Advance(frames / sample_rate * sequencer.bpm / 60.0);
    // The TRS out, a byte a block (trs_out.h): this is all that writes to the UART
    uint8_t byte;
    if((USART1->ISR & USART_ISR_TXE_TXFNF) && sound::trs_out.Next(byte))
        USART1->TDR = byte;
    sound::prof.Mark(sound::kSeq);

    float* l = out[0];
    float* r = out[1];
    sound::Render(l, r, frames, in);
    for(size_t i = 0; i < frames; i++)
    {
        out[2][i] = from_computer[0][i];
        out[3][i] = from_computer[1][i];
    }

    static float silence[kBlock] = {};
    const float* to_computer[usb_audio::kChannels] = {l, r, silence, silence};
    usb_audio::Send(to_computer, frames);
    sound::prof.Mark(sound::kOut);
    sound::prof.EndBlock();
    cpu.OnBlockEnd();
    sound::Load(cpu.GetAvgCpuLoad());
}

void Print(const char* s)
{
    if(!tud_cdc_connected())
        return;
    tud_cdc_write_str(s);
    tud_cdc_write_flush();
}

void Say(const char* s)
{
    if(!s)
        return;
    Print(s);
    Print("\r\n");
    remote::Said(s);
}

//------------- Keys, from the panel's audition and from MIDI -------------//

// A key from MIDI: on the chord track it plays the track's shape on the key
void KeyOn(int t, int note, int vel)
{
    int notes[3], n = 1;
    notes[0] = note;
    if(t == seq::kChords)
        n = seq::ChordNotes(params::Get(params::Id(t, params::kChord)), note, notes);
    for(int i = 0; i < n; i++)
        sound::KeyOn(t, notes[i], vel);
}

void KeyOff(int t, int note)
{
    int notes[3], n = 1;
    notes[0] = note;
    if(t == seq::kChords)
        n = seq::ChordNotes(params::Get(params::Id(t, params::kChord)), note, notes);
    for(int i = 0; i < n; i++)
        sound::KeyOff(t, notes[i]);
}

// Which track a key went to, so its release goes there too if the track changes
int8_t key_track[128];

void Save()
{
    bool ok = store::Save(1, sequencer);
    Say(ok ? "saved to slot 1" : "save failed: is there a card?");
}

// The time signature and the bars (the Main page's): the sequencer's bar and
// the patterns' length. Changed by hand, BARS sets every pattern to that many
// bars, and a new time signature takes the patterns a whole number of bars long
// (up to four) along. Loaded from the card, the patterns are as they were saved,
// but for empty ones, which are BARS of the time signature.
void Meter()
{
    static int      meter = -1, bars = -1;
    static uint32_t loads = 0;
    int             m     = params::Get(params::kMeter);
    int             b     = params::Get(params::kBars);
    int             to    = seq::MeterBar(m);
    if(store::Loads() != loads || meter < 0)
    {
        loads = store::Loads();
        for(int t = 0; t < seq::kTracks; t++)
            for(int k = 0; k < seq::kPatterns; k++)
            {
                const seq::Pattern& p     = sequencer.Get(t, k);
                bool                empty = true;
                for(int i = 0; i < p.len && empty; i++)
                    empty = p.s[i].note == 0;
                if(empty && p.len == seq::kNewBars * seq::kBarSteps)
                    sequencer.SetLength(t, k, b * to);
            }
    }
    else if(b != bars)
    {
        for(int t = 0; t < seq::kTracks; t++)
            for(int k = 0; k < seq::kPatterns; k++)
                sequencer.SetLength(t, k, b * to);
    }
    else if(m != meter)
    {
        int from = seq::MeterBar(meter);
        for(int t = 0; t < seq::kTracks; t++)
            for(int k = 0; k < seq::kPatterns; k++)
            {
                int len = sequencer.Get(t, k).len;
                if(len % from == 0 && len / from <= seq::kNewBars)
                    sequencer.SetLength(t, k, len / from * to);
            }
    }
    bars          = b;
    meter         = m;
    sequencer.bar = seq::MeterBar(m);
}

//------------- MIDI, from USB and the TRS jack alike -------------//

void Midi(uint8_t status, uint8_t d1, uint8_t d2)
{
    if(status >= 0xF8)
    {
        if(!params::Get(params::kSync))
            return; // the internal tempo: clock from outside is ignored
        switch(status)
        {
            case 0xF8: ext_pulses = ext_pulses + 1; break;
            case 0xFA: // Start, and Continue as a Start: from the top
            case 0xFB: sequencer.Play(true); break;
            case 0xFC: sequencer.Stop(); break;
            default: break;
        }
        return;
    }
    int t = params::Get(params::kTrack);
    switch(status & 0xF0)
    {
        case 0x90:
            if(d2 > 0)
            {
                key_track[d1] = (int8_t)t;
                KeyOn(t, d1, d2);
                if(panel::GetCursor().rec)
                {
                    // as heard: on the chord track, the shape's notes
                    int notes[3], n = 1;
                    notes[0] = d1;
                    if(t == seq::kChords)
                        n = seq::ChordNotes(params::Get(params::Id(t, params::kChord)), d1, notes);
                    for(int i = 0; i < n; i++)
                        sequencer.Record(t, notes[i], d2);
                }
                break;
            }
            [[fallthrough]];
        case 0x80:
            if(key_track[d1] >= 0)
                KeyOff(key_track[d1], d1);
            key_track[d1] = -1;
            break;
        case 0xB0:
            if(d1 == 120 || d1 == 123)
                sound::AllOff();
            else if(d1 >= 20 && d1 <= 23) // the page's four sliders
            {
                int id = params::SliderNow(d1 - 20);
                if(id >= 0)
                {
                    params::Set(id, params::FromPot(id, d2 / 127.f));
                    char buf[96];
                    params::Describe(id, buf, sizeof buf);
                    Say(buf);
                }
            }
            break;
        default: break;
    }
}

void MidiTask()
{
    uint8_t packet[4];
    while(tud_midi_available() && tud_midi_packet_read(packet))
        if(!remote::Packet(packet))
            Midi(packet[1], packet[2], packet[3]);

    trs_midi.Listen();
    while(trs_midi.HasEvents())
    {
        MidiEvent e = trs_midi.PopEvent();
        switch(e.type)
        {
            case NoteOn: Midi(0x90, e.data[0], e.data[1]); break;
            case NoteOff: Midi(0x80, e.data[0], e.data[1]); break;
            case ControlChange: Midi(0xB0, e.data[0], e.data[1]); break;
            case SystemRealTime: Midi((uint8_t)(0xF8 + e.srt_type), 0, 0); break;
            default: break;
        }
    }
}

//------------- The serial port -------------//

// The audio callback's time by section, over the last second (sound.h)
void PrintProfile()
{
    auto s = sound::prof.Latest();
    if(!s.blocks)
        return;
    char buf[400];
    int  n = snprintf(buf, sizeof buf, "audio callback, %d MHz: %d %% average, %d %% the longest block;",
                      (int)(System::GetSysClkFreq() / 1000000), (int)(s.total * 100.f + 0.5f),
                      (int)(s.peak * 100.f + 0.5f));
    for(int i = 0; i < sound::kSections && n < (int)sizeof buf; i++)
    {
        int tenths = (int)(s.share[i] * 1000.f + 0.5f); // newlib-nano's printf has no %f
        n += snprintf(buf + n, sizeof buf - n, "%s %s %d.%d", i ? "," : "", sound::SectionName(i),
                      tenths / 10, tenths % 10);
    }
    Print(buf);
    Print(" (%)\r\n");
}

void PrintState()
{
    char             buf[800];
    samples::Stats   s = samples::GetStats();
    usb_audio::Stats u = usb_audio::GetStats();
    int              active = sound::Active();
    int  kit = params::Get(params::Id(seq::kDrums, params::kShape));
    snprintf(buf, sizeof buf,
             "\r\n%s at %d BPM%s, swing %d %%; patterns %d %d %d %d; record %s\r\n"
             "track %s, page %s, step %d; kit %s\r\n"
             "%d voices sounding; CPU %d %% (peak %d %%); %lu filter resets\r\n"
             "chain: %d satellites, %d pot banks and %d encoder banks%s; %lu good scans, %lu bad\r\n"
             "card: %s; %d sounds, %d of %d samples loaded (%d skipped)%s\r\n"
             "USB audio: computer %s, recording %s; %lu underruns, %lu overruns\r\n",
             sequencer.Playing() ? "playing" : "stopped", (int)sequencer.bpm,
             params::Get(params::kSync) ? " (MIDI clock)" : "", params::Get(params::kSwing),
             sequencer.PatternOf(0) + 1, sequencer.PatternOf(1) + 1, sequencer.PatternOf(2) + 1,
             sequencer.PatternOf(3) + 1, panel::GetCursor().rec ? "on" : "off",
             seq::TrackName(params::Get(params::kTrack)),
             params::PageNow(),
             panel::GetCursor().step + 1, s.sounds > kit ? samples::GetSound(kit).name : "none",
             active, (int)(cpu.GetAvgCpuLoad() * 100.f), (int)(cpu.GetMaxCpuLoad() * 100.f),
             (unsigned long)synth::recoveries,
             chain.Satellites(), panel::PotBanks(), panel::EncoderBanks(),
             panel::Found() ? "" : " (panel incomplete)", (unsigned long)chain.GoodScans(),
             (unsigned long)chain.BadScans(), s.card ? "mounted" : "none", s.sounds, s.loaded,
             s.samples, s.skipped, s.loading ? " so far" : "", u.playing ? "playing" : "idle",
             u.recording ? "on" : "off", (unsigned long)u.underruns, (unsigned long)u.overruns);
    Print(buf);
    const synth::ResetInfo& r = synth::last_reset;
    if(r.track >= 0)
    {
        snprintf(buf, sizeof buf,
                 "filter resets by track: %lu %lu %lu %lu; last: %s note %d, %s, filter %d, %s, cutoff %d res %d drive %d\r\n",
                 (unsigned long)synth::reset_by_engine[0], (unsigned long)synth::reset_by_engine[1],
                 (unsigned long)synth::reset_by_engine[2], (unsigned long)synth::reset_by_engine[3],
                 seq::TrackName(r.track), r.note, r.runaway ? "runaway" : "NaN", r.filter,
                 r.sample ? "sample" : "synth", r.cutoff, r.res, r.drive);
        Print(buf);
    }
    PrintProfile();
    cpu.Reset();
}

void SerialTask()
{
    static bool was_connected = false;
    bool        connected     = tud_cdc_connected();
    if(connected && !was_connected)
    {
        // No capital b in what it prints: the SDK reboots into the bootloader on a
        // 'B' (rodeo::UsbTask), and a port opened with echo on (Linux's default,
        // before stty sets raw) sent this banner straight back (2026-12-02)
        Print("\r\nrodeo-groovebox. s = state; shift-b = reboot into the bootloader\r\n");
        PrintState();
    }
    was_connected = connected;
    while(tud_cdc_available())
        if((char)tud_cdc_read_char() == 's')
            PrintState();
}

} // namespace

int main(void)
{
    // 480 MHz, not libDaisy's default 400: a fifth more time for the sound. The
    // Seed's STM32H750 is rated for it (libDaisy's "boost")
    hw.Init(true);
    for(auto& k : key_track)
        k = -1;
    params::Init();
    rodeo::InitAudio4x4(hw, kBlock);
    sample_rate = hw.AudioSampleRate();
    sound::Init(sample_rate);
    cpu.Init(sample_rate, kBlock);
    sound::prof.Init(System::GetTick, System::GetTickFreq(), sample_rate, kBlock);

    sequencer.Init(sound::SeqOutput(), reinterpret_cast<seq::Pattern (*)[seq::kPatterns]>(pattern_bytes));
    samples::Mount(); // lists the kits; Step() loads them
    if(!store::LoadCurrent(sequencer)) // what was playing when the power went
        starter::Load(sequencer);
    remote::Init(Say, sequencer, chain);
    panel::Init({sound::KeyOn, sound::KeyOff, Save});

    MidiUartHandler::Config midi_cfg;
    midi_cfg.transport_config.periph = UartHandler::Config::Peripheral::USART_1;
    midi_cfg.transport_config.rx     = board::ToDaisy(board::pin::kMidiRx);
    midi_cfg.transport_config.tx     = board::ToDaisy(board::pin::kMidiTx);
    trs_midi.Init(midi_cfg);
    trs_midi.StartReceive();

    chain.Init(rodeo::SatChain::Config(), System::GetUs());
    chain_port.Init();

    rodeo::UsbPortInit();
    tusb_rhport_init_t dev_init = {TUSB_ROLE_DEVICE, TUSB_SPEED_AUTO};
    tusb_init(BOARD_TUD_RHPORT, &dev_init);

    rodeo::StartAudio4x4(hw, AudioCallback);

    uint32_t blink = 0;
    for(;;)
    {
        rodeo::UsbTask(); // TinyUSB, reconnecting, and 'B' to the bootloader
        SerialTask();
        MidiTask();
        remote::Task((int)(cpu.GetAvgCpuLoad() * 100.f));
        chain_port.Process(chain);

        sequencer.bpm   = (float)params::Get(params::kTempo);
        sequencer.swing = params::Get(params::kSwing) * 0.01f;
        sequencer.chord = params::Get(params::Id(seq::kChords, params::kChord));
        for(int t = seq::kBass; t < seq::kTracks; t++)
        {
            seq::Arp& a = sequencer.arp[t];
            a.mode      = (uint8_t)params::Get(params::Id(t, params::kArpMode));
            a.rate      = (uint8_t)params::Get(params::Id(t, params::kArpRate));
            a.octaves   = (uint8_t)params::Get(params::Id(t, params::kArpOctaves));
            a.gate      = (uint8_t)params::Get(params::ArpGateId(t));
        }
        Meter();

        Say(panel::Update(chain, sequencer, sound::Active() > 0));
        samples::Step();
        Say(store::Autosave(sequencer, System::GetNow()));

        uint32_t now = System::GetNow();
        if(now - blink >= (tud_mounted() ? 250u : 500u))
        {
            blink = now;
            static bool on = false;
            hw.SetLed(on = !on);
        }
    }
}
