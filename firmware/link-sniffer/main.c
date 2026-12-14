// Link sniffer: listens to both wires of a serial link of the transputer kind (two wires, each byte acknowledged)
// and streams every data byte and acknowledgement, with its time, over USB. Listen only: it never drives a pin.
// Runs on a Raspberry Pi Pico (RP2040) or Pico 2 (RP2350); no window limit, unlike a sampling logic analyser.
//
// Inputs (through a 74LVC245 at 3.3 V, as on the logic-analyser board): wire A on GP2, wire B on GP3.
//
// USB (CDC serial), host -> sniffer, one byte each:
//   's'  start: the sniffer answers the header "LSNF1\n", then 6-byte records until 'x'
//   'x'  stop: a last record of type 0xFF (value 0), then nothing
//   'b'  10 Mbit/s (default);  'B'  20 Mbit/s     (only while stopped)
//   'v'  name and version, one line
//   't'  self-test on/off (only while stopped; BARE PICO ONLY: it drives GP2 and GP3, which the 74LVC245 also drives
//        on the logic-analyser board). Sally-like traffic on both pins, read back by the sniffer: a value every 50 us
//        on B (a counter, acknowledged on A), every 2000 values the end-of-scan byte E0 on A, then a command
//        C8 "TST" 0D on A, 00 on B, A8 on A and the reply "STA|00|ANS|TST0|" on B, all acknowledged.
// Record: time (4 bytes, little endian, microseconds since power-up, wraps after 71 min), type (1), value (1).
//   type bit 0: wire (0 = A, 1 = B); bit 1: acknowledge (value 0); bit 6: records were lost just before this one.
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

#define VERSION "Link sniffer 0.1"
#define GP_A 2
#define GP_B 3
#define REC 6
#define NREC 32768                       // 192 KiB: ~0.4 s of the busiest traffic
static uint8_t ring[REC * NREC];
static volatile uint32_t head, tail;     // records; core 1 writes head, core 0 writes tail
static volatile bool running;
static volatile bool lost;

static PIO pio = pio0;
static uint sm[2], off;
static uint32_t bitrate = 10000000;

static void start_sm(int i, uint pin) {
    pio_sm_config c = sniff_rx_program_get_default_config(off);
    sm_config_set_in_pins(&c, pin);
    sm_config_set_jmp_pin(&c, pin);
    sm_config_set_in_shift(&c, true, false, 32);   // right: the first bit ends up lowest of the nine
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (8.0f * (float)bitrate));
    pio_sm_init(pio, sm[i], off, &c);
    pio_sm_set_enabled(pio, sm[i], true);
}

static void stop_sms(void) {
    for (int i = 0; i < 2; i++) {
        pio_sm_set_enabled(pio, sm[i], false);
        pio_sm_clear_fifos(pio, sm[i]);
        pio_sm_restart(pio, sm[i]);
    }
}

// Core 1: empties both FIFOs into the ring as fast as it can and stamps each packet.
static void __not_in_flash_func(core1_main)(void) {
    for (;;) {
        if (!running) { tight_loop_contents(); continue; }
        for (int i = 0; i < 2; i++) {
            while (!pio_sm_is_rx_fifo_empty(pio, sm[i])) {
                uint32_t w = pio_sm_get(pio, sm[i]) >> 23;
                uint32_t t = time_us_32();
                uint32_t h = head;
                if (h - tail >= NREC) { lost = true; continue; }
                uint8_t* r = &ring[(h % NREC) * REC];
                r[0] = (uint8_t)t; r[1] = (uint8_t)(t >> 8); r[2] = (uint8_t)(t >> 16); r[3] = (uint8_t)(t >> 24);
                bool ack = w == 0x1ff;
                r[4] = (uint8_t)(i | (ack ? 2 : 0) | (lost ? 0x40 : 0));
                r[5] = ack ? 0 : (uint8_t)w;
                lost = false;
                __dmb();
                head = h + 1;
            }
        }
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
    } else {
        uint32_t k = tstep - 1;
        if (k == 0) { tx(0, 0xe0); tx(1, -1); }                                   // end of scan
        else if (k < 2) {}                                                       // a pause
        else if (k < 2 + sizeof cmd) { tx(0, cmd[k - 2]); tx(1, -1); }          // command
        else if (k == 2 + sizeof cmd) { tx(1, 0x00); tx(0, -1); }               // done
        else if (k == 3 + sizeof cmd) { tx(0, 0xa8); tx(1, -1); }               // close
        else if (k < 4 + sizeof cmd + sizeof reply) { tx(1, reply[k - 4 - sizeof cmd]); tx(0, -1); }
        tstep = k + 1 < 6 + sizeof cmd + sizeof reply ? tstep + 1 : 0;
    }
    return true;
}

static void test_start(void) {
    const uint pins[2] = {GP_A, GP_B};
    for (int i = 0; i < 2; i++) {
        pio_sm_config c = test_tx_program_get_default_config(toff);
        sm_config_set_out_pins(&c, pins[i], 1);
        sm_config_set_set_pins(&c, pins[i], 1);
        sm_config_set_out_shift(&c, true, false, 32);
        sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
        sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (2.0f * (float)bitrate));
        pio_gpio_init(tpio, pins[i]);
        pio_sm_set_pins_with_mask(tpio, tsm[i], 0, 1u << pins[i]);
        pio_sm_set_consecutive_pindirs(tpio, tsm[i], pins[i], 1, true);
        pio_sm_init(tpio, tsm[i], toff, &c);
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

static void usb_write(const void* buf, int n) { stdio_put_string((const char*)buf, n, false, false); }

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
        if (c == 'v') {
            usb_write(VERSION "\n", (int)strlen(VERSION) + 1);
        } else if (c == 's' && !running) {
            head = tail = 0;
            lost = false;
            start_sm(0, GP_A);
            start_sm(1, GP_B);
            usb_write("LSNF1\n", 6);
            running = true;
            gpio_put(PICO_DEFAULT_LED_PIN, 1);
        } else if (c == 'x' && running) {
            running = false;
            stop_sms();
            sleep_us(10);   // let core 1 finish its record
        } else if (c == 't' && !running) {
            testing = !testing;
            if (testing) test_start(); else test_stop();
            usb_write(testing ? "test on\n" : "test off\n", testing ? 8 : 9);
        } else if ((c == 'b' || c == 'B') && !running && !testing) {
            bitrate = c == 'b' ? 10000000 : 20000000;
        }
        // send what core 1 has stored, in pieces that do not wrap
        uint32_t h = head;
        __dmb();
        while (tail != h) {
            uint32_t from = tail % NREC, n = h - tail;
            if (from + n > NREC) n = NREC - from;
            if (n > 512) n = 512;
            usb_write(&ring[from * REC], (int)(n * REC));
            tail += n;
        }
        if (c == 'x') {
            const uint8_t end[REC] = {0, 0, 0, 0, 0xff, 0};
            usb_write(end, REC);
            gpio_put(PICO_DEFAULT_LED_PIN, 0);
        }
        stdio_flush();
    }
}
