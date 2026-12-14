// Link sniffer: listens to both wires of a serial link of the transputer kind (two wires, each byte acknowledged)
// and streams every data byte and acknowledgement, with its time, over USB. Listen only: it never drives a pin.
// Runs on a Raspberry Pi Pico (RP2040) or Pico 2 (RP2350); no window limit, unlike a sampling logic analyser.
// The system clock is set to 160 MHz (8 PIO cycles per bit at 10 Mbit/s): a mild overclock (both chips are rated 133/150 MHz).
//
// Inputs (through a 74LVC245 at 3.3 V, as on the logic-analyser board): wire A on GP2, wire B on GP3.
//
// USB (CDC serial), host -> sniffer, one byte each:
//   's'  start: the sniffer answers the header "LSNF1\n", then 6-byte records until 'x'
//   'x'  stop: every record still queued, then an end record (type 0xFF; value 1 if records could not be sent)
//   'b'  10 Mbit/s (default);  'B'  20 Mbit/s     (only while stopped)
//   'v'  name and version, one line               (only while stopped)
//   't'  self-test on/off (only while stopped; BARE PICO ONLY: it drives GP2 and GP3, which the 74LVC245 also drives
//        on the logic-analyser board). Test traffic on both pins with no gaps between packets, read back by the
//        sniffer: a value every 50 us on B (a counter, acknowledged on A), every 2000 values the end-of-scan byte E0
//        on A, then a command C8 "TST" 0D on A, 00 on B, A8 on A and the reply "STA|00|ANS|TST0|" on B in two
//        bursts of eight back-to-back bytes, all acknowledged.
// Record: time (4 bytes, little endian, microseconds since power-up, wraps after 71 min), type (1), value (1).
//   type bit 0: wire (0 = A, 1 = B); bit 1: acknowledge (value 0); bit 2: the byte's stop bit was high (a broken
//   frame); bit 6: records were lost just before this one (FIFO or ring full); 0x80: a time mark, sent after a
//   second with nothing else to send so that the host can follow the 32-bit wrap; 0xFF: the end.
#include <stdio.h>
#include <string.h>

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "sniff.pio.h"
#include "tusb.h"

#define VERSION "Link sniffer 0.3"
#define GP_A 2
#define GP_B 3
#define REC 6
#define NREC 32768                       // 192 KiB: ~0.4 s of the busiest traffic
#define T_MARK 0x80
#define T_END 0xFF
static uint8_t ring[REC * NREC];
static volatile uint32_t head, tail;     // records; core 1 writes head, core 0 writes tail
static volatile bool running;            // core 0 -> core 1: capture
static volatile bool parked = true;      // core 1 -> core 0: not touching the PIO or the ring
static volatile bool lost_pending;       // core 1 only: a loss not yet attached to a record

static PIO pio = pio0;
static uint sm[2], off;
static uint32_t bitrate = 10000000;

static void init_sm(int i, uint pin) {
    pio_sm_config c = sniff_rx_program_get_default_config(off);
    sm_config_set_in_pins(&c, pin);
    sm_config_set_jmp_pin(&c, pin);
    sm_config_set_in_shift(&c, true, false, 32);   // right: the first bit ends up lowest of the ten
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (8.0f * (float)bitrate));
    pio_sm_init(pio, sm[i], off, &c);                // not enabled yet
    pio->fdebug = 1u << (PIO_FDEBUG_RXSTALL_LSB + sm[i]);   // clear an old overflow flag
}

static uint32_t last_put;                 // core 1 only: time of the last record

// core 1 only: one record into the ring
static inline void __not_in_flash_func(put)(uint32_t t, uint8_t type, uint8_t value) {
    uint32_t h = head;
    uint32_t tl = tail;
    __dmb();                                           // acquire: core 0 has read the slots before tail
    if (h - tl >= NREC) { lost_pending = true; return; }
    uint8_t* r = &ring[(h % NREC) * REC];
    r[0] = (uint8_t)t; r[1] = (uint8_t)(t >> 8); r[2] = (uint8_t)(t >> 16); r[3] = (uint8_t)(t >> 24);
    r[4] = (uint8_t)(type | (lost_pending ? 0x40 : 0));
    r[5] = value;
    lost_pending = false;
    last_put = t;
    __dmb();                                           // release: the record is written before head moves
    head = h + 1;
}

// Core 1: takes one packet per wire per pass, so neither wire waits for the other's whole FIFO, and stamps it. All
// records, time marks included, are stamped here, so their times only go forward.
static void __not_in_flash_func(core1_main)(void) {
    uint32_t loss_in[2] = {0, 0};      // per wire: the loss flag goes on the n-th packet from now (0: none)
    for (;;) {
        if (!running) {
            if (!parked) {
                if (loss_in[0] || loss_in[1]) lost_pending = true;   // a loss with no packet after it
                loss_in[0] = loss_in[1] = 0;
                __dmb();
                parked = true;
            }
            continue;
        }
        if (parked) { parked = false; last_put = time_us_32(); __dmb(); }
        for (int i = 0; i < 2; i++) {
            uint32_t stall = 1u << (PIO_FDEBUG_RXSTALL_LSB + sm[i]);
            if (pio->fdebug & stall) {                 // the PIO dropped a packet: its FIFO was full. The packets
                pio->fdebug = stall;                   // still queued came before the gap: flag the one after them
                loss_in[i] = pio_sm_get_rx_fifo_level(pio, sm[i]) + 1;
            }
            if (pio_sm_is_rx_fifo_empty(pio, sm[i])) continue;
            uint32_t w = pio_sm_get(pio, sm[i]) >> 22;
            uint32_t t = time_us_32();
            if (loss_in[i] && --loss_in[i] == 0) lost_pending = true;
            bool ack = w == 0x3ff;
            put(t, (uint8_t)(i | (ack ? 2 : 0) | (!ack && (w & 0x100) ? 4 : 0)), ack ? 0 : (uint8_t)w);
        }
        uint32_t now = time_us_32();
        if (now - last_put >= 1000000) put(now, T_MARK, 0);   // lets the host follow the 32-bit wrap
    }
}

// ---------------------------------------------------------------- self-test generator
static PIO tpio = pio1;
static uint tsm[2], toff;
static bool testing;
static repeating_timer_t ttimer;
static uint32_t tcount, tstep;
static const uint8_t cmd[] = {0xc8, 'T', 'S', 'T', 0x0d};
static const uint8_t reply[] = {'S', 'T', 'A', 0x0d, '0', '0', 0x0d, 'A', 'N', 'S', 0x0d, 'T', 'S', 'T', '0', 0x0d};

static void tx(int wire, int byte) {   // byte < 0: an acknowledge
    pio_sm_put(tpio, tsm[wire], byte < 0 ? 0u : 1u | ((uint32_t)byte << 1));
}

// every 50 us: one step of the pattern
static bool test_tick(repeating_timer_t* t) {
    (void)t;
    if (tstep == 0) {                                  // streaming
        uint16_t v = (uint16_t)tcount++;
        tx(1, v & 0xff); tx(1, v >> 8); tx(0, -1); tx(0, -1);
        if (tcount % 2000 == 0) tstep = 1;
        return true;
    }
    uint32_t k = tstep - 1;
    const uint32_t nc = sizeof cmd;
    if (k == 0) { tx(0, 0xe0); tx(1, -1); }                                   // end of scan
    else if (k < 2) {}                                                       // a pause
    else if (k < 2 + nc) { tx(0, cmd[k - 2]); tx(1, -1); }                  // command, a byte per step
    else if (k == 2 + nc) { tx(1, 0x00); tx(0, -1); }                       // done
    else if (k == 3 + nc) { tx(0, 0xa8); tx(1, -1); }                       // close
    else if (k == 4 + nc || k == 5 + nc) {                                   // reply: two bursts of eight
        for (int j = 0; j < 8; j++) { tx(1, reply[(k - 4 - nc) * 8 + j]); tx(0, -1); }
    }
    tstep = k + 1 < 6 + nc ? tstep + 1 : 0;
    return true;
}

static void test_start(void) {
    const uint pins[2] = {GP_A, GP_B};
    for (int i = 0; i < 2; i++) {
        pio_sm_config c = test_tx_program_get_default_config(toff);
        sm_config_set_out_pins(&c, pins[i], 1);
        sm_config_set_sideset_pins(&c, pins[i]);
        sm_config_set_out_shift(&c, true, true, 9);  // autopull: one 9-bit word per packet
        sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
        sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (2.0f * (float)bitrate));
        pio_gpio_init(tpio, pins[i]);
        pio_sm_set_pins_with_mask(tpio, tsm[i], 0, 1u << pins[i]);
        pio_sm_set_consecutive_pindirs(tpio, tsm[i], pins[i], 1, true);
        pio_sm_init(tpio, tsm[i], toff + test_tx_offset_start, &c);
        pio_sm_set_enabled(tpio, tsm[i], true);
    }
    tcount = 0;
    tstep = 0;
    add_repeating_timer_us(-50, test_tick, NULL, &ttimer);
}

static void test_stop(void) {
    cancel_repeating_timer(&ttimer);
    const uint pins[2] = {GP_A, GP_B};
    for (int i = 0; i < 2; i++) {
        pio_sm_set_enabled(tpio, tsm[i], false);
        pio_sm_set_consecutive_pindirs(tpio, tsm[i], pins[i], 1, false);
        gpio_init(pins[i]);
        gpio_set_dir(pins[i], GPIO_IN);
        gpio_disable_pulls(pins[i]);
    }
}

// ---------------------------------------------------------------- USB
// Records go out whole and only as many as the USB buffer takes at once, so a write never blocks or gets cut short
// and the record stream keeps its alignment.
static void usb_raw(const void* buf, int n) { stdio_put_string((const char*)buf, n, false, false); }

// Writes all n bytes or nothing. With interrupts off the stdio background task (tud_task) cannot run between the
// check and the write, so the room cannot shrink or the port vanish in between and the write is never cut short.
static bool usb_put(const void* buf, uint32_t n) {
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

static uint32_t send_ring(void) {
    uint32_t h = head;
    __dmb();                                           // acquire: the records before head are complete
    uint32_t sent = 0;
    while (tail != h) {
        uint32_t room = usb_room() / REC;
        if (room == 0) break;
        uint32_t from = tail % NREC, n = h - tail;
        if (from + n > NREC) n = NREC - from;
        if (n > room) n = room;
        if (!usb_put(&ring[from * REC], n * REC)) break;
        __dmb();                                       // release: the slots are read before tail moves
        tail += n;
        sent += n;
    }
    return sent;
}

static void send_record(uint32_t t, uint8_t type, uint8_t value) {
    const uint8_t r[REC] = {(uint8_t)t, (uint8_t)(t >> 8), (uint8_t)(t >> 16), (uint8_t)(t >> 24), type, value};
    absolute_time_t until = make_timeout_time_ms(500);
    while (!usb_put(r, REC) && tud_cdc_connected() && !time_reached(until)) stdio_flush();
}

static void start_capture(void) {
    head = tail = 0;
    lost_pending = false;
    usb_raw("LSNF1\n", 6);
    stdio_flush();
    init_sm(0, GP_A);
    init_sm(1, GP_B);
    __dmb();
    running = true;                                    // core 1 drains from now on, before any packet arrives
    while (parked) tight_loop_contents();
    pio_set_sm_mask_enabled(pio, (1u << sm[0]) | (1u << sm[1]), true);
    gpio_put(PICO_DEFAULT_LED_PIN, 1);
}

static void stop_capture(void) {
    pio_set_sm_mask_enabled(pio, (1u << sm[0]) | (1u << sm[1]), false);  // no new packets
    absolute_time_t until = make_timeout_time_ms(20);
    while ((!pio_sm_is_rx_fifo_empty(pio, sm[0]) || !pio_sm_is_rx_fifo_empty(pio, sm[1])) &&
           !time_reached(until))
        tight_loop_contents();                         // core 1 takes what is left in the FIFOs
    running = false;
    __dmb();
    while (!parked) tight_loop_contents();
    __dmb();
    bool left = !pio_sm_is_rx_fifo_empty(pio, sm[0]) || !pio_sm_is_rx_fifo_empty(pio, sm[1]);
    for (int i = 0; i < 2; i++) {
        pio_sm_clear_fifos(pio, sm[i]);
        pio_sm_restart(pio, sm[i]);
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

int main(void) {
    set_sys_clock_khz(160000, true);   // 8 PIO cycles per bit: 10 Mbit/s = clock / 2, 20 Mbit/s = clock / 1
    stdio_init_all();
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
    const uint pins[2] = {GP_A, GP_B};
    for (int i = 0; i < 2; i++) {
        gpio_init(pins[i]);
        gpio_set_dir(pins[i], GPIO_IN);
        gpio_disable_pulls(pins[i]);
    }
    off = pio_add_program(pio, &sniff_rx_program);
    sm[0] = pio_claim_unused_sm(pio, true);
    sm[1] = pio_claim_unused_sm(pio, true);
    toff = pio_add_program(tpio, &test_tx_program);
    tsm[0] = pio_claim_unused_sm(tpio, true);
    tsm[1] = pio_claim_unused_sm(tpio, true);
    multicore_launch_core1(core1_main);

    for (;;) {
        int c = getchar_timeout_us(running ? 0 : 1000);
        if (!running) {
            if (c == 'v') {
                usb_raw(VERSION "\n", (int)strlen(VERSION) + 1);
            } else if (c == 's') {
                start_capture();
            } else if (c == 't') {
                testing = !testing;
                if (testing) test_start(); else test_stop();
                usb_raw(testing ? "test on\n" : "test off\n", testing ? 8 : 9);
            } else if ((c == 'b' || c == 'B') && !testing) {
                bitrate = c == 'b' ? 10000000 : 20000000;
            }
            stdio_flush();
            continue;
        }
        if (c == 'x') {
            stop_capture();
            continue;
        }
        send_ring();
        stdio_flush();
    }
}
