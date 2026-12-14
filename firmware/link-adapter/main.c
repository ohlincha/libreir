// Sally link adapter, version 2 (DESIGN.md): a Raspberry Pi Pico 2 between a USB port and Sally's link cable, in
// place of the PC's interface card. LibreIR speaks the bench's own dialogue through it. The adapter sends bytes (each
// one acknowledged by the bench before the next goes), acknowledges and keeps every byte the bench sends, and reads
// the voltages of cable pins 8 and 9. Pico 2 (RP2350) only: the transmitter uses an RP2350 PIO feature.
//
// Wiring (stage 1, on the line-probe board, BUILD.md): link out GP15 -> 220 ohm -> cable pin 1; link in cable pin 2 ->
// 74LVC245 -> GP3; cable pin 8 -> divider -> 74HC4051 Y7 (S0..S2 = GP18..GP20) -> GP26; pin 9 -> divider -> GP27;
// the dividers' bias -> GP28.
//
// USB frames (CDC serial). PC -> adapter: command byte, payload length (2 bytes, little endian), payload.
//   'W' bytes                send over the link, each acknowledged (200 ms each)     -> 'w' status
//   'R' n (4) timeout ms (2) receive n bytes (n <= 16384; timeout after the last)    -> 'r' status [n bytes]
//   'A'                      bytes waiting                                           -> 'a' status count (4)
//   'G' pin (1)              voltage of cable pin 8 or 9                             -> 'g' status millivolts (2)
//   'X'                      forget the bytes waiting, clear the error counts        -> 'x' status
//   'E'                      error counts: broken bytes, lost bytes (ring full), stray acknowledgements (4 each)
//                                                                                    -> 'e' status counts (12)
//   'L' on (1)               internal loopback: the receiver listens to the output pin (1) or to the input (0),
//                            for testing without the bench or a wire                 -> 'l' status
//   'V'                      name and version                                        -> 'v' length (1) text
//   status: 0 done, 1 timed out (no acknowledgement / not enough bytes; these stay waiting), 2 error
#include <stdio.h>
#include <string.h>

#include "hardware/adc.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "link.pio.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "tusb.h"

#if !PICO_RP2350
#error "the link adapter needs a Pico 2 (RP2350)"
#endif

#define VERSION "LibreIR link adapter 0.3 (Sally, version 2)"
#define GP_TX 15
#define GP_RX 3
#define GP_S0 18
#define BITRATE 10000000u
#define ACK_TIMEOUT_US 200000u
#define READ_MAX 16384u
#define NRX (256u * 1024u)                     // received bytes: ~6 s of stream
#define NTX 4096u

static PIO pio = pio0;
static uint sm_rx, sm_tx, off_rx;

// core 1 -> core 0
static uint8_t rxbuf[NRX];
static volatile uint32_t rx_head, rx_tail;     // core 1 writes head, core 0 writes tail
static volatile uint32_t n_broken, n_lost, n_stray;
// core 0 -> core 1
static uint8_t txbuf[NTX];
static volatile uint32_t tx_head, tx_tail;     // core 0 writes head, core 1 writes tail
static volatile uint32_t tx_acked;             // core 1: bytes sent and acknowledged (an index like tx_tail)
static volatile uint32_t tx_failed;            // core 1: a byte was not acknowledged in time (count)

// ---------------------------------------------------------------- core 1: the link
static void __not_in_flash_func(core1_main)(void) {
    bool waiting = false;                      // a byte sent, its acknowledgement not yet seen
    uint32_t sent_at = 0;
    for (;;) {
        if (!pio_sm_is_rx_fifo_empty(pio, sm_rx)) {
            uint32_t w = pio_sm_get(pio, sm_rx) >> 22;
            if (w == 0x3ff) {                  // an acknowledgement from the bench
                if (waiting) {
                    waiting = false;
                    tx_acked = tx_tail;
                }
                else n_stray = n_stray + 1;     // e.g. the one at bench power-on
            } else if (w & 0x100) {
                n_broken = n_broken + 1;
            } else {
                uint32_t h = rx_head, t = rx_tail;
                __dmb();
                if (h - t >= NRX) {
                    n_lost = n_lost + 1;
                } else {
                    rxbuf[h % NRX] = (uint8_t)w;
                    __dmb();
                    rx_head = h + 1;
                }
            }
        }
        uint32_t now = time_us_32();
        if (waiting && now - sent_at > ACK_TIMEOUT_US) {
            waiting = false;
            tx_failed = tx_failed + 1;
            __dmb();
            uint32_t h = tx_head;              // drop the rest of this write
            tx_tail = h;
            tx_acked = h;
        }
        if (!waiting && tx_tail != tx_head) {
            uint32_t t = tx_tail;
            __dmb();
            pio_sm_put(pio, sm_tx, 1u | ((uint32_t)txbuf[t % NTX] << 1));
            __dmb();
            tx_tail = t + 1;
            waiting = true;
            sent_at = now;
        }
    }
}

// ---------------------------------------------------------------- USB
static void usb_raw(const void* buf, int n) { stdio_put_string((const char*)buf, n, false, false); }

// Writes all n bytes, as the USB buffer takes them: the room check and the write happen with interrupts off, so the
// stdio background task cannot run in between and the write is never cut short.
static bool usb_write(const void* buf, uint32_t n) {
    const uint8_t* p = (const uint8_t*)buf;
    absolute_time_t until = make_timeout_time_ms(2000);
    while (n) {
        uint32_t irq = save_and_disable_interrupts();
        bool up = tud_cdc_connected();
        uint32_t k = up ? tud_cdc_write_available() : 0;
        if (k > n) k = n;
        if (k) usb_raw(p, (int)k);
        restore_interrupts(irq);
        if (!up) return false;
        p += k;
        n -= k;
        if (n) {
            stdio_flush();
            if (time_reached(until)) return false;
        }
    }
    stdio_flush();
    return true;
}

static int usb_getc(uint32_t timeout_us) { return getchar_timeout_us(timeout_us); }

static bool usb_read(uint8_t* buf, int n) {
    for (int i = 0; i < n; i++) {
        int c = usb_getc(1000000);
        if (c < 0) return false;
        buf[i] = (uint8_t)c;
    }
    return true;
}

static void reply(char letter, uint8_t status, const void* data, uint32_t n) {
    uint8_t r[2] = {(uint8_t)letter, status};
    usb_write(r, 2);
    if (n) usb_write(data, n);
}

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

// ---------------------------------------------------------------- commands
static void cmd_write(uint16_t len) {
    uint32_t failed0 = tx_failed;
    bool bad = false;
    for (uint32_t i = 0; i < len; i++) {
        int c = usb_getc(1000000);
        if (c < 0) { reply('w', 2, NULL, 0); return; }
        if (bad) continue;                     // read the rest of the frame
        while (tx_head - tx_tail >= NTX && tx_failed == failed0) tight_loop_contents();
        if (tx_failed != failed0) { bad = true; continue; }
        txbuf[tx_head % NTX] = (uint8_t)c;
        __dmb();
        tx_head = tx_head + 1;
    }
    // done when core 1 has seen the last byte's acknowledgement, or gave up on one (after 200 ms)
    uint32_t end = tx_head;
    while (!bad && tx_failed == failed0 && tx_acked != end) tight_loop_contents();
    reply('w', (bad || tx_failed != failed0) ? 1 : 0, NULL, 0);
}

static uint8_t readbuf[READ_MAX];

static void cmd_read(uint32_t n, uint16_t timeout_ms) {
    if (n > READ_MAX) { reply('r', 2, NULL, 0); return; }
    uint32_t have = rx_head - rx_tail;
    absolute_time_t until = make_timeout_time_ms(timeout_ms);
    while (have < n) {
        uint32_t h = rx_head - rx_tail;
        if (h != have) { have = h; until = make_timeout_time_ms(timeout_ms); }   // timeout after the last byte
        if (time_reached(until)) { reply('r', 1, NULL, 0); return; }
        tight_loop_contents();
    }
    __dmb();
    uint32_t t = rx_tail;
    for (uint32_t i = 0; i < n; i++) readbuf[i] = rxbuf[(t + i) % NRX];
    __dmb();
    rx_tail = t + n;
    reply('r', 0, readbuf, n);
}

static uint16_t adc_mv(uint input) {
    adc_select_input(input);
    uint32_t s = 0;
    for (int i = 0; i < 16; i++) s += adc_read();
    return (uint16_t)(s * 3300u / (16u * 4095u));
}

// the voltage of cable pin 8 or 9: the line-probe board divides it (100 kOhm to the pin, 10 kOhm to the bias)
static bool pin_mv(uint8_t pin, uint16_t* mv) {
    if (pin == 8) {
        for (int i = 0; i < 3; i++) gpio_put(GP_S0 + i, 1);   // Y7
        sleep_us(50);
    } else if (pin != 9) {
        return false;
    }
    int32_t node = adc_mv(pin == 8 ? 0 : 1), bias = adc_mv(2);
    int32_t v = bias + (node - bias) * 11;
    *mv = v < 0 ? 0 : (uint16_t)v;
    return true;
}

// ---------------------------------------------------------------- set-up
static void rx_start(uint pin) {
    pio_sm_set_enabled(pio, sm_rx, false);
    pio_sm_config c = link_rx_program_get_default_config(off_rx);
    sm_config_set_in_pins(&c, pin);
    sm_config_set_jmp_pin(&c, pin);
    sm_config_set_in_shift(&c, true, false, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (8.0f * BITRATE));
    if (pin == GP_RX) {
        gpio_init(GP_RX);
        gpio_set_dir(GP_RX, GPIO_IN);
        gpio_disable_pulls(GP_RX);
    }
    pio_sm_init(pio, sm_rx, off_rx, &c);
    pio_sm_set_enabled(pio, sm_rx, true);
}

static void link_init(void) {
    // the output first, driven low: the bench's input sees an idle line from now on
    gpio_init(GP_TX);
    gpio_put(GP_TX, 0);
    gpio_set_dir(GP_TX, GPIO_OUT);

    off_rx = pio_add_program(pio, &link_rx_program);
    uint off_tx = pio_add_program(pio, &link_tx_program);
    sm_rx = pio_claim_unused_sm(pio, true);
    sm_tx = pio_claim_unused_sm(pio, true);
    float sys = (float)clock_get_hz(clk_sys);

    rx_start(GP_RX);
    pio_sm_config c;
    c = link_tx_program_get_default_config(off_tx);
    sm_config_set_out_pins(&c, GP_TX, 1);
    sm_config_set_sideset_pins(&c, GP_TX);
    sm_config_set_out_shift(&c, true, false, 32);
    sm_config_set_mov_status(&c, STATUS_IRQ_SET, 0);   // mov x, status: IRQ 0 (acknowledge wanted)
    sm_config_set_clkdiv(&c, sys / (2.0f * BITRATE));
    pio_sm_set_pins_with_mask(pio, sm_tx, 0, 1u << GP_TX);
    pio_sm_set_consecutive_pindirs(pio, sm_tx, GP_TX, 1, true);
    pio_gpio_init(pio, GP_TX);
    pio_sm_init(pio, sm_tx, off_tx, &c);

    pio_interrupt_clear(pio, 0);
    pio_sm_set_enabled(pio, sm_tx, true);
}

int main(void) {
    set_sys_clock_khz(160000, true);   // RX 8 cycles per bit (clock / 2), TX 2 cycles per bit (clock / 8)
    link_init();
    stdio_init_all();
    adc_init();
    adc_gpio_init(26);
    adc_gpio_init(27);
    adc_gpio_init(28);
    for (int i = 0; i < 3; i++) {
        gpio_init(GP_S0 + i);
        gpio_set_dir(GP_S0 + i, GPIO_OUT);
    }
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
    multicore_launch_core1(core1_main);

    for (;;) {
        int c = usb_getc(1000);
        if (c < 0) continue;
        uint8_t hdr[2];
        if (!usb_read(hdr, 2)) continue;
        uint16_t len = (uint16_t)(hdr[0] | hdr[1] << 8);
        uint8_t p[16];
        gpio_put(PICO_DEFAULT_LED_PIN, 1);
        switch (c) {
        case 'W':
            cmd_write(len);
            break;
        case 'R':
            if (len == 6 && usb_read(p, 6))
                cmd_read((uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24), (uint16_t)(p[4] | p[5] << 8));
            else
                reply('r', 2, NULL, 0);
            break;
        case 'A': {
            uint8_t r[4];
            put32(r, rx_head - rx_tail);
            reply('a', 0, r, 4);
            break;
        }
        case 'G': {
            uint16_t mv;
            if (len == 1 && usb_read(p, 1) && pin_mv(p[0], &mv)) {
                uint8_t r[2] = {(uint8_t)mv, (uint8_t)(mv >> 8)};
                reply('g', 0, r, 2);
            } else {
                reply('g', 2, NULL, 0);
            }
            break;
        }
        case 'X':
            rx_tail = rx_head;
            n_broken = n_lost = n_stray = 0;
            reply('x', 0, NULL, 0);
            break;
        case 'E': {
            uint8_t r[12];
            put32(r, n_broken); put32(r + 4, n_lost); put32(r + 8, n_stray);
            reply('e', 0, r, 12);
            break;
        }
        case 'L':
            if (len == 1 && usb_read(p, 1)) {
                rx_start(p[0] ? GP_TX : GP_RX);   // the PIO reads a pin's level even while it drives it
                reply('l', 0, NULL, 0);
            } else {
                reply('l', 2, NULL, 0);
            }
            break;
        case 'V': {
            uint8_t h[2] = {'v', (uint8_t)strlen(VERSION)};
            usb_write(h, 2);
            usb_write(VERSION, (uint32_t)strlen(VERSION));
            break;
        }
        default:
            for (uint16_t i = 0; i < len; i++) usb_getc(100000);   // skip the payload
            reply((char)(c | 0x20), 2, NULL, 0);
        }
        gpio_put(PICO_DEFAULT_LED_PIN, 0);
    }
}
