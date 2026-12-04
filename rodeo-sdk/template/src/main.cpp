// Rodeo app template.
//
// Boots the Daisy Seed, comes up on USB as "Rodeo App" (MIDI and a serial
// port), and blinks the Seed's LED: slowly until a computer has configured the
// USB, then fast. The smallest program that proves the toolchain, the board,
// USB and the flash path. Copy this folder to start an app.
//
// board.h has the Rev B pin map; board_daisy.h turns its pins into libDaisy's.
// src/tusb_config.h is what the computer sees. examples/host adds the host
// protocol, so tools/rodeo-console shows the app's parameters.

#include "daisy_seed.h"
#include "board.h"
#include "tusb.h"
#include "usb_port.h"

using namespace daisy;

DaisySeed hw;

int main(void)
{
    hw.Init();

    rodeo::UsbPortInit();
    tusb_rhport_init_t dev_init = {TUSB_ROLE_DEVICE, TUSB_SPEED_AUTO};
    tusb_init(BOARD_TUD_RHPORT, &dev_init);

    uint32_t blink = 0;
    bool     on    = false;
    for(;;)
    {
        rodeo::UsbTask(); // TinyUSB, reconnecting, and 'B' to the bootloader

        // MIDI from the computer: the app's to handle; here it's dropped
        uint8_t pk[4];
        while(tud_midi_available() && tud_midi_packet_read(pk)) {}

        // The serial port: drop what arrives ('B' never reaches here)
        while(tud_cdc_available())
            tud_cdc_read_char();

        uint32_t now = System::GetNow();
        if(now - blink >= (tud_mounted() ? 125u : 500u))
        {
            blink = now;
            hw.SetLed(on = !on);
        }
    }
}
