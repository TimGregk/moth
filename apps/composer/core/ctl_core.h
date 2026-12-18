/* SPDX-License-Identifier: MIT */
/* ctl_core.h -- Play as a MIDI controller with host-driven pad LEDs.
 *
 * Pure C, no hardware access: it only needs libplay's midi.h (byte layer),
 * so the same code is unit-tested on a PC and runs on the board.
 *
 * Pad <-> MIDI map (the Play has 8 rows x 20 columns of pads):
 *   columns 0..15  -> channel 1, note = row*16 + col        (0..127, exact fit)
 *   columns 16..19 -> channel 2, note = row*4  + (col-16)   (0..31)
 * Pads are on/off switches (TCA8418 matrix): no velocity is measured, a press
 * is sent with CTL_PAD_VELOCITY.
 *
 * The 12 mux buttons (HAL_EV_BUTTON, id = 8 + channel) send Note On/Off on
 * channel 3, note = mux channel 0..11, velocity CTL_PAD_VELOCITY:
 *   0 screen1  1 right1  2 right2  3 screen2  4 right3  5 right4
 *   6 encoder push  7 screen3  8 screen4  9 screen5  10 right6  11 right5
 * (names as in the SDK's hal_buttons_mux.c; which is which on the panel is for
 * the host to learn by pressing them).
 *
 * Host -> Play (LEDs), on the same channels/notes:
 *   Note On  vel>0 : palette colour  (vel = colour*8 + level, see ctl_palette)
 *   Note On  vel=0 / Note Off : pad off
 *   CC 123 or CC 120 (any channel) : all pads off
 *   SysEx  F0 7D <cmd> ... F7   (7-bit data, v7 -> 8-bit = (v<<1)|(v>>6))
 *     01 row r g b * 20       one whole row (63 bytes between F0 and F7)
 *     02 row col r g b        one pad
 *     03 level                global brightness 0..127
 *     04                      all pads off
 *     05 budget               LED load budget, 1..127, x4 units (see below)
 *     10..14                  screen commands, see ctl_screen.h
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "midi.h"
#include "ctl_screen.h"

#define CTL_ROWS 8
#define CTL_COLS 20
#define CTL_PAD_VELOCITY 100
#define CTL_KNOBS 15
#define CTL_KNOB_CC_BASE 16        /* knob n -> CC 16+n, channel 1        */
#define CTL_ENCODER_CC 15          /* encoder -> CC 15, channel 1         */
#define CTL_BUTTONS 12             /* mux channels: 5 screen keys, 6 function keys, encoder push */
#define CTL_BUTTON_CH 2            /* buttons -> channel 3 (0-based 2), note = mux channel 0..11 */
#define CTL_TOUCH_CH 3             /* knob touch -> channel 4 (0-based 3), Note On/Off, note = knob 0..14 */
#define CTL_SYSEX_ID 0x7D          /* non-commercial / educational ID     */

enum {
    CTL_SX_ROW = 0x01,
    CTL_SX_PAD = 0x02,
    CTL_SX_BRIGHT = 0x03,
    CTL_SX_CLEAR = 0x04,
    CTL_SX_POWER = 0x05,
    CTL_SX_TOUCHMODE = 0x07,    /* F0 7D 07 mode F7 : how the touch status is released (0 none, 1 clear after read, 2 clear before read) */
    CTL_SX_SCRBRT = 0x06,       /* F0 7D 06 pct F7 : screen backlight 10..100 % */
};

/* LED power limiter.  The pad LEDs are USB-powered and a bright frame browns
 * the board out and resets it.  The load of a frame is counted in "channel
 * units": one colour channel of one LED at full brightness = 1 unit, so a
 * full-white frame on 160 pads is 480 units and a full magenta one 320.  The
 * brightness scales it linearly.  When the load exceeds the budget, the whole
 * frame is dimmed to fit.
 *
 * Measured on one setup (old firmware, no limiter, powered from a PC port):
 * a full magenta frame (320 units) reset the board at about 92% brightness,
 * i.e. ~294 units, while a full rainbow (~240 units) at 100% did not.  The
 * limit therefore lies between 240 and 294 units there.  It depends on the
 * USB source, so the budget is tunable at run time with SysEx 05.
 *
 * The budget is sent on 7 bits; one step is CTL_POWER_UNIT channel units. */
#define CTL_POWER_UNIT 4
#define CTL_POWER_DEFAULT 48          /* 48*4 = 192 units, below the 240 that passed */
#define CTL_POWER_MAX 127

typedef struct {
    uint8_t rgb[CTL_ROWS][CTL_COLS][3];   /* what the host asked for        */
    uint8_t brightness;                   /* 0..255                         */
    uint8_t power_budget;                 /* 1..127, see CTL_POWER_DEFAULT  */
    uint8_t touch_mode;                   /* 0..2, default 1 (see CTL_SX_TOUCHMODE) */
    uint8_t scr_brt_req;                  /* 10..100 = backlight change to apply, 0 = none */
    bool dirty;                           /* frame needs to be pushed       */
    uint32_t rx_led_msgs;                 /* accepted LED messages          */
    uint32_t rx_ignored;                  /* messages that were not for us  */
    uint32_t rx_bad_sysex;                /* malformed / unknown SysEx      */
    scr_state_t scr;                      /* screen model, see ctl_screen.h */
} ctl_state_t;

void ctl_init(ctl_state_t *s);

/* Pad <-> note mapping.  Both return false when out of range. */
bool ctl_pad_to_midi(int row, int col, uint8_t *channel, uint8_t *note);
bool ctl_midi_to_pad(uint8_t channel, uint8_t note, int *row, int *col);

/* Palette: 16 colours x 8 levels.  vel 0 and colour 0 are "off". */
void ctl_palette(uint8_t vel, uint8_t *r, uint8_t *g, uint8_t *b);

/* Outgoing messages. */
bool ctl_make_pad_msg(int row, int col, bool down, midi_msg_t *out);
bool ctl_make_knob_msg(int knob, int delta, midi_msg_t *out);   /* CC 64+delta */
bool ctl_make_encoder_msg(int detents, midi_msg_t *out);        /* CC 64+delta */
/* Mux button (HAL channel 0..11, see hal_buttons_mux_name): Note On/Off on
 * channel 3, note = channel.  The buttons have no LED the host can drive. */
bool ctl_make_button_msg(int channel, bool down, midi_msg_t *out);
bool ctl_make_diag_msg(int cc, int val, midi_msg_t *out);                /* CC on ch4 (touch diagnostics), 7-bit value */
bool ctl_make_touch_msg(int knob, bool down, midi_msg_t *out);      /* Note On/Off ch4, note = knob */

/* Brightness to give the LED driver: the requested brightness, lowered when
 * the frame would exceed the power budget.  Never 0 for a non-black frame. */
uint8_t ctl_effective_brightness(const ctl_state_t *s);

/* Incoming message from the host.  Returns true when the LED frame changed. */
bool ctl_handle_in(ctl_state_t *s, const midi_msg_t *m);
