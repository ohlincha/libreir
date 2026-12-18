// Sally link adapter, version 2 (DESIGN.md): a Raspberry Pi Pico 2 between a USB port and Sally's link cable, in
// place of the PC's interface card. LibreIR speaks the bench's own dialogue through it. The adapter sends bytes (each
// one acknowledged by the bench before the next goes), acknowledges and keeps every byte the bench sends, and reads
// the voltages of cable pins 8 and 9. Pico 2 (RP2350) only: the transmitter uses RP2350 PIO features.
//
// Wiring (stage 1, on the line-probe board, BUILD.md): link out GP15 -> 220 ohm -> cable pin 1; link in cable pin 2 ->
// 74LVC245 -> GP3; cable pin 8 -> divider -> 74HC4051 Y7 (S0..S2 = GP18..GP20) -> GP26; pin 9 -> divider -> GP27;
// the dividers' bias -> GP28. Stage 2 (the printed card's design): GP15 -> 74AHCT125 (5 V) -> 220 ohm -> pin 1; its
// enable (1OE) on GP14 with 10 kOhm to 5 V, so the driver is off unless this firmware pulls GP14 low.
//
// Two modes in one firmware, so that nothing is re-flashed or re-wired between recording and controlling:
//  - adapter (LibreIR): the frames below. The driver goes on at the first 'W' or 'L' and off again when the USB port
//    is closed or the sniffer starts.
//  - sniffer (linksniff.py, the link-sniffer firmware's protocol, one byte each): 'v' version line, 's' start
//    (header "LSNF1\n", then 6-byte records), 'x' stop, 'b'/'B' 10/20 Mbit/s. Listens to wire A on GP2 (cable pin
//    1, via the 74LVC245) and wire B on GP3 (pin 2) with the driver off, for recording the PC's own card. While
//    recording, 'o' sends four bytes out of GP15: with the driver off they must not appear (a bench test only).
//    Lower-case letters are the sniffer's, upper-case ones start adapter frames: the two never collide.
//
// USB frames (CDC serial). PC -> adapter: command byte, payload length (2 bytes, little endian), payload.
//   'W' bytes (<= 4096)      send over the link, each acknowledged (200 ms each)     -> 'w' status
//                            (the whole payload arrives first; after a missing acknowledgement the rest is not sent)
//   'R' n (4) timeout ms (2) receive n bytes (n <= 16384; timeout after the last)    -> 'r' status [n bytes]
//   'A'                      bytes waiting                                           -> 'a' status count (4)
//   'G' pin (1)              voltage of cable pin 8 or 9                             -> 'g' status millivolts (2)
//   'X'                      forget the bytes waiting, start the error counts again  -> 'x' status
//   'E'                      error counts since 'X': broken bytes, bytes lost (FIFO or buffer full), stray
//                            acknowledgements, late acknowledgements (4 each)        -> 'e' status counts (16)
//   'L' mode (1)             loopback: 0 off (the cable), 1 the receiver listens to our own output pin, 2 the
//                            cable with pins 1-2 joined (a returning byte stands for the acknowledgement);
//                            other values: error                                     -> 'l' status
//   'K'                      release: one acknowledgement out, as if a bench byte had arrived (for a bench
//                            that waits for an acknowledgement we missed; never sent on its own) -> 'k' status
//                            (1: one was already due for a bench byte, so the two went out as one; nothing
//                            extra is sent then. A bench byte arriving in the few µs between that check and the
//                            transmitter reading 'K' can still give two: 'K' is for manual recovery only)
//   'V'                      name and version                                        -> 'v' length (1) text
//   status: 0 done, 1 timed out (no acknowledgement / not enough bytes: these stay waiting), 2 error
#include <stdio.h>
#include <string.h>

#include "hardware/adc.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "link.pio.h"
#include "sniff.pio.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "tusb.h"

#if !PICO_RP2350
#error "the link adapter needs a Pico 2 (RP2350)"
#endif

#define VERSION "LibreIR link adapter 0.6.12 (Sally, version 2, with link sniffer)"
#define SNIFF_VERSION "Link sniffer 0.4 (LibreIR link adapter 0.6.12)"
#define GP_TX 15
#define GP_OE 14                                // the 74AHCT125's enable (1OE), pulled up to 5 V: low = the driver on
#define GP_RX 3
#define GP_S0 18
#define GP_A 2                                  // sniffer: wire A (cable pin 1), wire B is GP_RX (pin 2)
#define SNIFF_KHZ 160000u                       // the PLL, set once before USB; the sniffer runs at it (its proven clock)
#define SYS_DIV 2u                              // adapter: clk_sys = 160 / 2 = 80 MHz, PIO dividers 1 (RX) and 4 (TX);
                                                // at 160 MHz (dividers 2, 8) the cable lost ~1 bit in 10000 (12-15)
#define BITRATE 10000000u
#define ACK_TIMEOUT_US 200000u
#define BYTE_GAP_US 4u                  // 0.6.11: the next byte of a write ~5 us (4.6-6.6) after the bench's acknowledgement, as
                                        // OPUS's card (12-15: median 5 us, least 1 us; we sent within 1 us)
#define READ_MAX 16384u
#define WRITE_MAX 4096u
#define NRX (256u * 1024u)                      // received bytes: ~6 s of stream

static PIO prx = pio0, ptx = pio1;
static uint sm_rx, sm_tx, off_rx;

// receive: core 1 -> core 0
static uint8_t rxbuf[NRX];                      // also the sniffer's record ring (the modes never overlap)
static volatile uint32_t rx_head, rx_tail;      // core 1 writes head, core 0 writes tail
// counters: written by core 1 only
static volatile uint32_t n_broken, n_lost, n_stray, n_late;
static uint32_t base[4];                        // core 0: the counts at the last 'X'
// a write: core 0 hands over a whole buffer, core 1 sends it and posts the result
static uint8_t txbuf[WRITE_MAX];
static volatile uint32_t tx_len;
static volatile uint32_t tx_req, tx_done;       // sequence numbers: core 0 raises req, core 1 sets done = req
static volatile uint8_t tx_status;
// pausing core 1 (for 'L'): core 0 raises pause, core 1 answers paused
static volatile bool pause_req, paused;
// self-test ('L' 1 or 2): the receiver cannot hear our own acknowledgement (it is deaf while it goes out, 0.6.5), so
// the byte coming back stands for it
static volatile bool loop_mode;

// ---------------------------------------------------------------- core 1: the link
static bool ack_owed;                           // 0.6.10: a bench byte came while ours waited; ours is owed
static uint32_t owed_at;
static uint32_t acked_at;                       // when the bench last acknowledged our byte (0.6.11)

// everything the receiver has (0.6.10, agy: all of it, so that a second acknowledgement already there is not
// taken for the next byte's)
static inline void __not_in_flash_func(take_rx)(bool* waiting) {
    uint32_t stall = 1u << (PIO_FDEBUG_RXSTALL_LSB + sm_rx);
    if (prx->fdebug & stall) {                  // the PIO dropped a packet: its FIFO was full
        prx->fdebug = stall;
        n_lost = n_lost + 1;
    }
    while (!pio_sm_is_rx_fifo_empty(prx, sm_rx)) {
    uint32_t w = pio_sm_get(prx, sm_rx) >> 22;
    if (w == 0x3fe) {                           // our acknowledgement of the byte before is owed (link.pio)
        if (!ack_owed) owed_at = time_us_32();
        ack_owed = true;
    } else if (w == 0x3ff) {                           // an acknowledgement from the bench
        if (*waiting) {
            *waiting = false;
            acked_at = time_us_32();
        }
        else n_stray = n_stray + 1;             // e.g. the one at bench power-on, or one after a timeout
    } else if (w & 0x100) {
        n_broken = n_broken + 1;
    } else {
        if (loop_mode && *waiting) *waiting = false;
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
}

// send the owed acknowledgement (0.6.10); then let it end and its edges die away before anything is taken as the
// bench's, so that it cannot pass for the bench's acknowledgement of our next byte
static void __not_in_flash_func(send_owed)(bool* waiting) {
    prx->irq = 1u << 1;                         // (the transmitter sets IRQ 1 when it is over)
    ptx->irq_force = 1u;                        // IRQ 0 of PIO 1: the transmitter sends it, after a byte under way
    uint32_t t0 = time_us_32();
    while (!(prx->irq & (1u << 1)) && time_us_32() - t0 < 5) tight_loop_contents();
    busy_wait_at_least_cycles(clock_get_hz(clk_sys) / 4000000u);   // 250 ns
    ack_owed = false;
    take_rx(waiting);                           // with nothing waiting, an acknowledgement here counts as stray
}

static void __not_in_flash_func(adapter_core1)(void) {
    bool waiting = false;                       // a byte sent, its acknowledgement not yet seen
    bool listening = false;                     // PIO 0 IRQ 2 set (0.6.9)
    prx->irq = 1u << 2;
    ack_owed = false;
    uint32_t sent_at = 0, seq = 0, pos = 0, len = 0;
    bool busy = false;
    for (;;) {
        if (pause_req && !waiting && !busy && !ack_owed) {   // only between writes
            __dmb();
            paused = true;
            while (pause_req) tight_loop_contents();
            __dmb();
            paused = false;
        }
        take_rx(&waiting);
        if (listening && !waiting) {             // 0.6.9: the receiver may go deaf for our acknowledgements again
            prx->irq = 1u << 2;
            listening = false;
        }
        uint32_t now = time_us_32();
        if (ack_owed && (!waiting || now - owed_at > 20)) {   // the bench acknowledged our byte (or 20 us passed:
            send_owed(&waiting);                // a bench that waits for ours first)
            continue;
        }
        if (!busy && tx_req != tx_done) {        // a new write
            __dmb();
            seq = tx_req;
            len = tx_len;
            pos = 0;
            busy = true;
        }
        if (waiting && now - sent_at > ACK_TIMEOUT_US) {   // give up on this write; a late one counts as stray
            waiting = false;
            prx->irq = 1u << 2;                 // (0.6.10, agy: not left set past the write's end)
            listening = false;
            n_late = n_late + 1;
            tx_status = 1;
            __dmb();
            tx_done = seq;
            busy = false;
        }
        if (busy && !waiting && !ack_owed && (pos == 0 || now - acked_at >= BYTE_GAP_US)) {
            if (pos < len) {
                if (!loop_mode) {               // 0.6.9: keep the receiver listening while we wait (PIO 0 IRQ 2); not
                    prx->irq_force = 1u << 2;   // in a loop test, where it would hear our own acknowledgement
                    listening = true;
                }
                pio_sm_put(ptx, sm_tx, 1u | ((uint32_t)txbuf[pos++] << 1));
                waiting = true;
                sent_at = now;
            } else {
                tx_status = 0;
                __dmb();
                tx_done = seq;
                busy = false;
            }
        }
    }
}

// ---------------------------------------------------------------- USB
static void usb_raw(const void* buf, int n) { stdio_put_string((const char*)buf, n, false, false); }

// Writes all n bytes, as the USB buffer takes them: the room check and the write happen with interrupts off, so the
// stdio background task cannot run in between and a write is never cut short. False: the port went away or stalled 2 s.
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
        if (k) until = make_timeout_time_ms(2000);   // 0.6.12 (agy #5): 2 s without progress, not 2 s in all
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

static bool usb_read(uint8_t* buf, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        int c = getchar_timeout_us(1000000);
        if (c < 0) return false;
        buf[i] = (uint8_t)c;
    }
    return true;
}

static void usb_skip(uint32_t n) {
    for (uint32_t i = 0; i < n; i++)
        if (getchar_timeout_us(100000) < 0) return;
}

static bool reply(char letter, uint8_t status, const void* data, uint32_t n) {
    uint8_t r[2] = {(uint8_t)letter, status};
    if (!usb_write(r, 2)) return false;
    return n == 0 || usb_write(data, n);
}

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

// ---------------------------------------------------------------- the driver (74AHCT125) on and off
// Its enable is pulled up to 5 V: the driver is off while the Pico is off, restarting, in flash mode or sniffing.
// The Pico only pulls the pin low or lets go of it, never drives it high (5 V on the pull-up).
static bool chip_is_on;
static void chip_on(void) { gpio_set_dir(GP_OE, GPIO_OUT); chip_is_on = true; }
static void chip_off(void) { gpio_set_dir(GP_OE, GPIO_IN); chip_is_on = false; }

// ---------------------------------------------------------------- sniffer (the link-sniffer firmware's capture)
#define REC 6
#define NREC 32768u                      // a power of two, so the 32-bit counters wrap cleanly (fits in rxbuf)
#define T_MARK 0x80
#define T_END 0xFF
static uint8_t* const ring = rxbuf;
static volatile uint32_t head, tail;     // records; core 1 writes head, core 0 writes tail
static volatile bool running;            // core 0 -> core 1: capture
static volatile bool parked = true;      // core 1 -> core 0: not touching the PIO or the ring
static volatile bool lost_pending;       // core 1 only: a loss not yet attached to a record
static PIO spio = pio2;
static uint ssm[2], soff;
static uint32_t bitrate = 10000000;
static bool sniff_mode;                  // core 1 runs the sniffer's loop

static void sniff_init_sm(int i, uint pin) {
    pio_sm_config c = sniff_rx_program_get_default_config(soff);
    sm_config_set_in_pins(&c, pin);
    sm_config_set_jmp_pin(&c, pin);
    sm_config_set_in_shift(&c, true, false, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (8.0f * (float)bitrate));
    pio_sm_init(spio, ssm[i], soff, &c);
    spio->fdebug = 1u << (PIO_FDEBUG_RXSTALL_LSB + ssm[i]);
}

static uint32_t last_put;

static inline void __not_in_flash_func(put)(uint32_t t, uint8_t type, uint8_t value) {
    uint32_t h = head;
    uint32_t tl = tail;
    __dmb();
    if (h - tl >= NREC) { lost_pending = true; return; }
    uint8_t* r = &ring[(h % NREC) * REC];
    r[0] = (uint8_t)t; r[1] = (uint8_t)(t >> 8); r[2] = (uint8_t)(t >> 16); r[3] = (uint8_t)(t >> 24);
    r[4] = (uint8_t)(type | (lost_pending ? 0x40 : 0));
    r[5] = value;
    lost_pending = false;
    last_put = t;
    __dmb();
    head = h + 1;
}

static void __not_in_flash_func(sniff_core1)(void) {
    uint32_t loss_in[2] = {0, 0};
    for (;;) {
        if (!running) {
            if (!parked) {
                if (loss_in[0] || loss_in[1]) lost_pending = true;
                loss_in[0] = loss_in[1] = 0;
                __dmb();
                parked = true;
            }
            continue;
        }
        if (parked) { parked = false; last_put = time_us_32(); __dmb(); }
        for (int i = 0; i < 2; i++) {
            uint32_t stall = 1u << (PIO_FDEBUG_RXSTALL_LSB + ssm[i]);
            if (spio->fdebug & stall) {
                spio->fdebug = stall;
                loss_in[i] = pio_sm_get_rx_fifo_level(spio, ssm[i]) + 1;
            }
            if (pio_sm_is_rx_fifo_empty(spio, ssm[i])) continue;
            uint32_t w = pio_sm_get(spio, ssm[i]) >> 22;
            uint32_t t = time_us_32();
            if (loss_in[i] && --loss_in[i] == 0) lost_pending = true;
            bool ack = w == 0x3ff;
            put(t, (uint8_t)(i | (ack ? 2 : 0) | (!ack && (w & 0x100) ? 4 : 0)), ack ? 0 : (uint8_t)w);
        }
        uint32_t now = time_us_32();
        if (now - last_put >= 1000000) put(now, T_MARK, 0);
    }
}

static bool usb_put(const void* buf, uint32_t n) {     // all n bytes or nothing
    uint32_t irq = save_and_disable_interrupts();
    bool ok = tud_cdc_connected() && tud_cdc_write_available() >= n;
    if (ok) usb_raw(buf, (int)n);
    restore_interrupts(irq);
    return ok;
}

static uint32_t usb_room(void) {
    uint32_t irq = save_and_disable_interrupts();
    uint32_t room = tud_cdc_connected() ? tud_cdc_write_available() : 0;
    restore_interrupts(irq);
    return room;
}

static void send_ring(void) {
    uint32_t h = head;
    __dmb();
    while (tail != h) {
        uint32_t room = usb_room() / REC;
        if (room == 0) break;
        uint32_t from = tail % NREC, n = h - tail;
        if (from + n > NREC) n = NREC - from;
        if (n > room) n = room;
        if (!usb_put(&ring[from * REC], n * REC)) break;
        __dmb();
        tail += n;
    }
}

static void send_record(uint32_t t, uint8_t type, uint8_t value) {
    const uint8_t r[REC] = {(uint8_t)t, (uint8_t)(t >> 8), (uint8_t)(t >> 16), (uint8_t)(t >> 24), type, value};
    absolute_time_t until = make_timeout_time_ms(500);
    while (!usb_put(r, REC) && tud_cdc_connected() && !time_reached(until)) stdio_flush();
}

static void adapter_core1(void);
static void rx_config(uint pin);
// clk_sys from the same PLL, only its integer divider changes: glitch-free, and clk_sys never drops below the
// 52.8 MHz that USB needs on the RP2350 (erratum E12), unlike set_sys_clock_khz while USB runs
static void sys_div(uint32_t d) {
    clocks_hw->clk[clk_sys].div = d << CLOCKS_CLK_SYS_DIV_INT_LSB;
    clock_set_reported_hz(clk_sys, SNIFF_KHZ * 1000u / d);
}
static void tx_clock(void) {
    pio_sm_set_clkdiv(ptx, sm_tx, (float)clock_get_hz(clk_sys) / (2.0f * BITRATE));
    pio_sm_clkdiv_restart(ptx, sm_tx);         // a lowered divider takes effect at once
}

// adapter -> sniffer: driver off, the adapter's receiver stopped, core 1 restarted on the sniffer's loop. Only
// between frames (core 0 is here), so no write is under way.
static void to_sniff(void) {
    if (sniff_mode) return;
    chip_off();
    pio_sm_set_enabled(prx, sm_rx, false);
    multicore_reset_core1();
    sys_div(1);
    tx_clock();
    running = false;
    parked = true;
    lost_pending = false;
    head = tail = 0;
    __dmb();
    multicore_launch_core1(sniff_core1);
    sniff_mode = true;
}

// sniffer (stopped) -> adapter
static void to_adapter(void) {
    if (!sniff_mode) return;
    multicore_reset_core1();
    sys_div(SYS_DIV);
    tx_clock();
    pio_sm_clear_fifos(prx, sm_rx);             // nothing left over from before the recording
    rx_head = rx_tail = 0;
    tx_done = tx_req;
    pause_req = false;
    paused = false;
    loop_mode = false;                          // 0.6.7: back on the cable, a returning byte is never an acknowledgement
    rx_config(GP_RX);                           // the receiver ready before its consumer starts
    __dmb();
    multicore_launch_core1(adapter_core1);
    sniff_mode = false;
}

static void start_capture(void) {
    to_sniff();
    head = tail = 0;
    lost_pending = false;
    usb_raw("LSNF1\n", 6);
    stdio_flush();
    sniff_init_sm(0, GP_A);
    sniff_init_sm(1, GP_RX);
    __dmb();
    running = true;
    while (parked) tight_loop_contents();
    pio_set_sm_mask_enabled(spio, (1u << ssm[0]) | (1u << ssm[1]), true);
    gpio_put(PICO_DEFAULT_LED_PIN, 1);
}

static void stop_capture(void) {
    pio_set_sm_mask_enabled(spio, (1u << ssm[0]) | (1u << ssm[1]), false);
    absolute_time_t until = make_timeout_time_ms(20);
    while ((!pio_sm_is_rx_fifo_empty(spio, ssm[0]) || !pio_sm_is_rx_fifo_empty(spio, ssm[1])) &&
           !time_reached(until))
        tight_loop_contents();
    running = false;
    __dmb();
    while (!parked) tight_loop_contents();
    __dmb();
    bool left = !pio_sm_is_rx_fifo_empty(spio, ssm[0]) || !pio_sm_is_rx_fifo_empty(spio, ssm[1]);
    for (int i = 0; i < 2; i++) {
        pio_sm_clear_fifos(spio, ssm[i]);
        pio_sm_restart(spio, ssm[i]);
    }
    until = make_timeout_time_ms(3000);
    while (tail != head && tud_cdc_connected() && !time_reached(until)) {
        send_ring();
        stdio_flush();
    }
    send_record(time_us_32(), T_END, (left || lost_pending || tail != head) ? 1 : 0);
    stdio_flush();
    gpio_put(PICO_DEFAULT_LED_PIN, 0);
}

// ---------------------------------------------------------------- commands
static void cmd_write(uint16_t len) {
    if (len > WRITE_MAX) { usb_skip(len); reply('w', 2, NULL, 0); return; }
    if (!usb_read(txbuf, len)) { reply('w', 2, NULL, 0); return; }   // a cut frame: nothing goes out
    chip_on();                                  // a whole, valid frame: the driver on
    tx_len = len;
    __dmb();
    uint32_t seq = tx_req + 1;
    tx_req = seq;
    while (tx_done != seq)
        if (chip_is_on && !tud_cdc_connected()) chip_off();   // the port closed: nothing more leaves the board
    __dmb();
    reply('w', tx_status, NULL, 0);
}

static uint8_t readbuf[READ_MAX];

static void cmd_read(uint32_t n, uint16_t timeout_ms) {
    if (n > READ_MAX) { reply('r', 2, NULL, 0); return; }
    uint32_t have = UINT32_MAX;
    absolute_time_t until = make_timeout_time_ms(timeout_ms);
    for (;;) {
        uint32_t h = rx_head - rx_tail;
        if (h >= n) break;
        if (h != have) { have = h; until = make_timeout_time_ms(timeout_ms); }   // timeout after the last byte
        else if (time_reached(until)) { reply('r', 1, NULL, 0); return; }
        if (!tud_cdc_connected()) { chip_off(); return; }   // the port closed: driver off, no answer
        tight_loop_contents();
    }
    __dmb();
    uint32_t t = rx_tail;
    for (uint32_t i = 0; i < n; i++) readbuf[i] = rxbuf[(t + i) % NRX];
    if (reply('r', 0, readbuf, n)) {            // the bytes leave the buffer only once they are sent
        __dmb();
        rx_tail = t + n;
    }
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
static void rx_config(uint pin) {
    pio_sm_set_enabled(prx, sm_rx, false);
    pio_sm_config c = link_rx_program_get_default_config(off_rx);
    sm_config_set_in_pins(&c, pin);
    sm_config_set_jmp_pin(&c, pin);
    sm_config_set_in_shift(&c, true, false, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (8.0f * BITRATE));
    sm_config_set_mov_status(&c, STATUS_IRQ_SET, 2);   // mov y, status: IRQ 2 of PIO 0 (0.6.9: a write waits)
    pio_sm_init(prx, sm_rx, off_rx, &c);
    pio_sm_exec(prx, sm_rx, pio_encode_mov_not(pio_x, pio_null));   // X = all ones (0.6.10: was in link.pio)
    pio_interrupt_clear(prx, 2);                // no write waiting
    prx->fdebug = 1u << (PIO_FDEBUG_RXSTALL_LSB + sm_rx);
    pio_interrupt_clear(ptx, 0);                // no acknowledgement left over
    busy_wait_us(3);                            // 0.6.6: one under way (a byte, then an acknowledgement) ends ...
    pio_interrupt_clear(prx, 1);                // ... and its "over" is not left for the restarted receiver: it
    pio_sm_set_enabled(prx, sm_rx, true);       // would let it hear our next acknowledgement (all of them, after)
    pio_sm_exec(prx, sm_rx, pio_encode_wait_pin(false, 0));   // first the line low (stalls until it is)
}

// switch the receiver's input with core 1 paused between writes
static void rx_switch(uint pin) {
    pause_req = true;
    while (!paused) tight_loop_contents();
    rx_config(pin);
    __dmb();
    pause_req = false;
    while (paused) tight_loop_contents();
}

static void link_init(void) {
    // the output first, driven low, strong and fast: the bench's input sees an idle line from now on
    gpio_init(GP_TX);
    gpio_put(GP_TX, 0);
    gpio_set_dir(GP_TX, GPIO_OUT);
    gpio_set_drive_strength(GP_TX, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_slew_rate(GP_TX, GPIO_SLEW_RATE_FAST);
    // the driver's enable (stage 2 / the printed card) stays released: driver off until chip_on()
    gpio_init(GP_OE);
    gpio_disable_pulls(GP_OE);
    gpio_put(GP_OE, 0);
    gpio_set_dir(GP_OE, GPIO_IN);
    gpio_init(GP_RX);
    gpio_set_dir(GP_RX, GPIO_IN);
    gpio_disable_pulls(GP_RX);

    int o_rx = pio_add_program(prx, &link_rx_program);
    int o_tx = pio_add_program(ptx, &link_tx_program);
    int s_rx = pio_claim_unused_sm(prx, false), s_tx = pio_claim_unused_sm(ptx, false);
    if (o_rx < 0 || o_tx < 0 || s_rx < 0 || s_tx < 0) panic("PIO programs do not fit");
    off_rx = (uint)o_rx;
    sm_rx = (uint)s_rx;
    sm_tx = (uint)s_tx;

    pio_sm_config c = link_tx_program_get_default_config((uint)o_tx);
    sm_config_set_out_pins(&c, GP_TX, 1);
    sm_config_set_sideset_pins(&c, GP_TX);
    sm_config_set_out_shift(&c, true, false, 32);
    sm_config_set_mov_status(&c, STATUS_IRQ_SET, 0);   // mov x, status: IRQ 0 of PIO 1 (acknowledge wanted)
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (2.0f * BITRATE));
    pio_sm_set_pins_with_mask(ptx, sm_tx, 0, 1u << GP_TX);
    pio_sm_set_consecutive_pindirs(ptx, sm_tx, GP_TX, 1, true);
    pio_gpio_init(ptx, GP_TX);
    pio_sm_init(ptx, sm_tx, (uint)o_tx, &c);
    pio_interrupt_clear(ptx, 0);
    pio_interrupt_clear(prx, 1);
    pio_sm_set_enabled(ptx, sm_tx, true);
}

int main(void) {
    set_sys_clock_khz(SNIFF_KHZ, true);
    sys_div(SYS_DIV);
    link_init();
    rx_config(GP_RX);                           // the receiver ready before its consumer starts
    multicore_launch_core1(adapter_core1);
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
    gpio_init(GP_A);
    gpio_set_dir(GP_A, GPIO_IN);
    gpio_disable_pulls(GP_A);
    soff = pio_add_program(spio, &sniff_rx_program);
    ssm[0] = pio_claim_unused_sm(spio, true);
    ssm[1] = pio_claim_unused_sm(spio, true);

    uint32_t gone_since = 0;                    // recording: when the port was first seen closed (0: open)
    for (;;) {
        if (running) {                          // recording: only 'x' (stop) and 'o' (driver-off test)
            int c = getchar_timeout_us(0);
            if (c == 'x') {
                stop_capture();
            } else if (c == 'o') {
                for (int i = 0; i < 4; i++) pio_sm_put(ptx, sm_tx, 1u | ((uint32_t)(0xA0 + i) << 1));
            } else if (!tud_cdc_connected()) {  // the recorder went away without 'x': stop after 0.5 s
                if (!gone_since) gone_since = time_us_32() | 1;
                else if (time_us_32() - gone_since > 500000) { stop_capture(); gone_since = 0; }
            } else {
                gone_since = 0;
                send_ring();
            }
            stdio_flush();
            continue;
        }
        int c = getchar_timeout_us(1000);
        if (c < 0) {
            if (chip_is_on && !tud_cdc_connected()) chip_off();   // the port closed: driver off
            continue;
        }
        if (c >= 'a' && c <= 'z') {             // the sniffer's commands: the driver off first
            chip_off();
            if (c == 'v') {
                usb_raw(SNIFF_VERSION "\n", (int)strlen(SNIFF_VERSION) + 1);
            } else if (c == 's') {
                start_capture();
            } else if (c == 'b') {
                bitrate = 10000000;
            }
            stdio_flush();
            continue;
        }
        if (c == 'B') { chip_off(); bitrate = 20000000; continue; }   // the sniffer's 20 Mbit/s (no adapter frame starts with B)
        if (sniff_mode) to_adapter();
        uint8_t hdr[2];
        if (!usb_read(hdr, 2)) continue;
        uint16_t len = (uint16_t)(hdr[0] | hdr[1] << 8);
        uint8_t p[8];
        gpio_put(PICO_DEFAULT_LED_PIN, 1);
        // fixed payload sizes; a frame with another length is skipped whole and answered with status 2
        int want = c == 'R' ? 6 : (c == 'G' || c == 'L') ? 1 : (c == 'A' || c == 'X' || c == 'E' || c == 'K' || c == 'V') ? 0 : -1;
        if (c != 'W' && (want < 0 || len != want)) {
            usb_skip(len);
            reply((char)(c | 0x20), 2, NULL, 0);
        } else if (c != 'W' && !usb_read(p, len)) {
            reply((char)(c | 0x20), 2, NULL, 0);
        } else {
            switch (c) {
            case 'W':
                cmd_write(len);
                break;
            case 'R':
                cmd_read((uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24), (uint16_t)(p[4] | p[5] << 8));
                break;
            case 'A': {
                uint8_t r[4];
                put32(r, rx_head - rx_tail);
                reply('a', 0, r, 4);
                break;
            }
            case 'G': {
                uint16_t mv;
                if (pin_mv(p[0], &mv)) {
                    uint8_t r[2] = {(uint8_t)mv, (uint8_t)(mv >> 8)};
                    reply('g', 0, r, 2);
                } else {
                    reply('g', 2, NULL, 0);
                }
                break;
            }
            case 'X':
                rx_tail = rx_head;
                base[0] = n_broken; base[1] = n_lost; base[2] = n_stray; base[3] = n_late;
                reply('x', 0, NULL, 0);
                break;
            case 'E': {
                uint8_t r[16];
                put32(r, n_broken - base[0]); put32(r + 4, n_lost - base[1]);
                put32(r + 8, n_stray - base[2]); put32(r + 12, n_late - base[3]);
                reply('e', 0, r, 16);
                break;
            }
            case 'L':                           // 0: the cable; 1: own output pin; 2: the cable, pins 1-2 joined
                if (p[0] > 2) {
                    reply('l', 2, NULL, 0);
                    break;
                }
                loop_mode = p[0] != 0;
                rx_switch(p[0] == 1 ? GP_TX : GP_RX);   // the PIO reads a pin's level even while it drives it
                if (p[0] == 1) chip_off();      // 0.6.12 (agy #6): own pin only, nothing on Sally's cable
                else chip_on();                 // a whole, valid frame for the cable: the driver on
                reply('l', 0, NULL, 0);
                break;
            case 'K':
                chip_on();                      // a whole, valid frame for the cable: the driver on
            {
                bool due = ptx->irq & 1u;       // a bench byte's acknowledgement not yet sent: that one serves
                if (!due) pio_sm_put_blocking(ptx, sm_tx, 2u);   // 0.6.6: the transmitter decides (was a forced IRQ: it could
                reply('k', due ? 1 : 0, NULL, 0);      // double an acknowledgement or leave the receiver deaf)
            }
                break;
            case 'V': {
                uint8_t n = (uint8_t)strlen(VERSION);
                uint8_t h[2] = {'v', n};
                if (usb_write(h, 2)) usb_write(VERSION, n);
                break;
            }
            }
        }
        gpio_put(PICO_DEFAULT_LED_PIN, 0);
    }
}
