/* SPDX-License-Identifier: MIT */
/* ctl_screen.h -- what the Play's screen shows, as driven by the host.
 *
 * Pure C, no hardware: the host sends text and levels over SysEx, this model
 * keeps the latest state, main.c draws it with hal_ui_*.  The firmware keeps
 * no browser logic: the host owns scrolling, filtering and selection, and
 * sends the lines that are visible (encoder turns arrive as relative CC 15).
 *
 * Two views:
 *   PARAMS  : 15 cells (5 columns x 3 rows, cell k = knob k): label, value
 *             text and a level bar.  For effect / mixer values.
 *   BROWSER : a title and up to SCR_LINES lines, one of them highlighted.
 *
 * SysEx  F0 7D <cmd> ... F7  (all data bytes are 7-bit; text is ASCII
 * 0x20..0x7E, longer text is truncated):
 *   10 mode                         mode: 0 PARAMS, 1 BROWSER
 *   11 text...                      title (<= SCR_TEXT chars)
 *   12 line flags text...           line 0..SCR_LINES-1; flags bit0 = selected
 *   13 slot level flags label.. 00 value..
 *                                   slot 0..14, level 0..127; flags bit0 =
 *                                   bipolar bar (from the centre), bit1 =
 *                                   highlighted; label <= 8, value <= 8 chars
 *   14                              clear title, lines and slots
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SCR_TEXT 24
#define SCR_LINES 10
#define SCR_SLOTS 15
#define SCR_LABEL 8
#define SCR_VALUE 8

enum { SCR_MODE_PARAMS = 0, SCR_MODE_BROWSER = 1 };
enum { SCR_FLAG_SELECTED = 1, SCR_FLAG_BIPOLAR = 1, SCR_FLAG_HILITE = 2 };
enum {
    SCR_SX_MODE = 0x10,
    SCR_SX_TITLE = 0x11,
    SCR_SX_LINE = 0x12,
    SCR_SX_SLOT = 0x13,
    SCR_SX_CLEAR = 0x14,
};

typedef struct {
    uint8_t mode;
    char title[SCR_TEXT + 1];
    char line[SCR_LINES][SCR_TEXT + 1];
    uint8_t line_selected[SCR_LINES];
    char label[SCR_SLOTS][SCR_LABEL + 1];
    char value[SCR_SLOTS][SCR_VALUE + 1];
    uint8_t level[SCR_SLOTS];            /* 0..127                         */
    uint8_t flags[SCR_SLOTS];
    bool dirty;                          /* needs a redraw                 */
    uint32_t rx_msgs, rx_bad, truncated;
} scr_state_t;

void scr_init(scr_state_t *s);

/* d points at F0 ... F7 (n bytes, d[1] already checked to be the 7D id) and
 * d[2] is the command.  Returns true if the message was a valid screen
 * command and was applied. */
bool scr_handle_sysex(scr_state_t *s, const uint8_t *d, unsigned n);

/* Host-side helper kept here so the protocol has one definition: bar length in
 * pixels for a cell bar of `width` px.  Unipolar: 0..width.  Bipolar: returns
 * the signed length from the centre (negative = left). */
int scr_bar_px(uint8_t level, bool bipolar, int width);
