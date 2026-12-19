/* SPDX-License-Identifier: MIT */
#include <string.h>
#include "ctl_core.h"

static uint8_t expand7(uint8_t v)
{
    v &= 0x7Fu;
    return (uint8_t)((v << 1) | (v >> 6));      /* 0 -> 0, 127 -> 255 */
}

void ctl_init(ctl_state_t *s)
{
    memset(s, 0, sizeof *s);
    s->brightness = 255;
    s->power_budget = CTL_POWER_DEFAULT;
    s->touch_mode = 1u;
    s->dirty = true;
    scr_init(&s->scr);
}

bool ctl_pad_to_midi(int row, int col, uint8_t *channel, uint8_t *note)
{
    if (row < 0 || row >= CTL_ROWS || col < 0 || col >= CTL_COLS) return false;
    if (col < 16) {
        *channel = 0;
        *note = (uint8_t)(row * 16 + col);
    } else {
        *channel = 1;
        *note = (uint8_t)(row * 4 + (col - 16));
    }
    return true;
}

bool ctl_midi_to_pad(uint8_t channel, uint8_t note, int *row, int *col)
{
    if (channel == 0) {
        if (note > 127u) return false;
        *row = note / 16;
        *col = note % 16;
        return true;
    }
    if (channel == 1) {
        if (note >= CTL_ROWS * 4) return false;
        *row = note / 4;
        *col = 16 + note % 4;
        return true;
    }
    return false;
}

/* 16 colours; index 0 is off.  Levels 0..7 give brightness (level+1)/8. */
static const uint8_t k_colours[16][3] = {
    {   0,   0,   0 },   /* 0  off     */
    { 255, 255, 255 },   /* 1  white   */
    { 255,   0,   0 },   /* 2  red     */
    { 255,  96,   0 },   /* 3  orange  */
    { 255, 200,   0 },   /* 4  yellow  */
    { 128, 255,   0 },   /* 5  lime    */
    {   0, 255,   0 },   /* 6  green   */
    {   0, 255, 128 },   /* 7  mint    */
    {   0, 255, 255 },   /* 8  cyan    */
    {   0, 128, 255 },   /* 9  sky     */
    {   0,   0, 255 },   /* 10 blue    */
    { 100,   0, 255 },   /* 11 violet  */
    { 200,   0, 255 },   /* 12 purple  */
    { 255,   0, 200 },   /* 13 magenta */
    { 255,   0,  90 },   /* 14 pink    */
    { 120, 120, 120 },   /* 15 grey    */
};

void ctl_palette(uint8_t vel, uint8_t *r, uint8_t *g, uint8_t *b)
{
    unsigned colour = (vel >> 3) & 15u;
    unsigned level = (vel & 7u) + 1u;               /* 1..8 */
    *r = (uint8_t)((k_colours[colour][0] * level) / 8u);
    *g = (uint8_t)((k_colours[colour][1] * level) / 8u);
    *b = (uint8_t)((k_colours[colour][2] * level) / 8u);
}

bool ctl_make_pad_msg(int row, int col, bool down, midi_msg_t *out)
{
    uint8_t ch, note;
    if (!ctl_pad_to_midi(row, col, &ch, &note)) return false;
    memset(out, 0, sizeof *out);
    out->type = down ? MIDI_MSG_NOTE_ON : MIDI_MSG_NOTE_OFF;
    out->channel = ch;
    out->data1 = note;
    out->data2 = down ? CTL_PAD_VELOCITY : 0;
    return true;
}

bool ctl_make_button_msg(int channel, bool down, midi_msg_t *out)
{
    if (channel < 0 || channel >= CTL_BUTTONS) return false;
    memset(out, 0, sizeof *out);
    out->type = down ? MIDI_MSG_NOTE_ON : MIDI_MSG_NOTE_OFF;
    out->channel = CTL_BUTTON_CH;
    out->data1 = (uint8_t)channel;
    out->data2 = down ? CTL_PAD_VELOCITY : 0;
    return true;
}

bool ctl_make_diag_msg(int cc, int val, midi_msg_t *out)
{
    if (cc < 0 || cc > 127) return false;
    memset(out, 0, sizeof *out);
    out->type = MIDI_MSG_CC;
    out->channel = CTL_TOUCH_CH;
    out->data1 = (uint8_t)cc;
    out->data2 = (uint8_t)(val < 0 ? 0 : (val > 127 ? 127 : val));
    return true;
}

bool ctl_make_touch_msg(int knob, bool down, midi_msg_t *out)
{
    if (knob < 0 || knob >= CTL_KNOBS) return false;
    memset(out, 0, sizeof *out);
    out->type = down ? MIDI_MSG_NOTE_ON : MIDI_MSG_NOTE_OFF;
    out->channel = CTL_TOUCH_CH;
    out->data1 = (uint8_t)knob;
    out->data2 = down ? CTL_PAD_VELOCITY : 0;
    return true;
}

static bool make_relative_cc(int cc, int delta, midi_msg_t *out)
{
    if (delta == 0) return false;
    if (delta > 63) delta = 63;
    if (delta < -64) delta = -64;
    memset(out, 0, sizeof *out);
    out->type = MIDI_MSG_CC;
    out->channel = 0;
    out->data1 = (uint8_t)cc;
    out->data2 = (uint8_t)(64 + delta);             /* binary offset */
    return true;
}

bool ctl_make_knob_msg(int knob, int delta, midi_msg_t *out)
{
    if (knob < 0 || knob >= CTL_KNOBS) return false;
    return make_relative_cc(CTL_KNOB_CC_BASE + knob, delta, out);
}

bool ctl_make_encoder_msg(int detents, midi_msg_t *out)
{
    return make_relative_cc(CTL_ENCODER_CC, detents, out);
}

static void set_rgb(ctl_state_t *s, int row, int col,
                    uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t *p = s->rgb[row][col];
    if (p[0] != r || p[1] != g || p[2] != b) {
        p[0] = r; p[1] = g; p[2] = b;
        s->dirty = true;
    }
}

static void clear_all(ctl_state_t *s)
{
    for (int r = 0; r < CTL_ROWS; r++)
        for (int c = 0; c < CTL_COLS; c++) set_rgb(s, r, c, 0, 0, 0);
}

static bool handle_sysex(ctl_state_t *s, const midi_msg_t *m)
{
    const uint8_t *d = m->sysex;
    unsigned n = m->sysex_len;

    if (m->overflow || !d || n < 4u || d[0] != 0xF0u || d[n - 1u] != 0xF7u ||
        d[1] != CTL_SYSEX_ID) {
        s->rx_bad_sysex++;
        return false;
    }
    for (unsigned i = 2; i + 1u < n; i++)
        if (d[i] & 0x80u) { s->rx_bad_sysex++; return false; }

    if (d[2] >= SCR_SX_MODE && (d[2] <= SCR_SX_POPUP || (d[2] >= SCR_SX_CV_BEGIN && d[2] <= SCR_SX_CV_COMMIT))) {
        if (!scr_handle_sysex(&s->scr, d, n)) s->rx_bad_sysex++;
        return false;                       /* LED frame untouched */
    }

    switch (d[2]) {
    case CTL_SX_ROW: {                              /* F0 7D 01 row (r g b)*20 F7 */
        if (n != 4u + 1u + 60u) break;
        unsigned row = d[3];
        if (row >= CTL_ROWS) break;
        for (int c = 0; c < CTL_COLS; c++) {
            const uint8_t *p = &d[4 + c * 3];
            set_rgb(s, (int)row, c, expand7(p[0]), expand7(p[1]), expand7(p[2]));
        }
        s->rx_led_msgs++;
        return s->dirty;
    }
    case CTL_SX_PAD:                                /* F0 7D 02 row col r g b F7 */
        if (n != 9u) break;
        if (d[3] >= CTL_ROWS || d[4] >= CTL_COLS) break;
        set_rgb(s, d[3], d[4], expand7(d[5]), expand7(d[6]), expand7(d[7]));
        s->rx_led_msgs++;
        return s->dirty;
    case CTL_SX_BRIGHT:                             /* F0 7D 03 level F7 */
        if (n != 5u) break;
        {
            uint8_t b = expand7(d[3]);
            if (b != s->brightness) { s->brightness = b; s->dirty = true; }
        }
        s->rx_led_msgs++;
        return s->dirty;
    case CTL_SX_POWER:                              /* F0 7D 05 budget F7 */
        if (n != 5u) break;
        {
            uint8_t b = d[3] < 1u ? 1u : d[3];
            if (b != s->power_budget) { s->power_budget = b; s->dirty = true; }
        }
        s->rx_led_msgs++;
        return s->dirty;
    case CTL_SX_SCRBRT:                             /* F0 7D 06 pct F7 */
        if (n != 5u) break;
        s->scr_brt_req = (uint8_t)(d[3] < 10u ? 10u : (d[3] > 100u ? 100u : d[3]));
        s->rx_led_msgs++;
        return false;                               /* LED frame untouched */
    case CTL_SX_TOUCHMODE:                          /* F0 7D 07 mode F7 */
        if (n != 5u) break;
        s->touch_mode = d[3] > 2u ? 2u : d[3];
        s->rx_led_msgs++;
        return false;
    case CTL_SX_CLEAR:                              /* F0 7D 04 F7 */
        if (n != 4u) break;
        clear_all(s);
        s->rx_led_msgs++;
        return s->dirty;
    default:
        break;
    }
    s->rx_bad_sysex++;
    return false;
}

uint8_t ctl_effective_brightness(const ctl_state_t *s)
{
    uint64_t load = 0;                              /* sum of r+g+b, 0..122400 */
    for (int r = 0; r < CTL_ROWS; r++)
        for (int c = 0; c < CTL_COLS; c++)
            load += (uint64_t)s->rgb[r][c][0] + s->rgb[r][c][1] + s->rgb[r][c][2];
    if (load == 0u) return s->brightness;
    {
        /* load in channel units * 255:  load * brightness / 255 */
        uint64_t need = load * s->brightness / 255u;
        uint64_t budget = (uint64_t)s->power_budget * CTL_POWER_UNIT * 255u;
        uint64_t b;
        if (need <= budget) return s->brightness;
        b = (uint64_t)s->brightness * budget / need;
        return (uint8_t)(b < 1u ? 1u : b);
    }
}

bool ctl_handle_in(ctl_state_t *s, const midi_msg_t *m)
{
    bool was_dirty = s->dirty;
    int row, col;
    uint8_t r, g, b;

    s->dirty = false;
    switch (m->type) {
    case MIDI_MSG_NOTE_ON:
    case MIDI_MSG_NOTE_OFF:
        if (!ctl_midi_to_pad(m->channel, m->data1, &row, &col)) {
            s->rx_ignored++;
            break;
        }
        if (m->type == MIDI_MSG_NOTE_OFF || m->data2 == 0) {
            set_rgb(s, row, col, 0, 0, 0);
        } else {
            ctl_palette(m->data2, &r, &g, &b);
            set_rgb(s, row, col, r, g, b);
        }
        s->rx_led_msgs++;
        break;
    case MIDI_MSG_CC:
        if (m->data1 == 120 || m->data1 == 123) {
            clear_all(s);
            s->rx_led_msgs++;
        } else {
            s->rx_ignored++;
        }
        break;
    case MIDI_MSG_SYSEX:
        (void)handle_sysex(s, m);
        break;
    default:
        s->rx_ignored++;
        break;
    }
    {
        bool changed = s->dirty;
        s->dirty = changed || was_dirty;
        return changed;
    }
}
