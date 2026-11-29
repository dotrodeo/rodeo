// rodeo-phone: a phone as Rodeo's effects unit.
//
// Rodeo plugs into an iPhone's USB-C and is a stereo audio interface there. Its
// synth goes to the phone, an effects app processes it, and what comes back is
// mixed with the dry synth on the line outs:
//
//   USB in 1/2   the synth, to the phone (always at full level)
//   OUT 1/2      master x (dry x the synth + wet x the phone's return)
//   OUT 3/4      the synth, dry
//
// The synth is rodeo-demo's (synth.h), played from TRS MIDI, from USB-MIDI (an
// app on the phone, or a computer), or by the arpeggiator (arp.h), which plays a
// riff of its own when no keys are held. The panel is panel.h. The serial port on
// the same cable (when a computer is the host) says what each control did; 's'
// prints the state, 'B' reboots into the bootloader for `make program-dfu`.
//
// What runs where: the audio callback (1/3 ms blocks) makes the sound and moves USB
// audio; the main loop services USB, MIDI, the arp's clock, the chain and the panel.
#include <stdio.h>
#include "daisy_seed.h"
#include "board.h"
#include "board_daisy.h"
#include "audio_4x4.h"
#include "dfu.h"
#include "sat_chain.h"
#include "sat_chain_port.h"
#include "tusb.h"
#include "usb_port.h"

#include "arp.h"
#include "panel.h"
#include "synth.h"
#include "usb_audio.h"

using namespace daisy;

namespace
{
// 16 frames, 1/3 ms, as rodeo-demo: the USB interrupt waits behind the audio
// callback, and longer blocks made it miss isochronous packets.
constexpr size_t kBlock = 16;

DaisySeed           hw;
MidiUartHandler     trs_midi;
rodeo::SatChain     chain;
rodeo::SatChainPort chain_port;
CpuLoadMeter        cpu;

synth::Params params; // written by the main loop, read by the audio callback
panel::Mix    mix;    // the same
arp::Settings arp_settings;
arp::Arp      arpeggiator;

float from_phone[usb_audio::kChannels][kBlock];

inline float Clip(float x)
{
    // The sum of dry and wet can pass full scale: round it off rather than wrap.
    if(x > 1.5f)
        return 1.f;
    if(x < -1.5f)
        return -1.f;
    return x - (4.f / 27.f) * x * x * x; // unity near zero, flat at +-1.5
}

void AudioCallback(AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t frames)
{
    (void)in; // no inputs in this iteration (../docs/RODEO_PHONE_CONCEPT.md)
    cpu.OnBlockStart();
    float* ret[usb_audio::kChannels] = {from_phone[0], from_phone[1]};
    usb_audio::Receive(ret, frames);

    synth::Process(params, out[2], out[3], frames); // OUT 3/4: dry
    const float dry = mix.dry * mix.master, wet = mix.wet * mix.master;
    for(size_t i = 0; i < frames; i++)
    {
        out[0][i] = Clip(dry * out[2][i] + wet * from_phone[0][i]);
        out[1][i] = Clip(dry * out[3][i] + wet * from_phone[1][i]);
    }

    const float* to_phone[usb_audio::kChannels] = {out[2], out[3]};
    usb_audio::Send(to_phone, frames);
    cpu.OnBlockEnd();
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
    Print(s);
    Print("\r\n");
}

//------------- MIDI, from USB and the TRS jack alike -------------//

// MIDI clock: while pulses keep coming the arp follows them, not E2's tempo.
// Start and Stop start and stop it; with no Start seen, pulses alone run it.
constexpr uint32_t kClockTimeoutUs = 1000000;
uint32_t           last_clock_us   = 0;
bool               ext_clock = false, ext_running = true;

bool ExternalClock()
{
    return ext_clock && System::GetUs() - last_clock_us < kClockTimeoutUs;
}

// MIDI CCs for the parameters; the pots take over again once moved
void Cc(int cc, int v)
{
    float x = v / 127.f;
    switch(cc)
    {
        case 1: params.env_amount = x; break;
        case 7: mix.master = panel::Level(x); break;
        case 64: synth::Sustain(v >= 64); break;
        case 71: params.resonance = x; break;
        case 72: params.release = 0.005f * powf(800.f, x); break;
        case 73: params.attack = 0.001f * powf(4000.f, x); break;
        case 74: params.cutoff = x; break;
        case 91: params.fx_mix = x; break; // Rodeo's own chorus and reverb
        case 120:                          // all sound off
        case 123:                          // all notes off
            synth::AllNotesOff();
            break;
        default: break;
    }
}

void Midi(uint8_t status, uint8_t d1, uint8_t d2)
{
    if(status >= 0xF8) // real time
    {
        switch(status)
        {
            case 0xF8:
                if(!ExternalClock())
                    arpeggiator.Restart(); // clock is (back) in charge: from the top
                ext_clock     = true;
                last_clock_us = System::GetUs();
                if(ext_running)
                    arpeggiator.Clock(arp_settings);
                break;
            case 0xFA: // Start
                arpeggiator.Restart();
                ext_running = true;
                break;
            case 0xFB: ext_running = true; break; // Continue
            case 0xFC:                            // Stop
                ext_running = false;
                arpeggiator.Silence();
                break;
            default: break;
        }
        return;
    }
    switch(status & 0xF0)
    {
        case 0x90:
            if(d2 > 0)
            {
                arpeggiator.KeyDown(d1, d2); // the arp tracks keys even while off
                if(!arp_settings.on)
                    synth::NoteOn(d1, d2);
                break;
            }
            [[fallthrough]]; // note on at velocity 0 is a note off
        case 0x80:
            arpeggiator.KeyUp(d1);
            if(!arp_settings.on)
                synth::NoteOff(d1);
            break;
        case 0xE0: synth::PitchBend(2.f * ((d1 | (d2 << 7)) - 8192) / 8192.f); break;
        case 0xB0: Cc(d1, d2); break;
        default: break;
    }
}

void MidiTask()
{
    uint8_t packet[4];
    while(tud_midi_available() && tud_midi_packet_read(packet))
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
            case PitchBend: Midi(0xE0, e.data[0], e.data[1]); break;
            case SystemRealTime: Midi((uint8_t)(0xF8 + e.srt_type), 0, 0); break;
            default: break;
        }
    }
}

// The arp at E2's tempo, unless MIDI clock is running it
void ArpTask()
{
    static uint32_t last_us = System::GetUs();
    static bool     was_on  = false;
    uint32_t        now     = System::GetUs();
    uint32_t        dt      = now - last_us;
    last_us                 = now;

    if(arp_settings.on != was_on)
    {
        // Notes played straight to the synth, or by the arp, end at the switch
        synth::AllNotesOff();
        was_on = arp_settings.on;
    }
    if(ExternalClock())
    {
        if(!arp_settings.on)
            arpeggiator.Advance(arp_settings, 0.0); // so turning it off lets go
        return;
    }
    arpeggiator.Advance(arp_settings, dt * (double)arp_settings.bpm / 60e6);
}

//------------- The serial port -------------//

void PrintState()
{
    char             buf[640];
    usb_audio::Stats u = usb_audio::GetStats();
    snprintf(buf, sizeof buf,
             "\r\nshape %s, octave %+d%s; cutoff %d %%, resonance %d %%, envelope %d %%\r\n"
             "arp %s: %s, %s, gate %d %%%s, %s; %d keys\r\n"
             "mix: dry %d %%, wet %d %%, master %d %%\r\n"
             "%d voices sounding; CPU %d %% (peak %d %%)\r\n"
             "chain: %d satellites, %d pot banks%s; %lu good scans, %lu bad\r\n"
             "USB audio: from the host %s, to the host %s; %lu underruns, %lu overruns\r\n",
             synth::ShapeName(params.shape), params.octave, params.mono ? ", mono" : "",
             (int)lroundf(params.cutoff * 100.f), (int)lroundf(params.resonance * 100.f),
             (int)lroundf(params.env_amount * 100.f), arp_settings.on ? "on" : "off",
             arp::PatternName(arp_settings.pattern), arp::RateName(arp_settings.rate),
             (int)lroundf(arp_settings.gate * 100.f), arp_settings.latch ? ", latched" : "",
             ExternalClock() ? (ext_running ? "MIDI clock" : "MIDI clock, stopped") : "",
             arpeggiator.Keys(), (int)lroundf(mix.dry * 100.f), (int)lroundf(mix.wet * 100.f),
             (int)lroundf(mix.master * 100.f), synth::Active(),
             (int)(cpu.GetAvgCpuLoad() * 100.f), (int)(cpu.GetMaxCpuLoad() * 100.f),
             chain.Satellites(), panel::PotBanks(), panel::Found() ? "" : " (panel incomplete)",
             (unsigned long)chain.GoodScans(), (unsigned long)chain.BadScans(),
             u.playing ? "playing" : "idle", u.recording ? "on" : "off",
             (unsigned long)u.underruns, (unsigned long)u.overruns);
    Print(buf);
    if(!ExternalClock())
    {
        snprintf(buf, sizeof buf, "tempo %d BPM\r\n", (int)arp_settings.bpm);
        Print(buf);
    }
    cpu.Reset();
}

void SerialTask()
{
    static bool was_connected = false;
    bool        connected     = tud_cdc_connected();
    if(connected && !was_connected)
    {
        Print("\r\nrodeo-phone. s = state, B = reboot into the bootloader\r\n");
        PrintState();
    }
    was_connected = connected;

    while(tud_cdc_available())
    {
        char c = (char)tud_cdc_read_char();
        if(c == 's')
            PrintState();
        else if(c == 'B')
        {
            Print("rebooting into the bootloader (DFU on the USB-C)\r\n");
            System::Delay(50);
            rodeo::StopAudio4x4(hw);
            ResetToDfu();
        }
    }
}
} // namespace

int main(void)
{
    hw.Init();
    rodeo::InitAudio4x4(hw, kBlock);
    float rate = hw.AudioSampleRate();
    synth::Init(rate);
    cpu.Init(rate, kBlock);
    arpeggiator.Init(synth::NoteOn, synth::NoteOff);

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
        tud_task();
        SerialTask();
        MidiTask();
        ArpTask();
        chain_port.Process(chain);
        usb_audio::Stats u       = usb_audio::GetStats();
        int              streams = u.playing + u.recording;
        if(const char* said = panel::Update(chain, params, arp_settings, mix, arpeggiator.Steps(), streams))
            Say(said);

        // The Seed's own LED: a heartbeat, quicker once the host has found us
        uint32_t now = System::GetNow();
        if(now - blink >= (tud_mounted() ? 250u : 500u))
        {
            blink = now;
            static bool on = false;
            hw.SetLed(on = !on);
        }
    }
}
