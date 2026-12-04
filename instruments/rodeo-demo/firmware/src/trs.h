// The TRS MIDI jack, both ways: in, what libDaisy's MIDI parser makes of it,
// SysEx included; out, bytes handed to the UART as fast as it takes them
// (31250 baud: about 3 a millisecond), never waiting for it. libDaisy's own
// send waits for every byte, and its DMA send can't run beside the DMA that
// receives, so the bytes go to the UART's data register one at a time.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace trs
{
void Init();

/** From the main loop. Each channel message to midi (status with its channel,
 *  then the data bytes; Program Change has no second), and each SysEx, whole
 *  from F0 to F7, to sysex. A SysEx longer than libDaisy keeps (128 bytes) is
 *  dropped rather than passed on cut short. */
void Read(void (*midi)(uint8_t status, uint8_t d1, uint8_t d2),
          void (*sysex)(const uint8_t* m, size_t n));

/** Bytes that can be queued now. */
size_t Room();

/** Queue bytes to go out: all of them, or none if there isn't Room(). */
bool Write(const uint8_t* b, size_t n);

/** Nothing waiting to go. */
bool Idle();

/** From the main loop: gives the UART what it can take now. */
void Pump();
} // namespace trs
