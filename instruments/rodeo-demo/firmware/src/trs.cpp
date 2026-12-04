// The TRS MIDI jack. See trs.h.
#include "trs.h"
#include "daisy_seed.h"
#include "board.h"
#include "board_daisy.h"

using namespace daisy;

namespace trs
{
namespace
{
MidiUartHandler midi;

// Bytes waiting to go out. 1 KB is a third of a second of the jack's time.
constexpr size_t kOut = 1024;
uint8_t          out[kOut];
uint32_t         head = 0, tail = 0; // tail - head bytes waiting
} // namespace

void Init()
{
    MidiUartHandler::Config cfg;
    cfg.transport_config.periph = UartHandler::Config::Peripheral::USART_1;
    cfg.transport_config.rx     = board::ToDaisy(board::pin::kMidiRx);
    cfg.transport_config.tx     = board::ToDaisy(board::pin::kMidiTx);
    midi.Init(cfg);
    midi.StartReceive();
}

void Read(void (*to)(uint8_t, uint8_t, uint8_t), void (*sysex)(const uint8_t*, size_t))
{
    midi.Listen();
    while(midi.HasEvents())
    {
        MidiEvent e  = midi.PopEvent();
        uint8_t   ch = (uint8_t)(e.channel & 0x0F);
        switch(e.type)
        {
            case NoteOn: to(0x90 | ch, e.data[0], e.data[1]); break;
            case NoteOff: to(0x80 | ch, e.data[0], e.data[1]); break;
            case ControlChange:
            case ChannelMode: // CC 120..127: all sound off, all notes off and the like
                to(0xB0 | ch, e.data[0], e.data[1]);
                break;
            case PitchBend: to(0xE0 | ch, e.data[0], e.data[1]); break;
            case ProgramChange: to(0xC0 | ch, e.data[0], 0); break;
            case SystemCommon:
                if(e.sc_type == SystemExclusive && e.sysex_message_len < SYSEX_BUFFER_LEN)
                {
                    // libDaisy keeps what came between F0 and F7: put them back
                    uint8_t m[SYSEX_BUFFER_LEN + 2];
                    size_t  n = 0;
                    m[n++]    = 0xF0;
                    for(size_t i = 0; i < e.sysex_message_len; i++)
                        m[n++] = e.sysex_data[i];
                    m[n++] = 0xF7;
                    sysex(m, n);
                }
                break;
            default: break;
        }
    }
}

size_t Room()
{
    return kOut - (tail - head);
}

bool Write(const uint8_t* b, size_t n)
{
    if(n > Room())
        return false;
    for(size_t i = 0; i < n; i++)
        out[(tail + i) % kOut] = b[i];
    tail += n;
    return true;
}

bool Idle()
{
    return head == tail;
}

void Pump()
{
    // The data register takes a byte while the last one is still shifting out
    while(head != tail && (USART1->ISR & USART_ISR_TXE_TXFNF))
        USART1->TDR = out[head++ % kOut];
}
} // namespace trs
