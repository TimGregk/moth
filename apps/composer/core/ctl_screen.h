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
 * Fourth view (v10), SCOPE (10 mode with 3): 1A chunk v0..v31 = waveform peaks
 * (10 chunks of 32 = 320 columns), 1B = window / position / two info lines,
 * 1C = grain positions.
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
 *   14                              clear title, lines, slots and cells
 *
 * Third view (v2), CELLS: a bandeau, a grid of coloured cells and a footer.
 *   10 mode with 2                  CELLS
 *   15 crumb 00 main 00 right       bandeau: small breadcrumb (<= 24), big
 *                                   text (<= 12), right text (<= 12)
 *   16 left 00 mid 00 right         footer texts (<= 12 each); empty = none
 *   17 rows cols                    grid size, rows 1..8, cols 1..16 (cells
 *                                   are spread over the area under the bandeau)
 *   18 row col colour flags label 00 sub
 *                                   one cell; colour 0..15 = theme track
 *                                   colour (0 = no colour); flags bit0 filled,
 *                                   bit1 selected (white frame), bit2 "now"
 *                                   (red frame); label <= 6, sub <= 4 chars
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SCR_TEXT 24
#define SCR_LINES 10
#define SCR_SLOTS 15
#define SCR_LABEL 8
#define SCR_VALUE 8

enum { SCR_MODE_PARAMS = 0, SCR_MODE_BROWSER = 1, SCR_MODE_CELLS = 2, SCR_MODE_SCOPE = 3, SCR_MODE_CANVAS = 4 };

/* v17 generic canvas: the host composes any screen from a few primitives (rect, text), no new firmware per widget. */
#define SCR_CV_OPS 96
#define SCR_CV_TEXT 24
enum { SCR_CV_RECT = 1, SCR_CV_TEXT_OP = 2 };
typedef struct { uint8_t type, col, fill, font, align; uint16_t x, y, w, h; char txt[SCR_CV_TEXT + 1]; } scr_cv_op_t;
#define SCR_SCOPE_COLS 320                /* waveform columns (1 px each = the full 320 px width) */
#define SCR_SCOPE_CHUNK 32                /* values per SCOPE data message                          */
#define SCR_GRAINS 12
#define SCR_POP_LINES 6
#define SCR_POP_TEXT 20
#define SCR_BAND_TEXT 12
#define SCR_CELL_ROWS 8
#define SCR_CELL_COLS 16
#define SCR_CELL_LABEL 6
#define SCR_ROW_MUTE 1
#define SCR_ROW_SEL  2
#define SCR_ROW_SOLO 4
#define SCR_LBL_ROWS 5
#define SCR_LBL_COLS 5
#define SCR_CELL_SUB 4
enum { SCR_CELL_FILL = 1, SCR_CELL_SEL = 2, SCR_CELL_NOW = 4 };
enum { SCR_FLAG_SELECTED = 1, SCR_FLAG_BIPOLAR = 1, SCR_FLAG_HILITE = 2 };
enum {
    SCR_SX_MODE = 0x10,
    SCR_SX_TITLE = 0x11,
    SCR_SX_LINE = 0x12,
    SCR_SX_SLOT = 0x13,
    SCR_SX_CLEAR = 0x14,
    SCR_SX_BAND = 0x15,
    SCR_SX_FOOT = 0x16,
    SCR_SX_GRID = 0x17,
    SCR_SX_CELL = 0x18,
    SCR_SX_ROW  = 0x19,   /* row header: row colour flags vol name\0 */
    SCR_SX_SCOPE = 0x1A,  /* waveform data: chunk(0..9) then 32 values 0..127 (peak per column) */
    SCR_SX_SCOPEMETA = 0x1B, /* window a(2) b(2) pos(2) flags (14-bit LSB first), then info1 00 info2 */
    SCR_SX_TIP = 0x1D,    /* v14: knob tip drawn bottom-right on the SCOPE view: name 00 value (empty name = hidden) */
    SCR_SX_NOW = 0x1E,    /* v15: playhead of every CELLS row in ONE message: col0..col7 (0..15, 127 = none) */
    SCR_SX_POPUP = 0x1F,  /* v16: popup over ANY view: sel title 00 line0 00 line1 ... (<= 6 lines, sel 0..5 or 127 = none); no title = hidden */
    SCR_SX_CV_BEGIN = 0x30,  /* v17 canvas: start a new frame (shadow list emptied) */
    SCR_SX_CV_RECT = 0x31,   /* x(2) y(2) w(2) h(2) col fill  -- col 0 ink,1 grey,2 paper,3 onInk; fill 0 = 1px outline */
    SCR_SX_CV_TEXT = 0x32,   /* x(2) y(2) w(2) font(0..5) col align(0 L,1 C,2 R) text  -- w 0 = no box */
    SCR_SX_CV_COMMIT = 0x33, /* shown frame := shadow list (empty frame = hidden). Overlay on any view; mode 4 = canvas only */
    SCR_SX_GRAINS = 0x1C, /* up to 12 grain positions 0..127 (127 = none is not used: just send fewer) */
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
    bool rows_hdr;                       /* row headers present (list layout) */
    uint8_t row_col[SCR_CELL_ROWS], row_flag[SCR_CELL_ROWS], row_vol[SCR_CELL_ROWS];
    char row_name[SCR_CELL_ROWS][6];
    char crumb[SCR_TEXT + 1], bmain[SCR_BAND_TEXT + 1], bright[SCR_BAND_TEXT + 1];
    char foot[3][SCR_BAND_TEXT + 1];
    uint8_t grid_rows, grid_cols;
    uint8_t cell_col[SCR_CELL_ROWS][SCR_CELL_COLS];
    uint8_t cell_flag[SCR_CELL_ROWS][SCR_CELL_COLS];
    /* Texts only exist for the top-left SCR_LBL_ROWS x SCR_LBL_COLS cells (the
     * mode matrix): wider cells are too small for text and this saves 1.2 KB. */
    char cell_label[SCR_LBL_ROWS][SCR_LBL_COLS][SCR_CELL_LABEL + 1];
    char cell_sub[SCR_LBL_ROWS][SCR_LBL_COLS][SCR_CELL_SUB + 1];
    /* Fourth view (v10), SCOPE: waveform of the granular source with the scan
     * window, the scan position and the grains alive (title = line above). */
    uint8_t scope[SCR_SCOPE_COLS];
    uint16_t scope_a, scope_b, scope_pos; /* 0..16383 of the full width      */
    uint8_t scope_flags;                 /* bit0 = show the position marker  */
    char scope_info[2][SCR_TEXT + 1];
    uint8_t grain[SCR_GRAINS], n_grain;
    char pop_title[SCR_POP_TEXT + 1];    /* v16: popup */
    char pop_line[SCR_POP_LINES][SCR_POP_TEXT + 1];
    uint8_t pop_n, pop_sel;
    scr_cv_op_t cv_shadow[SCR_CV_OPS], cv_live[SCR_CV_OPS];   /* v17 canvas */
    uint8_t cv_ns, cv_nl;
    uint8_t now_col[SCR_CELL_ROWS];      /* v15: playhead column per row, 0xFF = none */
    char tip[2][SCR_TEXT + 1];           /* v14: name / value of the knob being touched (SCOPE view) */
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
