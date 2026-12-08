// LibreIR link adapter: a Raspberry Pi Pico (RP2040) or Pico 2 (RP2350) between a USB port and a serial link of the
// transputer kind (two wires, each byte acknowledged), with three control lines (reset, analyse/aux out, error in).
// It replaces the PC's old link interface card for LibreIR. Frames over USB (CDC serial): see
// libreir/src/core/sallylink.h.
//
//   PC -> adapter: command byte, payload length (2 bytes, little endian), payload
//     'W' bytes                 send over the link, each byte acknowledged          -> 'w' status
//     'R' n (4) timeout ms (2)  receive n bytes (n <= READ_MAX)                     -> 'r' status [n bytes]
//     'S' line (1) value (1)    set a control line                                  -> 's' status
//     'G' line (1)              read a control line                                 -> 'g' status value (1)
//     'X'                       reset the link (reset line pulsed)                  -> 'x' status
//     'V'                       name and version                                    -> 'v' length (1) text
//   status: 0 done, 1 timed out, 2 error
//
// Pins and link speed: set below (or with -D at build time); the defaults are a first guess until the bench's link
// has been recorded with the logic analyser. Every input from the bench goes through a 5 V tolerant buffer
// (74LVC245 at 3.3 V); outputs drive the bench's 5 V TTL inputs directly (3.3 V is a valid high).
#include <stdio.h>
#include <string.h>

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "link.pio.h"
#include "pico/stdlib.h"

#ifndef LINK_BITRATE
#define LINK_BITRATE 10000000   // bits per second: 10 or 20 Mbit/s
#endif
#ifndef PIN_LINK_OUT
#define PIN_LINK_OUT 2          // to the bench's link input
#endif
#ifndef PIN_LINK_IN
#define PIN_LINK_IN 3           // from the bench's link output (through the buffer)
#endif
#ifndef PIN_RESET
#define PIN_RESET 4             // reset out, active high
#endif
#ifndef PIN_ANALYSE
#define PIN_ANALYSE 5           // second control output (line 0x14 bit 6)
#endif
#ifndef PIN_ERROR
#define PIN_ERROR 6             // error in (through the buffer); high = no error
#endif
#ifndef RESET_ACTIVE_LOW
#define RESET_ACTIVE_LOW 0
#endif
#ifndef ERROR_ACTIVE_LOW
#define ERROR_ACTIVE_LOW 0      // 0: a high error pin means an error
#endif

#define VERSION "LibreIR link adapter 0.1"
#define READ_MAX 16384
#define ACK_TIMEOUT_US 200000   // one byte's acknowledge

// Control lines, numbered as the PC driver numbers them (offsets from the card's base address):
//   0x10 read:  bit 0 = no error (error pin), the others 0
//   0x14 write: bit 6 = second control output; the other bits are kept and read back
//   0x10 write / 0x11 write: reset / analyse directly (1 = asserted), as on the classic link cards
#define LINE_STATUS 0x10
#define LINE_CONTROL 0x14
#define LINE_ANALYSE 0x11

static PIO pio = pio0;
static uint sm_tx, sm_rx, link_tx_offset, link_rx_offset;
static uint8_t control_value;

// received data bytes not yet asked for (acknowledged at once, so the bench never waits on the PC)
static uint8_t ring[32768];
static volatile uint32_t ring_head, ring_tail;
static volatile uint32_t acks_pending;   // acknowledges received for our data bytes
static uint8_t readbuf[READ_MAX];

static void send_ack(void) { pio_sm_put_blocking(pio, sm_tx, 0); }

// moves everything from the receiver's FIFO: data into the ring (and acknowledge it), acknowledges counted
static void poll_rx(void) {
    while (!pio_sm_is_rx_fifo_empty(pio, sm_rx)) {
        uint32_t w = pio_sm_get(pio, sm_rx) >> 23;
        if (w == 0x1ff) {
            acks_pending++;
        } else {
            uint32_t next = (ring_head + 1) % sizeof ring;
            if (next != ring_tail) {   // full ring: no acknowledge, the bench waits (never happens with READ_MAX reads)
                ring[ring_head] = (uint8_t)w;
                ring_head = next;
                send_ack();
            }
        }
    }
}

static bool link_write_byte(uint8_t b) {
    acks_pending = 0;
    pio_sm_put_blocking(pio, sm_tx, 1u | ((uint32_t)b << 1));
    absolute_time_t until = make_timeout_time_us(ACK_TIMEOUT_US);
    while (acks_pending == 0) {
        poll_rx();
        if (time_reached(until)) return false;
    }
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

static void usb_write(const void* buf, int n) { stdio_put_string((const char*)buf, n, false, false); }

static void reply(char letter, uint8_t status) {
    uint8_t r[2] = {(uint8_t)letter, status};
    usb_write(r, 2);
}

static void led(bool on) {
#ifdef PICO_DEFAULT_LED_PIN
    gpio_put(PICO_DEFAULT_LED_PIN, on);
#else
    (void)on;
#endif
}

static void set_reset(bool on) { gpio_put(PIN_RESET, RESET_ACTIVE_LOW ? !on : on); }

static void link_reset(void) {
    pio_sm_set_enabled(pio, sm_tx, false);
    pio_sm_set_enabled(pio, sm_rx, false);
    pio_sm_clear_fifos(pio, sm_tx);
    pio_sm_clear_fifos(pio, sm_rx);
    pio_sm_restart(pio, sm_tx);
    pio_sm_restart(pio, sm_rx);
    pio_sm_exec(pio, sm_tx, pio_encode_set(pio_pins, 0));
    pio_sm_exec(pio, sm_tx, pio_encode_jmp(link_tx_offset));
    pio_sm_exec(pio, sm_rx, pio_encode_jmp(link_rx_offset));
    ring_head = ring_tail = 0;
    acks_pending = 0;
    set_reset(true);
    sleep_ms(10);
    set_reset(false);
    sleep_ms(10);
    pio_sm_set_enabled(pio, sm_tx, true);
    pio_sm_set_enabled(pio, sm_rx, true);
}

static uint8_t read_line(uint8_t line) {
    if (line == LINE_STATUS) {
        bool level = gpio_get(PIN_ERROR);
        bool ok = ERROR_ACTIVE_LOW ? level : !level;   // ok: no error asserted
        return ok ? 1 : 0;
    }
    if (line == LINE_CONTROL) return control_value;
    return 0;
}

static bool set_line(uint8_t line, uint8_t value) {
    switch (line) {
    case LINE_CONTROL:
        control_value = value;
        gpio_put(PIN_ANALYSE, (value & 0x40) != 0);
        return true;
    case LINE_STATUS:   // classic cards: writing 1 to base+0x10 asserts reset
        set_reset(value & 1);
        return true;
    case LINE_ANALYSE:
        gpio_put(PIN_ANALYSE, value & 1);
        return true;
    default:
        return false;
    }
}

static void cmd_write(uint16_t len) {
    uint8_t status = 0;
    for (uint32_t i = 0; i < len; i++) {
        int c = usb_getc(1000000);
        if (c < 0) {   // the PC stopped sending inside a frame
            reply('w', 2);
            return;
        }
        if (status == 0 && !link_write_byte((uint8_t)c)) status = 1;   // keep reading the frame after a timeout
    }
    reply('w', status);
}

static void cmd_read(uint32_t n, uint16_t timeout_ms) {
    if (n > READ_MAX) {
        reply('r', 2);
        return;
    }
    absolute_time_t until = make_timeout_time_ms(timeout_ms ? timeout_ms : 1);
    uint32_t got = 0;
    while (got < n) {
        poll_rx();
        while (got < n && ring_tail != ring_head) {
            readbuf[got++] = ring[ring_tail];
            ring_tail = (ring_tail + 1) % sizeof ring;
            until = make_timeout_time_ms(timeout_ms ? timeout_ms : 1);   // timeout counts from the last byte
        }
        if (got < n && time_reached(until)) {
            reply('r', 1);
            return;
        }
    }
    reply('r', 0);
    usb_write(readbuf, (int)n);
}

static void setup_link(void) {
    float sys = (float)clock_get_hz(clk_sys);
    uint off_tx = pio_add_program(pio, &link_tx_program);
    uint off_rx = pio_add_program(pio, &link_rx_program);
    sm_tx = pio_claim_unused_sm(pio, true);
    sm_rx = pio_claim_unused_sm(pio, true);

    pio_gpio_init(pio, PIN_LINK_OUT);
    pio_sm_set_consecutive_pindirs(pio, sm_tx, PIN_LINK_OUT, 1, true);
    pio_sm_config c = link_tx_program_get_default_config(off_tx);
    sm_config_set_out_pins(&c, PIN_LINK_OUT, 1);
    sm_config_set_set_pins(&c, PIN_LINK_OUT, 1);
    sm_config_set_out_shift(&c, true, false, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv(&c, sys / (2.0f * LINK_BITRATE));
    pio_sm_init(pio, sm_tx, off_tx, &c);

    pio_gpio_init(pio, PIN_LINK_IN);
    gpio_pull_down(PIN_LINK_IN);   // an open input reads as an idle link
    pio_sm_set_consecutive_pindirs(pio, sm_rx, PIN_LINK_IN, 1, false);
    c = link_rx_program_get_default_config(off_rx);
    sm_config_set_in_pins(&c, PIN_LINK_IN);
    sm_config_set_jmp_pin(&c, PIN_LINK_IN);
    sm_config_set_in_shift(&c, true, false, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, sys / (4.0f * LINK_BITRATE));
    pio_sm_init(pio, sm_rx, off_rx, &c);

    link_tx_offset = off_tx;
    link_rx_offset = off_rx;
}

int main(void) {
    set_sys_clock_khz(120000, true);   // 10 Mbit/s: 6 and 3 cycles per PIO step, no fractional jitter
    stdio_init_all();

    gpio_init(PIN_RESET);
    gpio_set_dir(PIN_RESET, GPIO_OUT);
    set_reset(false);
    gpio_init(PIN_ANALYSE);
    gpio_set_dir(PIN_ANALYSE, GPIO_OUT);
    gpio_put(PIN_ANALYSE, 0);
    gpio_init(PIN_ERROR);
    gpio_set_dir(PIN_ERROR, GPIO_IN);
    gpio_pull_down(PIN_ERROR);   // unconnected: no error
#ifdef PICO_DEFAULT_LED_PIN
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
#endif

    setup_link();
    pio_sm_set_enabled(pio, sm_tx, true);
    pio_sm_set_enabled(pio, sm_rx, true);

    for (;;) {
        poll_rx();
        int c = usb_getc(100);
        if (c < 0) continue;
        uint8_t hdr[2];
        if (!usb_read(hdr, 2)) continue;
        uint16_t len = (uint16_t)(hdr[0] | hdr[1] << 8);
        led(true);
        uint8_t p[8];
        switch (c) {
        case 'W':
            cmd_write(len);
            break;
        case 'R':
            if (len == 6 && usb_read(p, 6))
                cmd_read((uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24), (uint16_t)(p[4] | p[5] << 8));
            else
                reply('r', 2);
            break;
        case 'S':
            if (len == 2 && usb_read(p, 2)) reply('s', set_line(p[0], p[1]) ? 0 : 2);
            else reply('s', 2);
            break;
        case 'G':
            if (len == 1 && usb_read(p, 1)) {
                uint8_t r[3] = {'g', 0, read_line(p[0])};
                usb_write(r, 3);
            } else {
                reply('g', 2);
            }
            break;
        case 'X':
            link_reset();
            reply('x', 0);
            break;
        case 'V': {
            char t[64];
            int n = snprintf(t, sizeof t, "%s, %d Mbit/s", VERSION, LINK_BITRATE / 1000000);
            uint8_t h[2] = {'v', (uint8_t)n};
            usb_write(h, 2);
            usb_write(t, n);
            break;
        }
        default: {   // unknown command: drop its payload
            uint8_t sink;
            for (uint16_t i = 0; i < len; i++)
                if (!usb_read(&sink, 1)) break;
            reply((char)(c | 0x20), 2);
        }
        }
        stdio_flush();
        led(false);
    }
}
