// rodeo-002 — the instrument, on Rev B. MIDI in, voices, texture chain, audio out.
//
//   MIDI (TRS jack board, and USB-MIDI on the USB-C) -> VoiceManager
//       -> TextureChain -> OUT 1/2 (and the same on OUT 3/4)
//   16 pots + 6 encoders, satellites on the chain (panel_map.h) -> Ui -> Patch
//   OLED (SSD130x @0x3C, the motherboard's I2C bus) <- DisplayState
//   serial log on the USB-C: 's' dumps the panel, 'B' reboots to the bootloader
//
// Every panel parameter is ALSO on MIDI CC (map printed on the serial port),
// which is how the instrument was played before the panel existed and is still
// useful as a remote control.
//
// HARDWARE IS OPTIONAL: the satellites are found on the chain in whatever order
// they are plugged, the OLED is used only if it answers, and the same build
// runs on a bare Seed. Rev B's bus has its own pull-ups, so the OLED no longer
// needs anything else plugged in to work.
//
// Polyphony is not fixed: CostModel recomputes it from the measured cost table
// whenever the engine or a slot's type changes, so choosing Reverb can cost
// you voices. The serial log prints the count, the predicted load and the
// measured load side by side -- if those two disagree, the cost table is stale
// and the benchmarks need re-running. (The table was measured on Rev A, whose
// Seed and clocks are the same; the 4x4 audio and the chain are new costs.)
//
// Flash: `make flash` (the SDK's tools/flash.sh: into the bootloader over the
// serial port, flash over the USB-C).

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <new>

#include "daisy_seed.h"
#include "daisysp.h"
#include "util/PersistentStorage.h"

#include "cost_model.h"
#include "factory_presets.h"
#include "gesture_store.h"
#include "lfo_dest.h"
#include "version.h"
#include "panel_map.h"
#include "scope.h"
#include "screen.h"
#include "patch.h"
#include "texture_chain.h"
#include "ui.h"
#include "voice.h"

// Platform (rodeo-sdk/common).
#include "audio_4x4.h"
#include "board.h"
#include "board_daisy.h"
#include "oled_ssd130x_bulk.h"
#include "sat_chain.h"
#include "sat_chain_port.h"
#include "tusb.h"
#include "usb_port.h"

using namespace daisy;
using namespace rodeo002;
using fx::Space;
using fx::TextureChain;

static constexpr size_t kBlockSize  = 48;
static constexpr float  kSampleRate = 48000.f;

// 400 kHz: what Rev B's 2.2 kOhm pull-ups were sized for (examples/oled_i2c).
// The display's bus time is what the screen's latency is made of -- a full
// frame is ~23 ms here against ~100 ms at 100 kHz. Nothing else on this bus is
// polled any more: the encoders moved to the chain.
static constexpr I2CHandle::Config::Speed kI2cSpeed
    = I2CHandle::Config::Speed::I2C_400KHZ;

// Space's buffers and ReverbSc (~396 KB) in SDRAM; the reverb is constructed
// after hw.Init() brings the SDRAM up.
float DSY_SDRAM_BSS g_grain_l[Space::kGrainLen];
float DSY_SDRAM_BSS g_grain_r[Space::kGrainLen];
float DSY_SDRAM_BSS g_pre_l[Space::kPreLen];
float DSY_SDRAM_BSS g_pre_r[Space::kPreLen];
alignas(daisysp::ReverbSc) static uint8_t DSY_SDRAM_BSS
    g_reverb_mem[sizeof(daisysp::ReverbSc)];

// libDaisy's MIDI handler is ~37 KB -- a 256-entry event queue, each entry
// carrying a sysex buffer -- which does not fit in DTCM beside 8 voices and the
// chain. Its DMA buffer is a pointer to a shared buffer elsewhere, so the
// object itself can live in SDRAM; MIDI arrives far too slowly for the slower
// memory to matter.
alignas(MidiUartHandler) static uint8_t DSY_SDRAM_BSS g_midi_mem[sizeof(MidiUartHandler)];

using OledDisplayType
    = OledDisplay<SSD130xDriver<128, 64, rodeo::Ssd130xI2cBulkTransport>>;

DaisySeed           hw;
MidiUartHandler*    midi = nullptr;
rodeo::SatChain     sats;
rodeo::SatChainPort sat_port;
OledDisplayType     display;
Ui                  ui;

// Which satellite control is which panel control: rebuilt whenever the chain's
// layout changes (a satellite found, lost or plugged in).
static PanelMap g_map;

// Flash, 8 MB of QSPI. The bootloader keeps the first four 64 KB sectors and
// stores the program from 0x90040000, and an SRAM build cannot exceed 480 KB,
// so sectors 7.5 MB in are clear of both, and a reflash does not touch them.
// 0x780000 held Rev A's pot wiring map; it is unused now, and left unused so a
// Seed moved from Rev A keeps its presets where they were.

// --- the preset bank, its own 64 KB sector -------------------------------
// 2.6 KB of it is used; the sector is its own because an erase takes the whole
// 64 KB with it, and saving a preset must not disturb anything else.
static constexpr uint32_t kPresetStoreOffset = 0x790000u;
PersistentStorage<PresetBank> preset_store(hw.qspi);
// The factory copy is read once, at startup, to seed the store -- so it lives
// in SDRAM rather than spending a third copy of the bank in DTCM. (The store's
// own two copies, defaults and live, are unavoidable and stay in DTCM, where
// the browser reads them.)
static PresetBank DSY_SDRAM_BSS g_factory_bank;

// The gesture recorder's take: 32 lanes x 16 s at its frame rate, ~100 KB, which
// DTCM does not have and SDRAM will not miss. Nothing reads it in the audio
// callback, so the slower memory costs nothing.
static uint16_t DSY_SDRAM_BSS
    g_gesture_buf[GestureRecorder::kLanes * GestureRecorder::kMaxFrames];
static GestureRecorder g_gesture;

/** Write the slot's take to flash, or an empty header if there is none.
 *
 *  Always one or the other: a slot saved without a gesture has to CLEAR the one
 *  that was there, or an old loop would attach itself to a new sound. Only the
 *  frames actually recorded are erased and written -- a four-second take is
 *  25 KB rather than 100 -- because erasing stalls this loop for a good part of
 *  a second. Audio keeps running from the interrupt throughout. */
static void SaveGestureForSlot(int slot)
{
    GestureHeader h;
    h.magic     = GestureHeader::kMagic;
    h.version   = GestureHeader::kVersion;
    h.lanes     = static_cast<uint16_t>(GestureRecorder::kLanes);
    h.frames    = static_cast<uint32_t>(g_gesture.length_frames());
    h.lane_mask = g_gesture.LaneMask();

    const uint32_t base  = GestureOffsetForSlot(slot);
    const size_t   bytes = GestureBytes(h.frames);
    hw.qspi.Erase(base, base + bytes);
    hw.qspi.Write(base, sizeof(h), reinterpret_cast<uint8_t*>(&h));
    if(h.frames)
        hw.qspi.Write(base + sizeof(h),
                      h.frames * GestureRecorder::kLanes * sizeof(uint16_t),
                      reinterpret_cast<uint8_t*>(g_gesture.MutableData()));
}

/** Pick up the slot's take, if it has one, and start it looping. QSPI is
 *  memory-mapped for reads, so this is a copy rather than a transfer. */
static bool LoadGestureForSlot(int slot)
{
    const uint32_t base = GestureOffsetForSlot(slot);
    const uint8_t* mem  = static_cast<const uint8_t*>(hw.qspi.GetData(base));
    // INVALIDATE BEFORE READING. QSPI is memory-mapped, so a take written
    // earlier in this session can still be sitting in cache as whatever was
    // there before the erase. libDaisy's own PersistentStorage does the same
    // thing for the same reason, and only when the program is not running from
    // internal flash -- which, under the bootloader, it never is.
    if(System::GetProgramMemoryRegion() != System::MemoryRegion::INTERNAL_FLASH)
        dsy_dma_invalidate_cache_for_buffer(const_cast<uint8_t*>(mem), GestureSlotSize());
    const GestureHeader* h = reinterpret_cast<const GestureHeader*>(mem);
    if(!h->HasGesture())
    {
        g_gesture.Clear();
        return false;
    }
    const uint16_t* src   = reinterpret_cast<const uint16_t*>(mem + sizeof(GestureHeader));
    uint16_t*       dst   = g_gesture.MutableData();
    const size_t    count = h->frames * GestureRecorder::kLanes;
    for(size_t i = 0; i < count; i++)
        dst[i] = src[i];
    g_gesture.Adopt(h->frames, h->lane_mask);
    return true;
}

// --- what the instrument was doing last -----------------------------------
// Only the preset slot, for now: the synth boots back into the sound it was
// left on. Its own sector, because it is written on a different schedule from
// the bank -- every preset change, rather than every save.
struct InstrumentState
{
    uint32_t magic;
    uint16_t version;
    uint16_t last_preset;
    int32_t  midi_channel;     // 0 = omni; global, so it lives here, not in a preset
    int32_t  midi_out_channel; // what the panel's CC goes out on; never omni
    uint32_t reserved;

    bool operator==(const InstrumentState& o) const
    {
        return magic == o.magic && version == o.version && last_preset == o.last_preset
               && midi_channel == o.midi_channel
               && midi_out_channel == o.midi_out_channel && reserved == o.reserved;
    }
    bool operator!=(const InstrumentState& o) const { return !(*this == o); }
};
static constexpr uint32_t kStateMagic       = 0x52325354u; // "R2ST"
static constexpr uint16_t kStateVersion     = 3; // 2 added the MIDI channel, 3 the out channel
static constexpr uint32_t kStateStoreOffset = 0x7A0000u;
PersistentStorage<InstrumentState> state_store(hw.qspi);
/** Quiet time after the last change before the state is written: the write
 *  is a 64 KB erase, which stalls this loop (not the audio) for a moment. */
static constexpr uint32_t kStateSettleMs = 4000;
static uint32_t g_state_changed_ms = 0;
static bool     g_state_dirty      = false;

static bool g_have_oled = false;

// The Ui owns the patch; these are just names for it, so the MIDI CC layer and
// the panel write the same fields.
Patch&   patch   = ui.mutable_patch();
Globals& globals = ui.mutable_globals();

VoiceManager    voices;
TextureChain    chain;
EngineId        current_engine = EngineId::kVirtualAnalog;
static int      g_boot_preset       = -1;
static bool     g_bank_migrated     = false;
static int      g_slots_filled      = 0;
static bool     g_boot_engine_known = true;
static bool     g_boot_gesture      = false;

volatile bool     g_voices_locked = false; // engine swap in progress
volatile uint32_t g_blocks        = 0;
volatile uint32_t g_busy_ticks    = 0;
volatile uint32_t g_busy_blocks   = 0;
static uint32_t   g_block_ticks   = 1;


// The output as a picture; the triggering, normalising and clamping all live
// in scope.h, where they can be tested.
static Scope g_scope;

void AudioCallback(AudioHandle::InputBuffer  in,
                   AudioHandle::OutputBuffer out,
                   size_t                    size)
{
    const uint32_t t0 = System::GetTick();

    // The voices write the pair themselves: each one is panned, so there is no
    // mono sum to copy across (see VoiceManager::Render). out[0]/out[1] are the
    // Seed's codec, back-panel OUT 1/2.
    if(g_voices_locked)
        for(size_t i = 0; i < size; i++)
            out[0][i] = out[1][i] = 0.f;
    else
        voices.Render(out[0], out[1], size);

    // LFO destinations that live in the CHAIN rather than in a voice, applied
    // here once per block. ApplyPatch runs at ~200 Hz, which a 40 Hz LFO would
    // step straight through; the slot's own smoothers turn this into a ramp.
    // Written after ApplyPatch and immediately before the chain runs, so this
    // is always the value the block is processed with.
    ApplyLfoToChain(chain, patch, voices.LfoValue());
    ApplyModWheelToChain(chain, patch, voices.ModWheel());

    chain.ProcessBlock(out[0], out[1], size);

    // OUT 3/4 (the CS4272) carry the same pair, so either jack pair is the
    // instrument's output.
    for(size_t i = 0; i < size; i++)
    {
        out[2][i] = out[0][i];
        out[3][i] = out[1][i];
        g_scope.Push(out[0][i]);
    }

    g_busy_ticks += System::GetTick() - t0;
    g_busy_blocks++;
    g_blocks++;
}

// --- the serial port, on the USB-C --------------------------------------
//
// TinyUSB's CDC rather than libDaisy's logger: Rev B's USB-C is the OTG_HS
// port, which the SDK drives with TinyUSB, and `make flash` gets the board into
// the bootloader by sending 'B' here (rodeo::UsbTask catches it). Nothing is
// buffered while no terminal is open: the banner is printed when one connects.
static void Log(const char* fmt, ...)
{
    if(!tud_cdc_connected())
        return;
    char    buf[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof buf - 2, fmt, args);
    va_end(args);
    tud_cdc_write_str(buf);
    tud_cdc_write_str("\r\n");
    tud_cdc_write_flush();
}

// --------------------------------------------------------------- CC map
//
// Mirrors the panel (control map, *Analog*): 70-85 are the main layer in panel
// order, 90-105 the shift layer in the same order, 110+ the discrete choices.

enum : uint8_t
{
    // main layer, panel order
    kCcHarmonics = 70, kCcTimbre, kCcMorph, kCcCharacterAmt,
    kCcCutoff, kCcResonance, kCcFilterEnv, kCcMovementAmt,
    kCcAttack, kCcDecay, kCcSustain, kCcTextureAmt,
    kCcSpaceTime, kCcSpaceFeedback, kCcSpaceGrain, kCcSpaceMix,
    // shift layer, same order
    kCcEnvToTimbre = 90, kCcEnvToMorph, kCcLfoRate, kCcCharacterBias,
    kCcFilterType, kCcLfoDepth, kCcLfoDest, kCcMovementRate,
    kCcSpread, kCcGlide, kCcVolume, kCcTextureTone,
    kCcGrainPitch, kCcGrainSpread, kCcTilt, kCcSpaceDamp,
    // discrete
    kCcEngine = 110, kCcCharacterType, kCcMovementType, kCcTextureType, kCcSpaceType,
    kCcVoiceMode, kCcFreeze, kCcBypassBase // 117-120: one per slot
};

static bool  g_discrete_changed = true;
static float Norm(uint8_t v) { return static_cast<float>(v) / 127.f; }
static int   Step(uint8_t v, int n) { return (static_cast<int>(v) * n) / 128; }

static void HandleCc(uint8_t cc, uint8_t value)
{
    // A CC moved a parameter out from under the pots: they must catch up again.
    ui.DropPickup();
    const float f = Norm(value);
    switch(cc)
    {
        case 1: voices.SetModWheel(f); return;
        case 64: voices.SetSustain(value >= 64); return;

        case kCcHarmonics: patch.harmonics = f; return;
        case kCcTimbre: patch.timbre = f; return;
        case kCcMorph: patch.morph = f; return;
        case kCcCharacterAmt: patch.amount[TextureChain::kCharacter] = f; return;
        case kCcCutoff: patch.cutoff = f; return;
        case kCcResonance: patch.resonance = f; return;
        case kCcSpread: patch.spread = f; return;
        case kCcMovementAmt: patch.amount[TextureChain::kMovement] = f; return;
        case kCcAttack: patch.attack = f; return;
        case kCcVolume: globals.volume = f; return;
        case kCcTextureAmt: patch.amount[TextureChain::kTexture] = f; return;
        case kCcSpaceTime: patch.space_time = f; return;
        case kCcSpaceFeedback: patch.space_feedback = f; return;
        case kCcSpaceGrain: patch.space_grain = f; return;
        case kCcSpaceMix: patch.amount[TextureChain::kSpace] = f; return;

        case kCcEnvToTimbre: patch.env_to_timbre = f; return;
        case kCcEnvToMorph: patch.env_to_morph = f; return;
        case kCcLfoRate: patch.lfo_rate = f; return;
        case kCcCharacterBias: patch.secondary[TextureChain::kCharacter] = f; return;
        case kCcFilterType:
            patch.filter = static_cast<FilterType>(
                Step(value, static_cast<int>(FilterType::kCount)));
            return;
        case kCcFilterEnv: patch.filter_env = f; return;
        case kCcLfoDest:
            patch.lfo_dest
                = static_cast<LfoDest>(Step(value, static_cast<int>(LfoDest::kCount)));
            return;
        case kCcMovementRate: patch.secondary[TextureChain::kMovement] = f; return;
        // ADS: one fall time, held or not -- kept in step so the stored patch
        // says the same thing the panel does.
        // ADS: one fall time, held or not. `release` used to be kept in step
        // here; it is the patch gain now and has nothing to do with the
        // envelope.
        case kCcDecay: patch.decay = f; return;
        case kCcGlide: patch.glide = f; return;
        case kCcSustain: patch.sustain = f; return;
        case kCcLfoDepth: patch.lfo_depth = f; return;
        case kCcTextureTone: patch.secondary[TextureChain::kTexture] = f; return;
        case kCcGrainPitch: patch.grain_pitch = f; return;
        case kCcGrainSpread: patch.grain_spread = f; return;
        case kCcTilt: patch.tilt = f; return;
        case kCcSpaceDamp: patch.secondary[TextureChain::kSpace] = f; return;

        case kCcEngine:
            patch.engine = static_cast<EngineId>(Step(value, static_cast<int>(EngineId::kCount)));
            g_discrete_changed = true;
            return;
        case kCcVoiceMode:
            patch.voice_mode
                = static_cast<VoiceMode>(Step(value, static_cast<int>(VoiceMode::kCount)));
            return;
        case kCcFreeze: patch.freeze = value >= 64; return;
        default: break;
    }
    if(cc >= kCcCharacterType && cc <= kCcSpaceType)
    {
        patch.type[cc - kCcCharacterType] = Step(value, 5);
        g_discrete_changed                = true;
    }
    else if(cc >= kCcBypassBase && cc < kCcBypassBase + TextureChain::kNumSlots)
    {
        patch.bypass[cc - kCcBypassBase] = value >= 64;
        g_discrete_changed               = true;
    }
}


/** Is this channel message for us? Channel 0 in the settings is omni. */
static bool ChannelOk(uint8_t status)
{
    return globals.midi_channel == 0 || (status & 0x0F) == globals.midi_channel - 1;
}

/** One channel message, from the TRS jack or USB alike. */
static void HandleMidi(uint8_t status, uint8_t d1, uint8_t d2)
{
    if(status < 0x80 || status >= 0xF0)
        return;
    if(!ChannelOk(status))
        return;
    switch(status & 0xF0)
    {
        case 0x90:
            if(d2 > 0)
            {
                voices.NoteOn(d1, static_cast<float>(d2) / 127.f);
                break;
            }
            voices.NoteOff(d1); // note-on at velocity 0 is a note-off
            break;
        case 0x80: voices.NoteOff(d1); break;
        case 0xB0:
            if(d1 == 123 || d1 == 120)
                voices.AllNotesOff();
            else
                HandleCc(d1, d2);
            break;
        case 0xE0:
            voices.SetBend(static_cast<float>((d1 | (d2 << 7)) - 8192) / 8192.f
                           * static_cast<float>(patch.bend_range));
            break;
        case 0xD0: voices.SetAftertouch(static_cast<float>(d1) / 127.f); break;
        default: break;
    }
}

/** A Program Change can arrive while the loop is inside an OLED frame (PumpIo
 *  runs there), and loading a slot reads flash and logs: it waits for the loop. */
static int g_pending_program = -1;

static void MidiTask()
{
    uint8_t packet[4];
    while(tud_midi_available() && tud_midi_packet_read(packet))
    {
        if((packet[1] & 0xF0) == 0xC0)
        {
            if(ChannelOk(packet[1]))
                g_pending_program = packet[2];
        }
        else
            HandleMidi(packet[1], packet[2], packet[3]);
    }
    if(!midi)
        return;
    midi->Listen();
    while(midi->HasEvents())
    {
        MidiEvent e = midi->PopEvent();
        const uint8_t ch = static_cast<uint8_t>(e.channel & 0x0F);
        switch(e.type)
        {
            case NoteOn: HandleMidi(0x90 | ch, e.data[0], e.data[1]); break;
            case NoteOff: HandleMidi(0x80 | ch, e.data[0], e.data[1]); break;
            case ControlChange: HandleMidi(0xB0 | ch, e.data[0], e.data[1]); break;
            case PitchBend: HandleMidi(0xE0 | ch, e.data[0], e.data[1]); break;
            case ChannelPressure: HandleMidi(0xD0 | ch, e.data[0], 0); break;
            case ProgramChange:
                if(ChannelOk(0xC0 | ch))
                    g_pending_program = e.data[0];
                break;
            default: break;
        }
    }
}

// --- MIDI CC out ---------------------------------------------------------
//
// Every panel move goes out of J3 as the same CC that would have caused it, so
// a take can be recorded and played back into the synth. Deliberately ONE
// message per pass at 100 Hz: MIDI is 31250 baud, about 330 three-byte messages
// a second, and a panel with 32 parameters could saturate it in a heartbeat.
// One knob moving sends ~100 values a second, which is finer than the pots are
// even scanned; several knobs share that budget round-robin.
static uint8_t  g_cc_sent[128];
static bool     g_cc_primed  = false;
static uint32_t g_cc_last_ms = 0;
static int      g_cc_scan    = 0;

/** The CC each parameter answers to, and its current 7-bit value. */
static uint8_t CcForIndex(int i)
{
    if(i < Ui::kNumPots * 2)
        return static_cast<uint8_t>(i < Ui::kNumPots ? kCcHarmonics + i
                                                     : kCcEnvToTimbre + i - Ui::kNumPots);
    switch(i - Ui::kNumPots * 2)
    {
        case 0: return kCcEngine;
        case 1: return kCcCharacterType;
        case 2: return kCcMovementType;
        case 3: return kCcTextureType;
        case 4: return kCcSpaceType;
        case 5: return kCcVoiceMode;
        case 6: return kCcFreeze;
        default: return static_cast<uint8_t>(kCcBypassBase + (i - Ui::kNumPots * 2 - 7));
    }
}
static constexpr int kCcWatched = Ui::kNumPots * 2 + 11;

static uint8_t CcValueForIndex(int i)
{
    auto step = [](int v, int n) {
        return static_cast<uint8_t>((v * 127 + (n - 1) / 2) / (n > 1 ? n - 1 : 1));
    };
    if(i < Ui::kNumPots * 2)
        return static_cast<uint8_t>(ui.Value(static_cast<ParamId>(i)) * 127.f + 0.5f);
    switch(i - Ui::kNumPots * 2)
    {
        case 0:
            return step(static_cast<int>(patch.engine), static_cast<int>(EngineId::kCount));
        case 1: return step(patch.type[TextureChain::kCharacter], fx::Character::kNumTypes);
        case 2: return step(patch.type[TextureChain::kMovement], fx::Movement::kNumTypes);
        case 3: return step(patch.type[TextureChain::kTexture], fx::Texture::kNumTypes);
        case 4: return step(patch.type[TextureChain::kSpace], fx::Space::kNumTypes);
        case 5:
            return step(static_cast<int>(patch.voice_mode), static_cast<int>(VoiceMode::kCount));
        case 6: return patch.freeze ? 127 : 0;
        default:
            return patch.bypass[i - Ui::kNumPots * 2 - 7] ? 127 : 0;
    }
}


/** At most one changed value per call, round-robin so no parameter starves.
 *  Out of the TRS jack and, when a computer has it open, USB-MIDI. */
static void SendCcChanges(uint32_t now)
{
    if(now - g_cc_last_ms < 10)
        return;
    g_cc_last_ms = now;
    for(int n = 0; n < kCcWatched; n++)
    {
        const int     i  = (g_cc_scan + n) % kCcWatched;
        const uint8_t cc = CcForIndex(i);
        const uint8_t v  = CcValueForIndex(i);
        if(g_cc_primed && v == g_cc_sent[cc])
            continue;
        g_cc_sent[cc] = v;
        g_cc_scan     = i + 1;
        if(!g_cc_primed)
            continue; // the first pass only learns where everything is
        const uint8_t ch = static_cast<uint8_t>(globals.midi_out_channel > 0
                                                    ? globals.midi_out_channel - 1
                                                    : 0);
        uint8_t       msg[3] = {static_cast<uint8_t>(0xB0 | ch), cc, v};
        if(midi)
            midi->SendMessage(msg, 3);
        if(tud_midi_mounted())
            tud_midi_stream_write(0, msg, 3);
        return;
    }
    g_cc_primed = true;
}

/** Everything the instrument has been told, put back the way it shipped.
 *
 *  Presets, gestures and instrument state. (On Rev A it kept the pot wiring
 *  map; Rev B's satellites need none.)
 *
 *  The gestures are invalidated by writing zeros over each header's magic
 *  rather than by erasing: flash can always clear bits, so a four-byte write
 *  turns a valid header into an invalid one. Erasing 24 regions of 128 KB
 *  instead would take the better part of a minute with the panel frozen. A
 *  later save to any of those slots erases it properly anyway. */
static void FactoryReset()
{
    Log("factory reset: presets, gestures and settings");

    BuildFactoryBank(g_factory_bank);
    preset_store.GetSettings() = g_factory_bank;
    preset_store.Save();

    const uint32_t zero = 0;
    for(int i = 0; i < PresetBank::kNumSlots; i++)
        hw.qspi.Write(GestureOffsetForSlot(i),
                      sizeof(zero),
                      reinterpret_cast<uint8_t*>(const_cast<uint32_t*>(&zero)));
    g_gesture.Clear();

    InstrumentState& st  = state_store.GetSettings();
    st.magic             = kStateMagic;
    st.version           = kStateVersion;
    st.last_preset       = 0;
    st.midi_channel      = 0;
    st.midi_out_channel  = 1;
    st.reserved          = 0;
    state_store.Save();
    globals.midi_channel     = st.midi_channel;
    globals.midi_out_channel = st.midi_out_channel;

    const StoredPreset& first = preset_store.GetSettings().slot[0];
    PresetToPatch(first, patch);
    ui.NotePresetLoaded(first, 0);
    ui.DropPickup();
    g_discrete_changed = true;
    Log("factory reset: done, %s loaded", first.name);
}

/** What a slot actually plays.
 *
 *  A slot with nothing saved in it plays Init, taken from HERE rather than from
 *  the stored bytes. A bank written before empty slots were playable holds a
 *  default Patch in them, whose morph sits exactly on the waveshape midpoint
 *  where Timbre does nothing; substituting at load time means those banks
 *  behave like a fresh one WITHOUT a version bump, which would reject the bank
 *  in flash and throw away every preset already saved over a factory slot.
 *
 *  `used` stays 0, so the screen still says the slot is empty and the browser
 *  still offers it. The Ui is told about THIS rather than about the stored
 *  bytes, so a slot loaded this way starts clean instead of showing the
 *  unsaved `*` the instant it lands. */
static StoredPreset EmptyAware(const StoredPreset& stored)
{
    if(stored.used)
        return stored;
    StoredPreset out;
    PatchToPreset(InitPatch(), stored.name, out);
    out.used = 0;
    return out;
}

/** Note the slot to boot into next time. Deferred: the
 *  write is a 64 KB erase, and there is no reason to stall the panel with one
 *  the instant a preset is chosen. */
static void RememberPreset(int slot, uint32_t now)
{
    InstrumentState& st = state_store.GetSettings();
    if(st.last_preset == static_cast<uint16_t>(slot))
        return;
    st.last_preset     = static_cast<uint16_t>(slot);
    g_state_dirty      = true;
    g_state_changed_ms = now;
}

/** Push the patch into the voices and the chain. Control rate. */
static void ApplyPatch()
{
    voices.ApplyPatch(patch);
    for(int s = 0; s < TextureChain::kNumSlots; s++)
    {
        chain.SetAmount(s, patch.amount[s]);
        chain.SetSecondary(s, patch.secondary[s]);
        chain.SetOption(s, patch.option[s]);
        chain.SetType(s, patch.type[s]); // crossfades if it changed
        chain.SetBypass(s, patch.bypass[s]);
    }
    Space& sp = chain.space();
    sp.SetTime(patch.space_time);
    sp.SetFeedback(patch.space_feedback);
    sp.SetGrain(patch.space_grain);
    sp.SetPitch(patch.grain_pitch);
    sp.SetSpread(patch.grain_spread);
    sp.SetFreeze(patch.freeze);
    chain.SetTilt(patch.tilt);
    chain.SetTrim(patch.gain);
    chain.SetVolume(globals.volume);
}


/** Services the chain, USB and MIDI. Also handed to the OLED driver as its
 *  yield, so a screen refresh does not stall the panel or MIDI: the chain is on
 *  its own UART and USB on its own port, so neither touches the display's bus.
 *  Deliberately no logging. */
static void PumpIo()
{
    sat_port.Process(sats);
    rodeo::UsbTask(); // TinyUSB, reconnecting, and 'B' to the bootloader
    MidiTask();
}

/** 128x64. The drawing lives in common/screen.h so it can be rendered on a
 *  host; what stays here is the part that is about this machine -- pushing the
 *  frame out page by page, with the panel pumped in between. */
static void DrawScreen()
{
    screen::Draw(display, ui.display(), g_scope);
    display.Update(); // pages out, PumpIo() between each
}

// --- the panel, from the chain -------------------------------------------

/** Rebuild the map from what the chain found. */
static void MapChain()
{
    uint8_t kinds[rodeo::SatChain::kMaxSatellites], slots[rodeo::SatChain::kMaxSatellites];
    const int n = sats.Satellites();
    for(int i = 0; i < n; i++)
    {
        kinds[i] = sats.Satellite(i).kind;
        slots[i] = sats.Satellite(i).slots;
    }
    g_map = MapPanel(kinds, slots, n);
}

// A press and its release can both land between two passes of the Ui (an OLED
// frame is ~23 ms; the chain scans every 4). The chain counts presses, so one
// that came and went is still seen: it is shown to the Ui as held for one pass
// and let go on the next, which the Ui reads as a tap.
static bool g_enc_shown[Ui::kNumEncoders];
static bool g_enc_release_next[Ui::kNumEncoders];

/** The panel's controls as the Ui wants them. Pots come conditioned from the
 *  SDK (SatChain::Pot: smoothed, with a dead zone at each end so the stops
 *  reach a true 0 and 1). A pot that is not on the chain reads 0 and, never
 *  moving, never takes hold of anything. */
static void ReadPanel(UiInput& in)
{
    for(int i = 0; i < Ui::kNumPots; i++)
    {
        const PanelMap::Control& c = g_map.pot[i];
        in.pot[i]                  = c.Present() ? sats.Pot(c.sat, c.slot) : 0.f;
    }
    for(int e = 0; e < Ui::kNumEncoders; e++)
    {
        const PanelMap::Control& c = g_map.enc[e];
        if(!c.Present())
        {
            in.enc_delta[e] = 0;
            in.enc_held[e]  = false;
            continue;
        }
        in.enc_delta[e]    = static_cast<int16_t>(sats.EncoderSteps(c.sat, c.slot));
        const bool down    = sats.Pressed(c.sat, c.slot);
        const int  presses = sats.Presses(c.sat, c.slot);
        bool       held    = down;
        if(g_enc_release_next[e])
        {
            g_enc_release_next[e] = false;
            held                  = down && presses > 0; // pressed again already
        }
        else if(!down && presses > 0 && !g_enc_shown[e])
        {
            held                  = true; // a whole tap between two passes
            g_enc_release_next[e] = true;
        }
        g_enc_shown[e] = held;
        in.enc_held[e] = held;
    }
}

/** The satellites' LEDs say what the panel is waiting for:
 *
 *    pot bank       steady, or a slow blink while any of its knobs is still
 *                   waiting to catch its parameter (pickup), on the layer
 *                   SHIFT has chosen
 *    slot encoders  dim, bright while SHIFT is held
 *    NAV / MAIN     dim; the gesture recorder blinks it fast while armed or
 *                   recording, slowly while a loop plays
 *
 *  Set every pass: SetLed only stores, and the chain sends it with each scan. */
static void SetLeds()
{
    constexpr uint8_t kDim = 24, kOn = 96, kBright = 255;
    uint8_t           level[rodeo::SatChain::kMaxSatellites] = {};
    uint8_t           mode[rodeo::SatChain::kMaxSatellites]  = {};
    bool              used[rodeo::SatChain::kMaxSatellites]  = {};
    const DisplayState& d = ui.display();

    for(int i = 0; i < Ui::kNumPots; i++)
    {
        const PanelMap::Control& c = g_map.pot[i];
        if(!c.Present())
            continue;
        used[c.sat]  = true;
        level[c.sat] = kOn;
        if(ui.WaitingForPickup(i))
            mode[c.sat] = SAT_LED_SLOW_BLINK;
    }
    // The slot column first; then MAIN, which shows the recorder; then NAV, if
    // it is on a satellite of its own.
    for(int e = 0; e < TextureChain::kNumSlots; e++)
    {
        const PanelMap::Control& c = g_map.enc[e];
        if(!c.Present() || used[c.sat])
            continue;
        used[c.sat]  = true;
        level[c.sat] = d.shift ? kBright : kDim;
    }
    const PanelMap::Control& m = g_map.enc[Ui::kMainEncoder];
    if(m.Present() && !used[m.sat])
    {
        const bool busy = d.gesture[0] == 'A' || d.gesture[0] == 'R'; // ARM, REC
        const bool loop = d.gesture[0] == 'L';                       // LOOP
        used[m.sat]     = true;
        level[m.sat]    = busy || loop ? kBright : kDim;
        mode[m.sat] = busy ? SAT_LED_FAST_BLINK : loop ? SAT_LED_SLOW_BLINK : SAT_LED_STEADY;
    }
    const PanelMap::Control& n = g_map.enc[Ui::kNavEncoder];
    if(n.Present() && !used[n.sat])
    {
        used[n.sat]  = true;
        level[n.sat] = kDim;
    }
    for(int i = 0; i < sats.Satellites(); i++)
        if(used[i])
            sats.SetLed(i, level[i], mode[i]);
}

static const char* ChainStateName(rodeo::SatChain::State s)
{
    switch(s)
    {
        case rodeo::SatChain::State::kPowerWait: return "powering up";
        case rodeo::SatChain::State::kDiscover: return "discovering";
        case rodeo::SatChain::State::kScan: return "scanning";
        case rodeo::SatChain::State::kFindBreak: return "finding a break";
        case rodeo::SatChain::State::kPartial: return "broken";
        case rodeo::SatChain::State::kVersion: return "WRONG SATELLITE FIRMWARE";
    }
    return "?";
}

static const char* KindName(uint8_t kind)
{
    switch(kind)
    {
        case SAT_KIND_POT: return "pot";
        case SAT_KIND_BUTTON: return "button";
        case SAT_KIND_ENCODER: return "encoder";
        case SAT_KIND_SWITCH: return "switch";
        case SAT_KIND_POT_BANK_4: return "pot bank";
        case SAT_KIND_ENC_BANK_4: return "encoder bank";
        case SAT_KIND_BUTTON_BANK_4: return "button bank";
        default: return "other";
    }
}

/** What the panel is, and what it reads: 's' on the serial port. */
static void DumpPanel()
{
    Log("chain: %s, %d satellite(s), %lu good scans, %lu bad%s",
        ChainStateName(sats.GetState()),
        sats.Satellites(),
        static_cast<unsigned long>(sats.GoodScans()),
        static_cast<unsigned long>(sats.BadScans()),
        sats.BrokenAfter() >= 0 ? " (a break after the last one listed)" : "");
    for(int i = 0; i < sats.Satellites(); i++)
        Log("  %d: %s (fw %d.%d)",
            i + 1,
            KindName(sats.Satellite(i).kind),
            sats.Satellite(i).fw_major,
            sats.Satellite(i).fw_minor);
    Log("panel: %d/%d pots, %d/%d encoders%s",
        g_map.PotsFound(),
        PanelMap::kPots,
        g_map.EncodersFound(),
        PanelMap::kEncoders,
        g_map.Complete() ? "" : " (incomplete: missing controls do nothing)");
    for(int row = 0; row < 4; row++)
    {
        FixedCapStr<128> line("  row ");
        line.AppendInt(row + 1);
        line.Append(":");
        for(int col = 0; col < 4; col++)
        {
            const int                k = row * 4 + col;
            const PanelMap::Control& c = g_map.pot[k];
            line.Append(" ");
            if(!c.Present())
            {
                line.Append("  -  ");
                continue;
            }
            line.AppendFloat(sats.Pot(c.sat, c.slot), 2);
            line.Append(ui.WaitingForPickup(k) ? "~" : " "); // ~ = not caught yet
        }
        Log("%s", line.Cstr());
    }
    static const char* const kEncName[Ui::kNumEncoders]
        = {"CHARACTER", "MOVEMENT", "TEXTURE", "SPACE", "MAIN", "NAV"};
    FixedCapStr<160> line("  encoders:");
    for(int e = 0; e < Ui::kNumEncoders; e++)
    {
        const PanelMap::Control& c = g_map.enc[e];
        line.Append(" ");
        line.Append(kEncName[e]);
        if(!c.Present())
            line.Append("=-");
        else
        {
            line.Append("=");
            line.AppendInt(c.sat + 1);
            line.Append(".");
            line.AppendInt(c.slot + 1);
            if(sats.Pressed(c.sat, c.slot))
                line.Append("*");
        }
    }
    Log("%s", line.Cstr());
}

/** What the screen currently depends on, folded into one value: redrawing only
 *  when this changes keeps the bus idle while nothing is moving, which is what
 *  leaves room for the hub. */
static uint32_t ScreenSignature(const DisplayState& d, uint32_t extra)
{
    uint32_t h = 2166136261u;
    auto     mix = [&h](uint32_t v) { h = (h ^ v) * 16777619u; };
    auto     mix_ptr
        = [&mix](const char* p) { mix(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p))); };
    mix(static_cast<uint32_t>(d.mode) * 0x1000u + static_cast<uint32_t>(d.browser_slot));
    mix(static_cast<uint32_t>(d.menu_index));
    mix_ptr(d.gesture);
    // BY CONTENT, not by pointer. These two live in fixed buffers that are
    // rewritten in place, so hashing the pointer says they never change -- which
    // left a settings page or a name waiting for the one-second heartbeat before
    // it redrew, and felt like the encoder was not working (2026-09-25).
    mix(static_cast<uint32_t>(d.page_index));
    for(const char* c = d.page_value; *c; c++)
        mix(static_cast<uint32_t>(*c));
    for(const char* c = d.name_text; *c; c++)
        mix(static_cast<uint32_t>(*c));
    mix(static_cast<uint32_t>(d.name_cursor));
    mix(d.reset_armed ? 1u : 0u);
    mix_ptr(d.pending);
    mix_ptr(d.engine);
    mix_ptr(d.voice_mode);
    mix(static_cast<uint32_t>(d.preset_slot));
    for(int s = 0; s < fx::TextureChain::kNumSlots; s++)
    {
        mix_ptr(d.slot_type[s]);
        mix(d.slot_bypass[s] ? 1u : 0u);
    }
    mix(d.freeze ? 1u : 0u);
    mix(d.shift ? 1u : 0u);
    mix_ptr(d.param);
    mix(static_cast<uint32_t>(d.value * 255.f)); // a pixel's worth of the bar
    mix(static_cast<uint32_t>(d.pickup_hint + 2));
    mix(d.show_value ? 1u : 0u);
    mix_ptr(d.message);
    mix_ptr(d.notice);
    mix_ptr(d.preset_name);
    mix(d.preset_dirty ? 1u : 0u);
    mix(static_cast<uint32_t>(d.readout));
    mix_ptr(d.choice);
    for(int i = 0; i < 4; i++)
        mix(static_cast<uint32_t>(d.env[i] * 255.f));
    mix(static_cast<uint32_t>(d.env_moving + 2));
    mix(extra);
    return h;
}


/** Load a slot: the browser's request, NAV's turn, or a Program Change. The
 *  pots are wherever the last patch left them, so every one has to be caught
 *  again before it takes hold. */
static void LoadSlot(int slot, uint32_t now)
{
    StoredPreset sp           = EmptyAware(preset_store.GetSettings().slot[slot]);
    bool         engine_known = true;
    PresetToPatch(sp, patch, &engine_known);
    ui.DropPickup();
    ui.NotePresetLoaded(sp, slot);
    RememberPreset(slot, now);
    g_discrete_changed = true;
    // A preset saved with a gesture starts moving when it loads. An empty slot
    // has none, and this clears whatever was looping.
    const bool with_gesture = LoadGestureForSlot(slot);
    Log("preset %d loaded: %s%s%s%s",
        slot + 1,
        sp.name,
        sp.used ? "" : "  (empty slot: Init)",
        with_gesture ? "  (+ gesture, looping)" : "",
        engine_known ? ""
                     : "  (WARNING: its engine is gone from this build; using virtual-analog)");
}

/** Said when a terminal opens the serial port: what is running, and how to
 *  play it. */
static void PrintBanner()
{
    Log("=== rodeo-002 synth v%s (Rev B) === built %s %s", kVersionString, __DATE__, __TIME__);
    Log("OLED %s", g_have_oled ? "yes" : "NO");
    if(g_slots_filled)
        Log("presets: %d empty slot(s) filled from the factory bank", g_slots_filled);
    if(g_boot_preset >= 0)
        Log("preset %d loaded at boot: %s%s%s",
            g_boot_preset + 1,
            preset_store.GetSettings().slot[g_boot_preset].name,
            g_boot_engine_known ? "" : "  (its engine is gone; using virtual-analog)",
            g_boot_gesture ? "  (+ gesture, looping)" : "");
    DumpPanel();
    Log("Knobs inert after a preset loads are PICKUP: a pot takes hold when it crosses");
    Log("the value the preset loaded, the screen says UP/DN, and its bank's LED blinks.");
    Log("MIDI on the TRS jack and USB. Every panel parameter is also on CC:");
    Log("  70-85  main layer, panel order (70 harmonics .. 85 space mix)");
    Log("  90-105 shift layer, same order (90 env>timbre .. 105 space damp)");
    Log("  110 engine  111-114 slot types  115 voice mode  116 freeze");
    Log("  117-120 slot bypass   1 mod wheel   64 sustain   Program Change = slot");
    Log("s = panel and chain, B = reboot into the bootloader");
}

static void SerialTask()
{
    static bool was_connected = false;
    const bool  connected     = tud_cdc_connected();
    if(connected && !was_connected)
        PrintBanner();
    was_connected = connected;
    while(tud_cdc_available())
        if(static_cast<char>(tud_cdc_read_char()) == 's')
            DumpPanel();
}

static void WaitBlocks(uint32_t n)
{
    const uint32_t start = g_blocks;
    while((g_blocks - start) < n)
        ;
}

int main(void)
{
    hw.Init();
    rodeo::InitAudio4x4(hw, kBlockSize);

    daisysp::ReverbSc* reverb = new(g_reverb_mem) daisysp::ReverbSc();
    chain.Init(kSampleRate, {g_grain_l, g_grain_r, g_pre_l, g_pre_r, reverb});
    voices.Init(kSampleRate, kBlockSize);
    ui.Init(patch, globals);
    ApplyPatch();

    // The preset bank. The factory sounds are the store's defaults, so an
    // instrument that has never been saved to still boots with something to
    // play, and an erased store comes back with them rather than empty slots.
    {
        BuildFactoryBank(g_factory_bank);
        preset_store.Init(g_factory_bank, kPresetStoreOffset);
        // A v2 bank is brought forward rather than thrown away: v3 only
        // reinterprets the four bytes `release` used to sit in, so the layout
        // is identical and the migration is to set every gain to unity.
        g_bank_migrated = preset_store.GetSettings().MigrateFromV2();
        if(!preset_store.GetSettings().Valid())
            preset_store.GetSettings() = g_factory_bank; // older layout, or corrupt
        if(g_bank_migrated)
            preset_store.Save();
        // New factory sounds reach an instrument that has already been saved to
        // by filling its empty slots. Nothing already there is touched.
        g_slots_filled = FillEmptySlots(preset_store.GetSettings(), g_factory_bank);
        if(g_slots_filled)
            preset_store.Save();
        ui.SetBank(&preset_store.GetSettings());
        g_gesture.Init(g_gesture_buf, GestureRecorder::kMaxFrames);
        ui.SetGesture(&g_gesture);

        // Boot into whatever was last loaded -- as STORED, so power-up is
        // always a known-good sound and the screen's * is what tells you the
        // patch has drifted since (Derek, 2026-09-24). Slot 1 if nothing has
        // been chosen yet, or if the stored choice is out of range.
        InstrumentState defaults{kStateMagic, kStateVersion, 0, 0, 1, 0};
        state_store.Init(defaults, kStateStoreOffset);
        InstrumentState& st = state_store.GetSettings();
        if(st.magic != kStateMagic || st.version != kStateVersion
           || st.last_preset >= PresetBank::kNumSlots || st.midi_channel < 0
           || st.midi_channel > 16 || st.midi_out_channel < 1 || st.midi_out_channel > 16)
            st = defaults;
        globals.midi_channel     = st.midi_channel;
        globals.midi_out_channel = st.midi_out_channel;
        // No `used` test: NAV can leave you parked on an empty slot, and
        // coming back up on Init under the name you left is what continuity
        // means. EmptyAware decides what an empty slot plays.
        const StoredPreset boot
            = EmptyAware(preset_store.GetSettings().slot[st.last_preset]);
        bool known = true;
        PresetToPatch(boot, patch, &known);
        ui.NotePresetLoaded(boot, static_cast<int>(st.last_preset));
        ui.DropPickup();
        current_engine = patch.engine;
        voices.SetEngine(patch.engine);
        ApplyPatch();
        g_boot_preset       = static_cast<int>(st.last_preset);
        g_boot_engine_known = known;
        g_boot_gesture      = LoadGestureForSlot(g_boot_preset);
    }

    // The OLED, on the motherboard's I2C1. Rev B's bus has its own pull-ups,
    // so it is tried whatever else is plugged in, and used only if it answered.
    {
        OledDisplayType::Config ocfg;
        auto& tcfg                     = ocfg.driver_config.transport_config;
        tcfg.i2c_address               = board::i2c::kOledAddr;
        tcfg.i2c_config.periph         = I2CHandle::Config::Peripheral::I2C_1;
        tcfg.i2c_config.pin_config.scl = board::ToDaisy(board::pin::kI2cScl);
        tcfg.i2c_config.pin_config.sda = board::ToDaisy(board::pin::kI2cSda);
        tcfg.i2c_config.speed          = kI2cSpeed;
        display.Init(ocfg);
        display.Fill(false);
        // A splash, so the instrument says what it is and which firmware it is
        // running before anything else happens.
        display.SetCursor(30, 14);
        display.WriteString("RODEO", Font_11x18, true);
        display.SetCursor(34, 36);
        display.WriteString("rodeo-002", Font_6x8, true);
        {
            FixedCapStr<16> ver("v");
            ver.Append(kVersionString);
            display.SetCursor(static_cast<uint8_t>(64 - 3 * ver.Size()), 48);
            display.WriteString(ver, Font_6x8, true);
        }
        display.DrawLine(24, 32, 103, 32, true);
        display.Update();
        g_have_oled = rodeo::OledLinkOk();
        // The OLED yields mid-transfer so the panel stays responsive.
        rodeo::SetOledYield(PumpIo);
    }

    g_block_ticks = static_cast<uint32_t>(
        static_cast<uint64_t>(System::GetTickFreq()) * kBlockSize / 48000u);

    // MIDI on the jack board's TRS, through USART1 on Rev B's pins.
    midi = new(g_midi_mem) MidiUartHandler();
    MidiUartHandler::Config midi_cfg;
    midi_cfg.transport_config.periph = UartHandler::Config::Peripheral::USART_1;
    midi_cfg.transport_config.rx     = board::ToDaisy(board::pin::kMidiRx);
    midi_cfg.transport_config.tx     = board::ToDaisy(board::pin::kMidiTx);
    midi->Init(midi_cfg);
    midi->StartReceive();

    // The satellite chain: discovery starts once the satellites have booted.
    sats.Init(rodeo::SatChain::Config(), System::GetUs());
    sat_port.Init();

    // USB on the USB-C: MIDI and the serial log.
    rodeo::UsbPortInit();
    tusb_rhport_init_t dev_init = {TUSB_ROLE_DEVICE, TUSB_SPEED_AUTO};
    tusb_init(BOARD_TUD_RHPORT, &dev_init);

    rodeo::StartAudio4x4(hw, AudioCallback);

    uint32_t last_apply = 0, last_print = 0, last_draw = 0, last_sig = 0, loops = 0,
             last_scope = 0;
    while(1)
    {
        PumpIo();
        SerialTask();

        // --- the panel ---------------------------------------------------
        UiInput in;
        in.now_ms = System::GetNow();
        if(sats.Changed())
        {
            // A satellite came or went, or the ring broke: the controls may
            // all be somewhere else now. Nothing may jump, so every pot has to
            // be caught again.
            MapChain();
            ui.DropPickup();
            for(int e = 0; e < Ui::kNumEncoders; e++)
                g_enc_shown[e] = g_enc_release_next[e] = false;
            Log("chain changed:");
            DumpPanel();
        }
        ReadPanel(in);
        if(g_map.PotsFound() || g_map.EncodersFound())
            g_discrete_changed |= ui.Update(in);

        if(state_store.GetSettings().midi_channel != globals.midi_channel
           || state_store.GetSettings().midi_out_channel != globals.midi_out_channel)
        {
            state_store.GetSettings().midi_channel     = globals.midi_channel;
            state_store.GetSettings().midi_out_channel = globals.midi_out_channel;
            g_state_dirty                              = true;
            g_state_changed_ms                         = in.now_ms;
        }
        if(g_state_dirty && in.now_ms - g_state_changed_ms > kStateSettleMs)
        {
            g_state_dirty = false;
            state_store.Save();
        }

        SendCcChanges(in.now_ms);

        if(ui.TakeFactoryReset())
            FactoryReset();

        // --- preset load / save -----------------------------------------
        // Both are done here, never in the callback: a save erases a 64 KB
        // sector, which stalls this loop for a fraction of a second.
        if(g_pending_program >= 0)
        {
            const int slot    = g_pending_program;
            g_pending_program = -1;
            if(slot < PresetBank::kNumSlots)
                LoadSlot(slot, in.now_ms);
        }
        {
            const PresetRequest req = ui.TakePresetRequest();
            PresetBank&         bank = preset_store.GetSettings();
            if(req.action == PresetAction::kLoad)
                LoadSlot(req.slot, in.now_ms);
            else if(req.action == PresetAction::kSave)
            {
                FixedCapStr<16> fallback("User ");
                fallback.AppendInt(req.slot + 1);
                PatchToPreset(patch,
                              req.name && req.name[0] ? req.name : fallback.Cstr(),
                              bank.slot[req.slot]);
                preset_store.Save();
                SaveGestureForSlot(req.slot);
                // Saving makes the patch the preset: no longer modified, and
                // this is the slot to come back to next time.
                ui.NotePresetLoaded(bank.slot[req.slot], req.slot);
                RememberPreset(req.slot, in.now_ms);
                Log("preset %d saved: %s%s",
                    req.slot + 1,
                    bank.slot[req.slot].name,
                    g_gesture.length_frames() ? "  (+ gesture)" : "");
            }
        }

        // An engine swap rebuilds every voice, so the callback is kept out of
        // the voices while it happens.
        if(g_discrete_changed)
        {
            g_discrete_changed = false;
            if(patch.engine != current_engine)
            {
                g_voices_locked = true;
                WaitBlocks(2);
                voices.SetEngine(patch.engine);
                current_engine  = patch.engine;
                g_voices_locked = false;
            }
            ApplyPatch();
            // Recompute the cap: an expensive Space type costs voices.
            voices.SetMaxVoices(CostModel::MaxVoices(
                patch.engine, CostModel::ChainCost(chain), patch.sub_level > 0.f));
        }

        if(g_blocks - last_apply >= 5) // ~200 Hz
        {
            last_apply = g_blocks;
            ApplyPatch();
        }

        // TWO PACES, because the two things on screen change for different
        // reasons. Anything the panel did redraws as soon as it happened, at up
        // to ~40 fps -- that is a knob feeling responsive. The scope changes
        // constantly on its own, so BY ITSELF it redraws at ~10 fps. A frame is
        // ~23 ms of bus; the panel and MIDI are pumped between its pages.
        ui.Refresh();
        SetLeds();
        const DisplayState& ds = ui.display();
        const bool          scope_on
            = ds.mode == UiMode::kNormal && ds.readout != Readout::kEnvelope;
        if(g_have_oled && g_blocks - last_draw >= 24)
        {
            const uint32_t sig        = ScreenSignature(ds, 0u); // all but the scope
            const bool     ui_changed = sig != last_sig;
            const bool     scope_due
                = scope_on && g_blocks - last_draw >= 100 && g_scope.Hash() != last_scope;
            if(ui_changed || scope_due || g_blocks - last_draw >= 1000)
            {
                last_sig   = sig;
                last_scope = scope_on ? g_scope.Hash() : 0u;
                last_draw  = g_blocks;
                DrawScreen();
            }
        }

        if(g_blocks - last_print >= 2000) // every 2 s
        {
            last_print            = g_blocks;
            const uint32_t blocks = g_busy_blocks;
            const float    load   = blocks ? static_cast<float>(g_busy_ticks)
                                            / (static_cast<float>(blocks * g_block_ticks)) * 100.f
                                         : 0.f;
            g_busy_ticks  = 0;
            g_busy_blocks = 0;
            const float chain_cost = CostModel::ChainCost(chain);
            const float predicted
                = CostModel::PredictLoad(patch.engine, voices.ActiveVoices(), chain_cost);
            Log("%s %s | voices %d/%d | chain %s+%s+%s+%s | load %d%% (predicted %d%%) | loop %dHz | sats %d, %lu bad scans",
                EngineName(patch.engine),
                VoiceModeName(patch.voice_mode),
                voices.ActiveVoices(),
                voices.GetMaxVoices(),
                TextureChain::TypeName(0, chain.GetType(0)),
                TextureChain::TypeName(1, chain.GetType(1)),
                TextureChain::TypeName(2, chain.GetType(2)),
                TextureChain::TypeName(3, chain.GetType(3)),
                static_cast<int>(load),
                static_cast<int>(predicted),
                static_cast<int>(loops / 2), // over the 2 s window
                sats.Satellites(),
                static_cast<unsigned long>(sats.BadScans()));
            loops = 0;
        }
        loops++;
        hw.SetLed(voices.ActiveVoices() > 0);
    }
}
