// What the sequencer plays, on its way to the TRS MIDI out: a byte at a time, from
// the audio callback. A MIDI byte takes 320 us and an audio block 333, so a byte a
// block keeps the wire nearly full and never waits, and nothing the main loop does
// (USB, a SysEx reply, the card saving) can hold the clock up. The out runs the
// same with USB plugged in or not.
//
// Clock, Start and Stop go ahead of notes still queued, between one byte and the
// next, as MIDI allows: a chord landing with a clock tick doesn't delay the tick.
//
// All of it is called from the audio callback. No hardware here, so the host tests
// (../tests/seq_test.cpp) cover it.
#pragma once
#include <stdint.h>

class TrsOut
{
  public:
    enum Mode
    {
        kOff,
        kClock, // clock, Start and Stop: sync for a drum machine or a sequencer
        kAll,   // and the notes, channel = track
    };

    /** What goes out, once a block. Leaving kAll ends the notes still sounding. */
    void SetMode(int mode)
    {
        if(mode_ == kAll && mode != kAll)
            for(int ch = 0; ch < 16; ch++)
                for(int n = 0; n < 128; n++)
                    if(Sounding(ch, n))
                        Off(ch, n);
        mode_ = mode;
    }

    /** A message the sequencer plays: a note on or off, or a real-time byte. */
    void Queue(uint8_t status, uint8_t d1, uint8_t d2)
    {
        if(status >= 0xF8)
        {
            if(mode_ != kOff)
                realtime_.Push(status);
            return;
        }
        int ch = status & 0x0F, note = d1 & 0x7F;
        if((status & 0xF0) == 0x90 && d2 > 0)
        {
            // Room is kept for the note offs: a note too many is dropped whole
            if(mode_ != kAll || notes_.Free() < 3 + 3 * (sounding_ + 1))
                return;
            Send(status, d1, d2);
            if(!Sounding(ch, note))
                on_[ch][note >> 5] |= 1u << (note & 31), sounding_++;
        }
        else if(Sounding(ch, note)) // only a note that went out
            Off(ch, note);
    }

    /** The next byte for the wire: false if there's none. */
    bool Next(uint8_t& byte)
    {
        if(realtime_.Pop(byte))
            return true;
        return notes_.Pop(byte);
    }

  private:
    template <uint32_t N>
    struct Ring
    {
        uint8_t  b[N];
        uint32_t head = 0, tail = 0;
        int      Free() const { return (int)(N - (head - tail)); }
        void     Push(uint8_t v)
        {
            if(Free() > 0)
                b[head++ % N] = v;
        }
        bool Pop(uint8_t& v)
        {
            if(head == tail)
                return false;
            v = b[tail++ % N];
            return true;
        }
    };

    bool Sounding(int ch, int n) const { return on_[ch][n >> 5] >> (n & 31) & 1; }
    void Send(uint8_t a, uint8_t b, uint8_t c)
    {
        notes_.Push(a);
        notes_.Push(b);
        notes_.Push(c);
    }
    void Off(int ch, int n)
    {
        Send((uint8_t)(0x80 | ch), (uint8_t)n, 0);
        on_[ch][n >> 5] &= ~(1u << (n & 31));
        sounding_--;
    }

    int        mode_     = kOff;
    int        sounding_ = 0;
    uint32_t   on_[16][4] = {};
    Ring<512>  notes_;
    Ring<32>   realtime_;
};
