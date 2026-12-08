// LibreIR link adapter: a Raspberry Pi Pico (RP2040) or Pico 2 (RP2350) between a USB port and a serial link of the
// transputer kind (two wires, each byte acknowledged) with three control lines (reset, analyse, error). It replaces
// the PC's old link interface card for LibreIR. Frames over USB (CDC serial), see libreir/src/core/sallylink.h:
//
//   PC -> adapter: command byte, payload length (2 bytes, little endian), payload
//     'W' bytes                 send over the link, each byte acknowledged          -> 'w' status
//     'R' n (4) timeout ms (2)  receive n bytes (n <= 16384)                        -> 'r' status [n bytes]
//     'S' line (1) value (1)    set a control line                                  -> 's' status
//     'G' line (1)              read a control line                                 -> 'g' status value (1)
//     'X'                       reset the link (reset line pulsed)                  -> 'x' status
//     'V'                       name and version                                    -> 'v' length (1) text
//     'C' config (10)           use these roles and speed                           -> 'c' status
//     'Q'                       the roles and speed in use                          -> 'q' status config (10)
//     'P'                       find roles and speed: reset + a memory read each    -> 'p' status [config (10)]
//   status: 0 done, 1 timed out / nothing found, 2 error
//   config: link bit rate (4), then the cable pins (1..9, 0 = none) of data out, data in, reset, analyse, error,
//           then flags: bit 0 reset active low, bit 1 error active low
//
// Hardware (see README.md): each of the cable's five signal pins (1, 2, 5, 8, 9) has
//   an input:  cable pin -> 74LVC245 (at 3.3 V, 5 V tolerant inputs) -> GP21, GP22, GP26, GP27, GP28
//   an output: GP2..GP6 -> 74AHCT125 gate (at 5 V) -> 330 ohm -> cable pin; the gate is enabled by GP16..GP20
//              (low = on; 10 k pull-up to 3.3 V, so every output is off until the firmware gives that pin a role)
// so any pin can take any role; a wrong guess costs at most a few mA through the 330 ohm.
#include <stdio.h>
#include <string.h>

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "link.pio.h"
#include "pico/stdlib.h"

#define VERSION "LibreIR link adapter 0.2"
#define READ_MAX 16384
#define ACK_TIMEOUT_US 200000   // one byte's acknowledge

#define NSIG 5
static const uint8_t cable_pin[NSIG] = {1, 2, 5, 8, 9};
#define GP_OUT(i) (2 + (i))
static const uint8_t gp_in[NSIG] = {21, 22, 26, 27, 28};
#define GP_IN(i) (gp_in[i])
#define GP_OE(i) (16 + (i))

// Control lines, numbered as the PC driver numbers them (offsets from the old card's base address):
//   0x10 read:  bit 0 = no error;  0x10 write: reset (1 = asserted)
//   0x11 write: analyse (1 = asserted)
//   0x14 write: bit 6 = analyse; the value is kept and read back
#define LINE_STATUS 0x10
#define LINE_ANALYSE 0x11
#define LINE_CONTROL 0x14

typedef struct {
    uint32_t bitrate;
    int8_t out, in, reset, analyse, error;   // signal index 0..4, -1 none
    bool reset_low, error_low;
} Config;

// first guess from the multimeter check: data out 1, data in 2, reset 9 (held high by the old card), analyse 8, error 5
static Config cfg = {10000000, 0, 1, 4, 3, 2, true, false};

static PIO pio = pio0;
static uint sm_tx, sm_rx, off_tx, off_rx;
static uint8_t control_value;

static uint8_t ring[32768];   // bytes from the bench not yet asked for (acknowledged at once)
static uint32_t ring_head, ring_tail, acks_pending;
static uint8_t readbuf[READ_MAX];

// ---------------------------------------------------------------- pins and roles

static void output_enable(int i, bool on) { gpio_put(GP_OE(i), !on); }

static void set_reset(bool on) {
    if (cfg.reset >= 0) gpio_put(GP_OUT(cfg.reset), cfg.reset_low ? !on : on);
}

static void set_analyse(bool on) {
    if (cfg.analyse >= 0) gpio_put(GP_OUT(cfg.analyse), on);
}

static bool error_asserted(void) {
    if (cfg.error < 0) return false;
    bool level = gpio_get(GP_IN(cfg.error));
    return cfg.error_low ? !level : level;
}

static void pins_init(void) {
    for (int i = 0; i < NSIG; i++) {
        gpio_init(GP_OE(i));
        gpio_set_dir(GP_OE(i), GPIO_OUT);
        output_enable(i, false);
        gpio_init(GP_OUT(i));
        gpio_set_dir(GP_OUT(i), GPIO_OUT);
        gpio_put(GP_OUT(i), 0);
        gpio_init(GP_IN(i));
        gpio_set_dir(GP_IN(i), GPIO_IN);
        gpio_pull_down(GP_IN(i));
    }
}

// gives the pins their roles and (re)starts the link state machines at cfg.bitrate
static void apply_config(void) {
    pio_sm_set_enabled(pio, sm_tx, false);
    pio_sm_set_enabled(pio, sm_rx, false);
    for (int i = 0; i < NSIG; i++) {
        output_enable(i, false);
        gpio_set_function(GP_OUT(i), GPIO_FUNC_SIO);
        gpio_set_function(GP_IN(i), GPIO_FUNC_SIO);
        gpio_set_dir(GP_OUT(i), GPIO_OUT);
        gpio_put(GP_OUT(i), 0);
    }
    float sys = (float)clock_get_hz(clk_sys);
    const uint out = GP_OUT(cfg.out), in = GP_IN(cfg.in);

    pio_gpio_init(pio, out);
    pio_sm_set_consecutive_pindirs(pio, sm_tx, out, 1, true);
    pio_sm_config c = link_tx_program_get_default_config(off_tx);
    sm_config_set_out_pins(&c, out, 1);
    sm_config_set_set_pins(&c, out, 1);
    sm_config_set_out_shift(&c, true, false, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv(&c, sys / (2.0f * cfg.bitrate));
    pio_sm_init(pio, sm_tx, off_tx, &c);
    pio_sm_exec(pio, sm_tx, pio_encode_set(pio_pins, 0));

    pio_gpio_init(pio, in);
    gpio_pull_down(in);
    pio_sm_set_consecutive_pindirs(pio, sm_rx, in, 1, false);
    c = link_rx_program_get_default_config(off_rx);
    sm_config_set_in_pins(&c, in);
    sm_config_set_jmp_pin(&c, in);
    sm_config_set_in_shift(&c, true, false, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, sys / (4.0f * cfg.bitrate));
    pio_sm_init(pio, sm_rx, off_rx, &c);

    ring_head = ring_tail = acks_pending = 0;
    set_reset(false);
    set_analyse(false);
    output_enable(cfg.out, true);
    if (cfg.reset >= 0) output_enable(cfg.reset, true);
    if (cfg.analyse >= 0) output_enable(cfg.analyse, true);
    pio_sm_set_enabled(pio, sm_tx, true);
    pio_sm_set_enabled(pio, sm_rx, true);
}

// ---------------------------------------------------------------- link

static void send_ack(void) { pio_sm_put_blocking(pio, sm_tx, 0); }

static void poll_rx(void) {
    while (!pio_sm_is_rx_fifo_empty(pio, sm_rx)) {
        uint32_t w = pio_sm_get(pio, sm_rx) >> 23;
        if (w == 0x1ff) {
            acks_pending++;
        } else {
            uint32_t next = (ring_head + 1) % sizeof ring;
            if (next != ring_tail) {   // a full ring withholds the acknowledge: the bench waits
                ring[ring_head] = (uint8_t)w;
                ring_head = next;
                send_ack();
            }
        }
    }
}

static bool link_write_byte(uint8_t b, uint32_t timeout_us) {
    acks_pending = 0;
    pio_sm_put_blocking(pio, sm_tx, 1u | ((uint32_t)b << 1));
    absolute_time_t until = make_timeout_time_us(timeout_us);
    while (acks_pending == 0) {
        poll_rx();
        if (time_reached(until)) return false;
    }
    return true;
}

// waits for n bytes; the timeout counts from the last byte
static bool link_read(uint8_t* out, uint32_t n, uint32_t timeout_ms) {
    if (!timeout_ms) timeout_ms = 1;
    absolute_time_t until = make_timeout_time_ms(timeout_ms);
    uint32_t got = 0;
    while (got < n) {
        poll_rx();
        while (got < n && ring_tail != ring_head) {
            out[got++] = ring[ring_tail];
            ring_tail = (ring_tail + 1) % sizeof ring;
            until = make_timeout_time_ms(timeout_ms);
        }
        if (got < n && time_reached(until)) return false;
    }
    return true;
}

static void link_reset(void) {
    apply_config();   // empties the FIFOs and the ring, restarts the state machines
    set_reset(true);
    sleep_ms(10);
    set_reset(false);
    sleep_ms(10);
}

// ---------------------------------------------------------------- probe

// after a reset the bench's processor waits for a boot packet: byte 1 then an address reads one word (peek)
static bool try_peek(void) {
    link_reset();
    const uint8_t peek[5] = {1, 0x00, 0x00, 0x00, 0x80};   // 0x80000000: start of on-chip memory
    for (int i = 0; i < 5; i++)
        if (!link_write_byte(peek[i], 20000)) return false;
    uint8_t w[4];
    return link_read(w, 4, 50);
}

static bool probe(void) {
    const Config saved = cfg;
    const uint32_t rates[2] = {10000000, 20000000};
    const int8_t resets[3] = {4, 3, 2};   // cable pins 9, 8, 5
    for (int r = 0; r < 2; r++) {
        for (int dir = 0; dir < 2; dir++) {
            for (int k = 0; k < 3; k++) {
                for (int low = 1; low >= 0; low--) {
                    cfg.bitrate = rates[r];
                    cfg.out = dir ? 1 : 0;
                    cfg.in = dir ? 0 : 1;
                    cfg.reset = resets[k];
                    cfg.reset_low = low;
                    cfg.analyse = -1;   // the other two pins stay inputs while probing
                    cfg.error = -1;
                    if (!try_peek()) continue;
                    // found: of the two other pins, the one the bench drives is taken as error, the other as analyse
                    int a = -1, e = -1;
                    for (int i = 2; i < NSIG; i++) {
                        if (i == cfg.reset) continue;
                        if (a < 0) a = i;
                        else e = i;
                    }
                    // error: the pin that reads high with its pull-down on (driven by the bench); "no error" is the
                    // level it has now, right after a good reset
                    if (!gpio_get(GP_IN(e)) && gpio_get(GP_IN(a))) {
                        int t = a;
                        a = e;
                        e = t;
                    }
                    cfg.analyse = a;
                    cfg.error = e;
                    cfg.error_low = gpio_get(GP_IN(e));   // high now (no error) -> a low level means an error
                    apply_config();
                    return true;
                }
            }
        }
    }
    cfg = saved;
    apply_config();
    return false;
}

// ---------------------------------------------------------------- USB frames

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

static int pin_of(int8_t i) { return i < 0 ? 0 : cable_pin[i]; }

static int8_t index_of(uint8_t pin) {
    for (int i = 0; i < NSIG; i++)
        if (cable_pin[i] == pin) return (int8_t)i;
    return -1;
}

static void encode_config(uint8_t* p) {
    p[0] = cfg.bitrate & 0xff;
    p[1] = (cfg.bitrate >> 8) & 0xff;
    p[2] = (cfg.bitrate >> 16) & 0xff;
    p[3] = (cfg.bitrate >> 24) & 0xff;
    p[4] = pin_of(cfg.out);
    p[5] = pin_of(cfg.in);
    p[6] = pin_of(cfg.reset);
    p[7] = pin_of(cfg.analyse);
    p[8] = pin_of(cfg.error);
    p[9] = (cfg.reset_low ? 1 : 0) | (cfg.error_low ? 2 : 0);
}

static bool decode_config(const uint8_t* p) {
    Config c;
    c.bitrate = p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
    c.out = index_of(p[4]);
    c.in = index_of(p[5]);
    c.reset = p[6] ? index_of(p[6]) : -1;
    c.analyse = p[7] ? index_of(p[7]) : -1;
    c.error = p[8] ? index_of(p[8]) : -1;
    c.reset_low = p[9] & 1;
    c.error_low = (p[9] & 2) != 0;
    if (c.bitrate < 1000000 || c.bitrate > 20000000 || c.out < 0 || c.in < 0 || c.out == c.in) return false;
    if ((p[6] && c.reset < 0) || (p[7] && c.analyse < 0) || (p[8] && c.error < 0)) return false;
    int8_t outs[3] = {c.out, c.reset, c.analyse};   // no pin may be both an output and the data input
    for (int i = 0; i < 3; i++) {
        if (outs[i] >= 0 && outs[i] == c.in) return false;
        for (int j = i + 1; j < 3; j++)
            if (outs[i] >= 0 && outs[i] == outs[j]) return false;
    }
    cfg = c;
    return true;
}

static uint8_t read_line(uint8_t line) {
    if (line == LINE_STATUS) return error_asserted() ? 0 : 1;
    if (line == LINE_CONTROL) return control_value;
    return 0;
}

static bool set_line(uint8_t line, uint8_t value) {
    switch (line) {
    case LINE_CONTROL:
        control_value = value;
        set_analyse((value & 0x40) != 0);
        return true;
    case LINE_STATUS:
        set_reset(value & 1);
        return true;
    case LINE_ANALYSE:
        set_analyse(value & 1);
        return true;
    default:
        return false;
    }
}

static void cmd_write(uint16_t len) {
    uint8_t status = 0;
    for (uint32_t i = 0; i < len; i++) {
        int c = usb_getc(1000000);
        if (c < 0) {
            reply('w', 2);
            return;
        }
        if (status == 0 && !link_write_byte((uint8_t)c, ACK_TIMEOUT_US)) status = 1;   // read the rest of the frame
    }
    reply('w', status);
}

static void cmd_read(uint32_t n, uint16_t timeout_ms) {
    if (n > READ_MAX) {
        reply('r', 2);
        return;
    }
    if (!link_read(readbuf, n, timeout_ms)) {
        reply('r', 1);
        return;
    }
    reply('r', 0);
    usb_write(readbuf, (int)n);
}

static void led(bool on) {
#ifdef PICO_DEFAULT_LED_PIN
    gpio_put(PICO_DEFAULT_LED_PIN, on);
#else
    (void)on;
#endif
}

int main(void) {
    set_sys_clock_khz(120000, true);   // 10 Mbit/s: 6 and 3 clocks per PIO step, no fractional jitter
    stdio_init_all();
    pins_init();
#ifdef PICO_DEFAULT_LED_PIN
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
#endif
    off_tx = pio_add_program(pio, &link_tx_program);
    off_rx = pio_add_program(pio, &link_rx_program);
    sm_tx = pio_claim_unused_sm(pio, true);
    sm_rx = pio_claim_unused_sm(pio, true);
    apply_config();

    for (;;) {
        poll_rx();
        int c = usb_getc(100);
        if (c < 0) continue;
        uint8_t hdr[2];
        if (!usb_read(hdr, 2)) continue;
        uint16_t len = (uint16_t)(hdr[0] | hdr[1] << 8);
        led(true);
        uint8_t p[16];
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
            int n = snprintf(t, sizeof t, "%s", VERSION);
            uint8_t h[2] = {'v', (uint8_t)n};
            usb_write(h, 2);
            usb_write(t, n);
            break;
        }
        case 'C':
            if (len == 10 && usb_read(p, 10) && decode_config(p)) {
                apply_config();
                reply('c', 0);
            } else {
                reply('c', 2);
            }
            break;
        case 'Q':
        case 'P': {
            uint8_t st = 0;
            if (c == 'P') st = probe() ? 0 : 1;
            uint8_t r[12] = {(uint8_t)(c | 0x20), st};
            encode_config(r + 2);
            usb_write(r, st ? 2 : 12);   // the config only when found
            break;
        }
        default: {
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
