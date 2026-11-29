#include "usb_port.h"

#include "daisy.h"
#include "dfu.h"
#include "tusb.h"

static_assert(BOARD_TUD_RHPORT == RODEO_USB_RHPORT,
              "tusb_config.h must set BOARD_TUD_RHPORT to RODEO_USB_RHPORT");

extern "C"
{
    static void TinyUsbIrq(void) { tusb_int_handler(RODEO_USB_RHPORT, true); }
    // audio_4x4.cpp's, when it's in the build
    void rodeo_audio4x4_stop_for_reboot() __attribute__((weak));

    uint32_t tusb_time_millis_api(void) { return daisy::System::GetNow(); }
}

namespace rodeo
{
namespace
{
#ifdef RODEO_USB_HS
constexpr IRQn_Type kIrq = OTG_HS_IRQn;
#else
constexpr IRQn_Type kIrq = OTG_FS_IRQn;
#endif

// 256 entries covers the H750's 16 + 150 vectors; VTOR needs the table aligned
// to its size rounded up to a power of two. DTCM, so no cache between the CPU's
// writes and the vector fetch.
alignas(1024) uint32_t ram_vectors[256] __attribute__((section(".dtcmram_bss")));

void RouteIrqToTinyUsb()
{
    uint32_t const* vectors = (uint32_t const*)SCB->VTOR;
    if(vectors != ram_vectors)
    {
        for(int i = 0; i < 256; i++)
            ram_vectors[i] = vectors[i];
    }
    ram_vectors[16 + kIrq] = (uint32_t)&TinyUsbIrq;
    __disable_irq();
    SCB->VTOR = (uint32_t)ram_vectors;
    __DSB();
    __ISB();
    __enable_irq();
}
} // namespace

void UsbPortInit()
{
    RouteIrqToTinyUsb();

    GPIO_InitTypeDef g = {};
    g.Mode             = GPIO_MODE_AF_PP;
    g.Pull             = GPIO_NOPULL;
    g.Speed            = GPIO_SPEED_FREQ_HIGH;
#ifdef RODEO_USB_HS
    // PB14 DM, PB15 DP: the OTG_HS core's (USB1's) embedded full-speed PHY.
    __HAL_RCC_GPIOB_CLK_ENABLE();
    g.Pin       = GPIO_PIN_14 | GPIO_PIN_15;
    g.Alternate = GPIO_AF12_OTG1_FS;
    HAL_GPIO_Init(GPIOB, &g);
#else
    // PA11 DM, PA12 DP: the OTG_FS core (USB2).
    __HAL_RCC_GPIOA_CLK_ENABLE();
    g.Pin       = GPIO_PIN_11 | GPIO_PIN_12;
    g.Alternate = GPIO_AF10_OTG2_HS; // the FS core's AF on the H750
    HAL_GPIO_Init(GPIOA, &g);
#endif

    // libDaisy's System::Init already clocks both cores' USB kernel clock from
    // HSI48 (one USBSEL for both).
    HAL_PWREx_EnableUSBVoltageDetector();
#ifdef RODEO_USB_HS
    __HAL_RCC_USB1_OTG_HS_CLK_ENABLE();
    __HAL_RCC_USB1_OTG_HS_ULPI_CLK_DISABLE(); // no external PHY
#else
    __HAL_RCC_USB2_OTG_FS_CLK_ENABLE();
#endif

    // Neither port has VBUS on its sense pin (PA9 / PB13), so sensing is off and
    // TinyUSB forces the B-session valid.
    tud_configure_dwc2_t cfg = CFG_TUD_CONFIGURE_DWC2_DEFAULT;
    cfg.vbus_sensing         = false;
    tud_configure(RODEO_USB_RHPORT, TUD_CFGID_DWC2, &cfg);

    // Audio (SAI DMA, libDaisy's priority 0) must be able to preempt USB.
    NVIC_SetPriority(kIrq, 6);
}

namespace
{
volatile bool reboot_wanted = false; // 'B' arrived on the serial port
bool          wanted_set    = false;

// Long enough off the bus for a computer to notice the device left, as the
// examples' disk mode found (examples/usb_storage).
constexpr uint32_t kOffBusMs = 300;
// Unconfigured this long, the computer must have missed it: a computer
// configures a device within a second of seeing it.
constexpr uint32_t kRetryMs = 5000;
} // namespace

void UsbTask()
{
    tud_task();
#if CFG_TUD_CDC
    // TinyUSB clears it when it initialises the class, so set it once running
    if(!wanted_set)
    {
        tud_cdc_set_wanted_char('B');
        wanted_set = true;
    }
#endif
    if(reboot_wanted)
        RebootToBootloader();

    // Reconnecting: off the bus for kOffBusMs after kRetryMs unconfigured
    static uint32_t since   = daisy::System::GetNow();
    static bool     off_bus = false;
    uint32_t        now     = daisy::System::GetNow();
    if(tud_mounted())
        since = now;
    else if(!off_bus && now - since >= kRetryMs)
    {
        tud_disconnect();
        off_bus = true;
        since   = now;
    }
    else if(off_bus && now - since >= kOffBusMs)
    {
        tud_connect();
        off_bus = false;
        since   = now;
    }
}

void RebootToBootloader()
{
    if(rodeo_audio4x4_stop_for_reboot)
        rodeo_audio4x4_stop_for_reboot();
#if CFG_TUD_CDC
    if(tud_cdc_connected())
    {
        tud_cdc_write_str("rebooting into the bootloader (DFU on the USB-C)\r\n");
        tud_cdc_write_flush();
    }
#endif
    // Let what's queued (that line, a host protocol reply) leave, then go
    uint32_t start = daisy::System::GetNow();
    while(daisy::System::GetNow() - start < 50)
        tud_task();
    tud_disconnect();
    daisy::System::Delay(kOffBusMs);
    ResetToDfu();
    for(;;) {}
}
} // namespace rodeo

#if CFG_TUD_CDC
// 'B' alone on the serial port: the whole of what's waiting, so a 'B' inside a
// firmware's own serial traffic isn't taken for it.
extern "C" void tud_cdc_rx_wanted_cb(uint8_t itf, char wanted_char)
{
    if(itf == 0 && wanted_char == 'B' && tud_cdc_n_available(itf) == 1)
        rodeo::reboot_wanted = true;
}
#endif
