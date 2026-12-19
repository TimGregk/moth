/* SPDX-License-Identifier: MIT */
#include "composer_internal.h"
#include "ctl_mode.h"
#include "ctl_core.h"
#include "ui/gfx.h"
#include "ui/backend_hal.h"
#include "hal_touch.h"
#include "hal_i2c.h"
#include <string.h>

#define CTL_FLAG_PATH "CTLBOOT.FLG"
#define CTL_EXIT_HOLD_MS 3000u
#define CTL_ENC_BTN_CH 6                 /* mux channel of the encoder push */

static int s_active;
static ctl_state_t s_ctl;
static uint32_t s_enc_down_ms;           /* 0 = not held */
static uint32_t s_last_draw_ms;
static int s_last_cfg = -1;
static int s_flag_cache = -1;
static uint16_t s_touch_mask;            /* knobs currently touched (bit = knob 0..14) */
static uint32_t s_touch_next_ms;
static int s_touch_ok[2];
static uint8_t s_touch_fail[2];
static uint32_t s_touch_retry_ms[2];
static uint32_t s_touch_diag_ms;
static uint16_t s_touch_raw[2];
static uint8_t s_touch_raw_tx;                /* touch chip answered at init (bank 0 = I2C0, bank 1 = I2C2) */
#define CTL_TOUCH_PERIOD_MS 25u

int ctl_mode_active(void) { return s_active; }

/* ------------------------------------------------------------------ LEDs -- */
static void push_leds(void)
{
    hal_leds_brightness(ctl_effective_brightness(&s_ctl));
    hal_leds_clear();
    for (int r = 0; r < CTL_ROWS; r++)
        for (int c = 0; c < CTL_COLS; c++)
            hal_leds_set_pad(r, c, s_ctl.rgb[r][c][0], s_ctl.rgb[r][c][1],
                             s_ctl.rgb[r][c][2]);
    hal_leds_show();
}

static void send_usb(const midi_msg_t *m) { (void)midi_send(MIDI_PORT_USB, m); }

/* ---------------------------------------------------------------- screen -- */
/* Moth's own display list (fonts are already loaded by Moth), monochrome
 * "Big Type" look: ink on paper, highlighted cell = inverted. */
#define TITLE_H 24
#define CELL_W  64
#define CELL_H  72
#define BAR_W   56
#define BAR_H   6

static void draw_params(ui_dl_t *dl, const ui_theme_t *t, const scr_state_t *sc)
{
    for (int k = 0; k < SCR_SLOTS; k++) {
        int x = (k % 5) * CELL_W, y = TITLE_H + (k / 5) * CELL_H;
        int hi = (sc->flags[k] & SCR_FLAG_HILITE) != 0;
        int bip = (sc->flags[k] & SCR_FLAG_BIPOLAR) != 0;
        int bx = x + 4, by = y + CELL_H - BAR_H - 8;
        uint32_t fg = hi ? t->onInk : t->ink;
        uint32_t fgd = hi ? t->onInk : t->grey;
        ui_role_t rfg = hi ? UI_ROLE_ON_INK : UI_ROLE_INK;
        ui_role_t rgr = hi ? UI_ROLE_ON_INK : UI_ROLE_GREY;

        if (hi) gfx_rect(dl, x + 1, y + 1, x + CELL_W - 1, y + CELL_H - 1,
                         t->ink, UI_ROLE_INK);
        else gfx_rect(dl, x, y, x + CELL_W, y, t->faint, UI_ROLE_FAINT);
        gfx_text(dl, x + 4, y + 5, UI_FONT_BT_9, fgd, sc->label[k], rgr);
        gfx_text(dl, x + 4, y + 22, UI_FONT_BT_11, fg, sc->value[k], rfg);
        gfx_rect(dl, bx, by, bx + BAR_W, by + BAR_H, hi ? t->onInk : t->faint,
                 hi ? UI_ROLE_ON_INK : UI_ROLE_FAINT);
        gfx_rect(dl, bx + 1, by + 1, bx + BAR_W - 1, by + BAR_H - 1,
                 hi ? t->ink : t->paper, hi ? UI_ROLE_INK : UI_ROLE_PAPER);
        if (bip) {
            int mid = bx + BAR_W / 2;
            int px = scr_bar_px(sc->level[k], 1, BAR_W - 2);
            if (px > 0) gfx_rect(dl, mid, by + 1, mid + px, by + BAR_H - 1, fg, rfg);
            else if (px < 0) gfx_rect(dl, mid + px, by + 1, mid, by + BAR_H - 1, fg, rfg);
        } else {
            int px = scr_bar_px(sc->level[k], 0, BAR_W - 2);
            if (px > 0) gfx_rect(dl, bx + 1, by + 1, bx + 1 + px, by + BAR_H - 1,
                                 fg, rfg);
        }
    }
}

static void draw_browser(ui_dl_t *dl, const ui_theme_t *t, const scr_state_t *sc)
{
    for (int i = 0; i < SCR_LINES; i++) {
        int y = TITLE_H + i * 20;
        if (sc->line_selected[i]) {
            gfx_rect(dl, 0, y, UI_SCREEN_W, y + 19, t->ink, UI_ROLE_INK);
            gfx_text(dl, 8, y + 3, UI_FONT_BT_13, t->onInk, sc->line[i],
                     UI_ROLE_ON_INK);
        } else {
            gfx_text(dl, 8, y + 3, UI_FONT_BT_13, t->ink, sc->line[i], UI_ROLE_INK);
        }
    }
}

/* CELLS view: bandeau (breadcrumb / big text / right text), a grid of cells
 * coloured with the theme's track colours, and a footer with three texts. */
#define BAND_H   34
#define FOOT_Y   224

static void frame_rect(ui_dl_t *dl, int x0, int y0, int x1, int y1, int w,
                       uint32_t rgb, ui_role_t role)
{
    gfx_rect(dl, x0, y0, x1, y0 + w - 1, rgb, role);
    gfx_rect(dl, x0, y1 - w + 1, x1, y1, rgb, role);
    gfx_rect(dl, x0, y0, x0 + w - 1, y1, rgb, role);
    gfx_rect(dl, x1 - w + 1, y0, x1, y1, rgb, role);
}

static void draw_cells(ui_dl_t *dl, const ui_theme_t *t, const scr_state_t *sc, int usb_ok)
{
    int rows = sc->grid_rows ? sc->grid_rows : 1, cols = sc->grid_cols ? sc->grid_cols : 1;
    int cw = UI_SCREEN_W / cols, chh = (FOOT_Y - BAND_H - 4) / rows;
    if (!sc->rows_hdr && chh > cw && cols > 5) chh = cw;      /* square cells: a step looks like a step */

    gfx_rect(dl, 0, BAND_H - 1, UI_SCREEN_W, BAND_H - 1, t->ink, UI_ROLE_INK);
    gfx_text(dl, 6, 2, UI_FONT_BT_9, t->grey, sc->crumb, UI_ROLE_GREY);
    gfx_text_box(dl, 200, 2, 104, 10, UI_ALIGN_RIGHT, UI_FONT_BT_9, t->grey, CTL_FW_VERSION, UI_ROLE_GREY);
    gfx_text(dl, 6, 13, UI_FONT_BT_13, t->ink, sc->bmain, UI_ROLE_INK);
    gfx_text_box(dl, 150, 13, 150, 16, UI_ALIGN_RIGHT, UI_FONT_BT_11, t->grey,
                 sc->bright, UI_ROLE_GREY);
    if (usb_ok) gfx_rect(dl, 308, 3, 314, 9, t->ink, UI_ROLE_INK);
    else gfx_rect(dl, 308, 3, 314, 9, t->grey, UI_ROLE_GREY);

    if (sc->rows_hdr) {                       /* list layout: header + steps + volume per row */
        int rh = (FOOT_Y - BAND_H - 4) / (rows ? rows : 1);
        if (rh > 24) rh = 24;
        for (int r = 0; r < rows && r < SCR_CELL_ROWS; r++) {
            int y0 = BAND_H + 3 + r * rh, y1 = y0 + rh - 3;
            int col = sc->row_col[r], fl = sc->row_flag[r];
            int mute = (fl & SCR_ROW_MUTE) != 0;
            if (!fl && !sc->row_vol[r] && !sc->row_name[r][0]) continue;     /* no track on this row */
            uint32_t rgb = t->track_colors[col & 15];
            if (fl & SCR_ROW_SEL) frame_rect(dl, 2, y0 - 1, UI_SCREEN_W - 3, y1 + 1, 1, t->ink, UI_ROLE_INK);
            gfx_rect(dl, 6, y0 + 2, 10, y1 - 2, rgb, UI_ROLE_TRACK);
            gfx_text(dl, 15, y0 + 2, UI_FONT_BT_11, mute ? t->grey : t->ink, sc->row_name[r],
                     mute ? UI_ROLE_GREY : UI_ROLE_INK);
            for (int k = 0; k < cols && k < SCR_CELL_COLS; k++) {
                int x0 = 62 + k * 10, x1 = x0 + 7;
                int cf = sc->cell_flag[r][k], on = (cf & SCR_CELL_FILL) != 0;
                if (on) gfx_rect(dl, x0, y0 + 1, x1, y1 - 1, rgb, UI_ROLE_TRACK);
                else gfx_rect(dl, x0, y0 + 1, x1, y1 - 1, t->faint, UI_ROLE_FAINT);
                if ((cf & SCR_CELL_NOW) || sc->now_col[r] == k) frame_rect(dl, x0 - 1, y0, x1 + 1, y1, 1, t->ink, UI_ROLE_INK);
            }
            if (mute) gfx_text(dl, 228, y0 + 2, UI_FONT_BT_11, t->red, "M", UI_ROLE_NOW);
            else if (fl & SCR_ROW_SOLO) gfx_text(dl, 228, y0 + 2, UI_FONT_BT_11, t->ink, "S", UI_ROLE_INK);
            gfx_rect(dl, 244, y0 + 6, 306, y0 + 8, t->faint, UI_ROLE_FAINT);
            if (sc->row_vol[r])
                gfx_rect(dl, 244, y0 + 6, 244 + (62 * sc->row_vol[r]) / 127, y0 + 8,
                         mute ? t->grey : rgb, mute ? UI_ROLE_GREY : UI_ROLE_TRACK);
        }
    } else
    for (int r = 0; r < rows && r < SCR_CELL_ROWS; r++)
        for (int k = 0; k < cols && k < SCR_CELL_COLS; k++) {
            int x0 = k * cw + 1, y0 = BAND_H + 3 + r * chh + 1;
            int x1 = (k + 1) * cw - 1, y1 = BAND_H + 3 + (r + 1) * chh - 1;
            int col = sc->cell_col[r][k], fl = sc->cell_flag[r][k];
            int fill = (fl & SCR_CELL_FILL) != 0;
            uint32_t rgb = col ? t->track_colors[col] : t->faint;
            ui_role_t role = col ? UI_ROLE_TRACK : UI_ROLE_FAINT;
            bool txt = (r < SCR_LBL_ROWS && k < SCR_LBL_COLS);
            if (!col && !(txt && sc->cell_label[r][k][0]) && !fl) {
                gfx_rect(dl, x0 + cw / 2 - 2, y0 + chh / 2 - 1, x0 + cw / 2, y0 + chh / 2 + 1,
                         t->faint, UI_ROLE_FAINT);
                continue;
            }
            if (fill) gfx_rect(dl, x0, y0, x1, y1, rgb, role);
            else gfx_rect(dl, x0, y0, x1, y1, t->faint, UI_ROLE_FAINT);   /* off step: dark block (1 px frames are not drawn) */
            if (cw >= 30 && txt) {
                uint32_t fg = fill ? t->onInk : t->ink;
                ui_role_t rfg = fill ? UI_ROLE_ON_INK : UI_ROLE_INK;
                gfx_text(dl, x0 + 3, y0 + 3, UI_FONT_BT_9, fg, sc->cell_label[r][k], rfg);
                if (sc->cell_sub[r][k][0] && chh >= 24)
                    gfx_text(dl, x0 + 3, y1 - 12, UI_FONT_BT_9,
                             fill ? t->onInk : t->grey, sc->cell_sub[r][k],
                             fill ? UI_ROLE_ON_INK : UI_ROLE_GREY);
            }
            if (fl & SCR_CELL_SEL) frame_rect(dl, x0 - 1, y0 - 1, x1 + 1, y1 + 1, 2, t->ink, UI_ROLE_INK);
            if ((fl & SCR_CELL_NOW) || sc->now_col[r] == k) frame_rect(dl, x0, y0, x1, y1, 2, t->ink, UI_ROLE_INK);
        }
    if (!sc->rows_hdr && cols > 5 && rows <= 4) {   /* free text lines under a short grid */
        int yl = BAND_H + 8 + rows * chh;
        for (int i = 0; i < SCR_LINES && yl + 12 <= FOOT_Y; i++, yl += 13) {
            if (!sc->line[i][0]) continue;
            gfx_text(dl, 6, yl, UI_FONT_BT_11, sc->line_selected[i] ? t->ink : t->grey, sc->line[i],
                     sc->line_selected[i] ? UI_ROLE_INK : UI_ROLE_GREY);
        }
    }
    gfx_text(dl, 6, FOOT_Y + 3, UI_FONT_BT_9, t->grey, sc->foot[0], UI_ROLE_GREY);
    gfx_text_box(dl, 100, FOOT_Y + 3, 120, 12, UI_ALIGN_CENTER, UI_FONT_BT_9, t->grey,
                 sc->foot[1], UI_ROLE_GREY);
    gfx_text_box(dl, 214, FOOT_Y + 3, 100, 12, UI_ALIGN_RIGHT, UI_FONT_BT_9, t->grey,
                 sc->foot[2], UI_ROLE_GREY);
}

/* SCOPE view (S-4 style): waveform = one 1-px column per sample column, bright inside the scan window and
 * dark outside it; the window edges, the scan position and the grains are HAIRLINES (gfx_strip with a
 * sub-pixel width: on the EVE a rect is inflated by the line width, so rects cannot be thin).  Two info
 * lines below.  gfx_rect corners are x1/y1 EXCLUSIVE in the soft renderer. */
#define SCOPE_Y0 30
#define SCOPE_Y1 190
#define HAIR 11                      /* 1/16 px: about one pixel once antialiased */
static void hline_v(ui_dl_t *dl, int x, int y0, int y1, int w, uint32_t rgb, ui_role_t role)
{
    int xy[4] = { x, y0, x, y1 };
    gfx_strip(dl, xy, 2, w, rgb, role);
}
static void draw_scope(ui_dl_t *dl, const ui_theme_t *t, const scr_state_t *sc)
{
    const int mid = (SCOPE_Y0 + SCOPE_Y1) / 2, half = (SCOPE_Y1 - SCOPE_Y0) / 2 - 4;
    const int xa = (int)(((uint32_t)sc->scope_a * (UI_SCREEN_W - 2)) / 16383u);
    const int xb = (int)(((uint32_t)sc->scope_b * (UI_SCREEN_W - 2)) / 16383u);
    const int xp = (int)(((uint32_t)sc->scope_pos * (UI_SCREEN_W - 2)) / 16383u);

    for (int i = 0; i < SCR_SCOPE_COLS; i++) {
        int h = (sc->scope[i] * half + 63) / 127;
        int in = (i >= xa && i <= xb);
        if (h < 1) h = 1;
        gfx_rect(dl, i, mid - h, i + 1, mid + h + 1, in ? t->grey : t->faint,
                 in ? UI_ROLE_GREY : UI_ROLE_FAINT);
    }
    /* window edges: hairline + a short foot top and bottom pointing inwards */
    hline_v(dl, xa, SCOPE_Y0 - 2, SCOPE_Y1 + 2, HAIR, t->ink, UI_ROLE_INK);
    hline_v(dl, xb, SCOPE_Y0 - 2, SCOPE_Y1 + 2, HAIR, t->ink, UI_ROLE_INK);
    {
        int ya[4] = { xa, SCOPE_Y0 - 2, xa + 4, SCOPE_Y0 - 2 }, yb[4] = { xa, SCOPE_Y1 + 2, xa + 4, SCOPE_Y1 + 2 };
        int za[4] = { xb, SCOPE_Y0 - 2, xb - 4, SCOPE_Y0 - 2 }, zb[4] = { xb, SCOPE_Y1 + 2, xb - 4, SCOPE_Y1 + 2 };
        gfx_strip(dl, ya, 2, HAIR, t->ink, UI_ROLE_INK); gfx_strip(dl, yb, 2, HAIR, t->ink, UI_ROLE_INK);
        gfx_strip(dl, za, 2, HAIR, t->ink, UI_ROLE_INK); gfx_strip(dl, zb, 2, HAIR, t->ink, UI_ROLE_INK);
    }
    /* grains alive: thin vertical ticks on the centre line */
    for (int g = 0; g < sc->n_grain; g++) {
        int gx = (sc->grain[g] * (UI_SCREEN_W - 2)) / 127;
        hline_v(dl, gx, mid - 6, mid + 7, 9, t->ink, UI_ROLE_INK);
    }
    /* scan position: one hairline over the whole height (drawn last, on top) */
    if (sc->scope_flags & 1u) hline_v(dl, xp, SCOPE_Y0, SCOPE_Y1, HAIR, t->ink, UI_ROLE_INK);
    /* knob tip (v14): name + value of the knob being touched, bottom-right, the view does not change */
    if (sc->tip[0][0]) {
        gfx_rect(dl, 190, 198, UI_SCREEN_W, UI_SCREEN_H, t->paper, UI_ROLE_PAPER);
        gfx_text_box(dl, 190, 202, UI_SCREEN_W - 196, 14, UI_ALIGN_RIGHT, UI_FONT_BT_11, t->grey, sc->tip[0], UI_ROLE_GREY);
        gfx_text_box(dl, 190, 218, UI_SCREEN_W - 196, 14, UI_ALIGN_RIGHT, UI_FONT_BT_11, t->ink, sc->tip[1], UI_ROLE_INK);
    }
    gfx_text(dl, 6, 204, UI_FONT_BT_11, t->ink, sc->scope_info[0], UI_ROLE_INK);
    gfx_text(dl, 6, 220, UI_FONT_BT_11, t->grey, sc->scope_info[1], UI_ROLE_GREY);
}

/* v16 popup: a centred box over any view (title, up to 6 lines, one highlighted) -- the common
 * visual feedback for choices and value changes made from the host. */
static void draw_popup(ui_dl_t *dl, const ui_theme_t *t, const scr_state_t *sc)
{
    if (!sc->pop_n || !sc->pop_title[0]) return;
    const int n = sc->pop_n, h = 28 + 22 * n, x0 = 40, x1 = 279, y0 = (UI_SCREEN_H - h) / 2, y1 = y0 + h - 1;
    gfx_rect(dl, x0, y0, x1 + 1, y1 + 1, t->paper, UI_ROLE_PAPER);
    frame_rect(dl, x0, y0, x1, y1, 2, t->ink, UI_ROLE_INK);
    gfx_text_box(dl, x0 + 8, y0 + 6, x1 - x0 - 16, 14, UI_ALIGN_LEFT, UI_FONT_BT_11, t->grey, sc->pop_title, UI_ROLE_GREY);
    for (int i = 0; i < n; i++) {
        int ly = y0 + 24 + i * 22, sel = (i == sc->pop_sel);
        if (sel) gfx_rect(dl, x0 + 6, ly, x1 - 5, ly + 19, t->ink, UI_ROLE_INK);
        gfx_text_box(dl, x0 + 12, ly + 3, x1 - x0 - 24, 14, UI_ALIGN_LEFT, UI_FONT_BT_13,
                     sel ? t->onInk : t->grey, sc->pop_line[i], sel ? UI_ROLE_ON_INK : UI_ROLE_GREY);
    }
}

/* v17 generic canvas: draws the host's primitives; roles map to the theme (0 ink, 1 grey, 2 paper, 3 onInk). */
static void draw_canvas(ui_dl_t *dl, const ui_theme_t *t, const scr_state_t *sc)
{
    static const ui_role_t roles[4] = { UI_ROLE_INK, UI_ROLE_GREY, UI_ROLE_PAPER, UI_ROLE_ON_INK };
    static const uint8_t fonts[6] = { UI_FONT_BT_8, UI_FONT_BT_9, UI_FONT_BT_11, UI_FONT_BT_13, UI_FONT_BT_18, UI_FONT_BT_22 };
    for (unsigned i = 0; i < sc->cv_nl; i++) {
        const scr_cv_op_t *o = &sc->cv_live[i];
        uint32_t c = o->col == 0 ? t->ink : o->col == 1 ? t->grey : o->col == 2 ? t->paper : t->onInk;
        if (o->type == SCR_CV_RECT) {
            if (o->w == 0 || o->h == 0) continue;
            if (o->fill) gfx_rect(dl, o->x, o->y, o->x + o->w, o->y + o->h, c, roles[o->col]);
            else frame_rect(dl, o->x, o->y, o->x + o->w - 1, o->y + o->h - 1, 1, c, roles[o->col]);
        } else if (o->w) {
            gfx_text_box(dl, o->x, o->y, o->w, 24, o->align == 1 ? UI_ALIGN_CENTER : o->align == 2 ? UI_ALIGN_RIGHT : UI_ALIGN_LEFT,
                         fonts[o->font], c, o->txt, roles[o->col]);
        } else gfx_text(dl, o->x, o->y, fonts[o->font], c, o->txt, roles[o->col]);
    }
}

static void draw_screen(int usb_ok)
{
    const ui_theme_t *t = ui_theme_bigtype();
    ui_dl_t *dl = &g_ui_dl;
    const scr_state_t *sc = &s_ctl.scr;

    ui_dl_init(dl);
    ui_frame_begin(dl, t);
    if (sc->mode == SCR_MODE_CELLS) {
        draw_cells(dl, t, sc, usb_ok);
        draw_popup(dl, t, sc);
        draw_canvas(dl, t, sc);
        ui_backend_hal_render(dl);
        return;
    }
    if (sc->mode == SCR_MODE_CANVAS) { draw_canvas(dl, t, sc); ui_backend_hal_render(dl); return; }
    gfx_rect(dl, 0, TITLE_H - 1, UI_SCREEN_W, TITLE_H - 1, t->ink, UI_ROLE_INK);
    gfx_text(dl, 6, 4, UI_FONT_BT_13, t->ink,
             sc->title[0] ? sc->title : "USB CONTROLLER", UI_ROLE_INK);
    gfx_text_box(dl, 200, 7, 98, 10, UI_ALIGN_RIGHT, UI_FONT_BT_9, t->grey, CTL_FW_VERSION, UI_ROLE_GREY);
    if (usb_ok) gfx_rect(dl, 304, 8, 312, 16, t->ink, UI_ROLE_INK);
    else gfx_rect(dl, 304, 8, 312, 16, t->grey, UI_ROLE_GREY);
    if (sc->mode == SCR_MODE_BROWSER) draw_browser(dl, t, sc);
    else if (sc->mode == SCR_MODE_SCOPE) draw_scope(dl, t, sc);
    else draw_params(dl, t, sc);
    draw_popup(dl, t, sc);
    draw_canvas(dl, t, sc);
    ui_backend_hal_render(dl);
}

/* ------------------------------------------------------------ enter/leave -- */
void ctl_mode_enter(void)
{
    if (s_active) return;
    /* Silence the instrument: the audio engine keeps running in the
     * background but plays nothing. */
    if (g_playing) {
        (void)seq_cmd_push(CMD_SEQ_STOP, 0, 0, 0, 0.0f);
        g_playing = 0;
    }
    engine_all_notes_off(&g_engine);
    ctl_init(&s_ctl);
    s_ctl.dirty = true;
    s_ctl.scr.dirty = true;
    s_enc_down_ms = 0u;
    s_touch_mask = 0u;
    s_touch_next_ms = 0u;
    s_touch_ok[0] = (hal_touch_init(0) == 0);
    s_touch_ok[1] = (hal_touch_init(2) == 0);
    s_touch_fail[0] = s_touch_fail[1] = 0u;
    s_touch_retry_ms[0] = s_touch_retry_ms[1] = 0u;
    s_touch_diag_ms = 0u;
    s_touch_raw[0] = s_touch_raw[1] = 0u;
    s_touch_raw_tx = 3u;
    s_last_cfg = -1;
    s_last_draw_ms = 0u;
    s_active = 1;
}

void ctl_mode_leave(void)
{
    if (!s_active) return;
    s_active = 0;
    hal_leds_clear();
    hal_leds_show();
    u4_settings_apply_prefs(NULL, ui_settings_screen_brt(), ui_settings_led_brt());
    g_ui_sent_sig = 0u;          /* force a full Moth redraw */
    led_frame_invalidate();
}

/* -------------------------------------------------------------- the loop -- */
void ctl_mode_service(uint32_t now_ms)
{
    midi_msg_t m;
    hal_event ev;

    if (!s_active) return;
    /* Let a Moth screen transfer that is still in flight finish first. */
    if (ui_send_active()) {
        (void)ui_send_step(64);
        return;
    }

    hal_usb_poll();
    (void)hal_keypad_poll();         /* the pad scanner is drained on demand */

    while (hal_input_poll(&ev)) {
        if (ev.type == HAL_EV_PAD) {
            if (ctl_make_pad_msg(ev.id / HAL_LED_PAD_COLS,
                                 ev.id % HAL_LED_PAD_COLS, ev.value != 0, &m))
                send_usb(&m);
        } else if (ev.type == HAL_EV_BUTTON && ev.id >= 8) {
            int ch = ev.id - 8;
            if (ch == CTL_ENC_BTN_CH)
                s_enc_down_ms = ev.value ? (now_ms | 1u) : 0u;
            if (ctl_make_button_msg(ch, ev.value != 0, &m)) send_usb(&m);
        }
    }
    for (int k = 0; k < CTL_KNOBS; k++) {
        int slot = hal_knobs15_slot(k);
        if (slot < 0) continue;
        if (ctl_make_knob_msg(k, hal_knobs15_take_delta(slot), &m)) send_usb(&m);
    }
    /* Knob touch (capacitive): polled every 25 ms, edges -> Note On/Off ch4.
     * A chip that did not answer is re-initialised every second (the keypad
     * driver shortens the I2C timeout, so a single init can fail); a chip that
     * stops answering is re-initialised too.  Diagnostics go out as CC on
     * channel 4: CC0 = status (bit0/bit1 chip ok, bit2/bit3 chip read errors),
     * CC10..12 / CC20..22 = raw 16-bit state of chip 0 / 1 in 7-bit chunks. */
    if ((int32_t)(now_ms - s_touch_next_ms) >= 0) {
        uint16_t mask = 0;
        int changed = 0;
        s_touch_next_ms = now_ms + CTL_TOUCH_PERIOD_MS;
        for (int b = 0; b < 2; b++) {
            uint8_t bus = (uint8_t)(b ? 2 : 0);
            uint16_t st = 0;
            if (!s_touch_ok[b]) {
                if ((int32_t)(now_ms - s_touch_retry_ms[b]) >= 0) {
                    s_touch_retry_ms[b] = now_ms + 1000u;
                    if (hal_touch_init(bus) == 0) { s_touch_ok[b] = 1; s_touch_fail[b] = 0; changed = 1; }
                }
                continue;
            }
            /* The touch status stays latched until the chip's interrupt flag is
             * cleared (main control register 0x00 <- 0): without this a knob
             * that was touched once never reports again. */
            if (s_ctl.touch_mode == 2u) (void)hal_i2c_write_reg(bus, HAL_TOUCH_ADDR, 0x00, 0x00);
            if (hal_touch_read(bus, &st) == 0) {
                if (s_ctl.touch_mode == 1u) (void)hal_i2c_write_reg(bus, HAL_TOUCH_ADDR, 0x00, 0x00);
                s_touch_fail[b] = 0;
                mask |= hal_touch_knob_mask(st, b);
                if (st != s_touch_raw[b]) { s_touch_raw[b] = st; s_touch_raw_tx |= (uint8_t)(1u << b); }
            } else if (++s_touch_fail[b] >= 20) {
                s_touch_ok[b] = 0;
                s_touch_retry_ms[b] = now_ms;
                changed = 1;
            }
        }
        /* v14 debounce: a knob counts as touched after 3 consecutive polls (75 ms) and released after 2
         * (50 ms), so a stray capacitive spike or a brush no longer fires a touch. */
        {
            static uint8_t cnt[CTL_KNOBS];
            uint16_t stable = s_touch_mask;
            for (int k = 0; k < CTL_KNOBS; k++) {
                uint16_t raw = (uint16_t)((mask >> k) & 1u), cur = (uint16_t)((stable >> k) & 1u);
                if (raw == cur) { cnt[k] = 0; continue; }
                if (++cnt[k] >= (raw ? 3u : 2u)) {
                    cnt[k] = 0;
                    stable = (uint16_t)(raw ? (stable | (1u << k)) : (stable & ~(1u << k)));
                }
            }
            mask = stable;
        }
        uint16_t diff = (uint16_t)(mask ^ s_touch_mask);
        for (int k = 0; k < CTL_KNOBS; k++) {
            if (!((diff >> k) & 1u)) continue;
            if (ctl_make_touch_msg(k, ((mask >> k) & 1u) != 0u, &m)) send_usb(&m);
        }
        s_touch_mask = mask;
        if ((int32_t)(now_ms - s_touch_diag_ms) >= 2000) {      /* periodic refresh */
            s_touch_diag_ms = now_ms;
            changed = 1;
            s_touch_raw_tx = 3u;
        }
        if (changed) {
            int status = (s_touch_ok[0] ? 1 : 0) | (s_touch_ok[1] ? 2 : 0) |
                         (s_touch_fail[0] ? 4 : 0) | (s_touch_fail[1] ? 8 : 0);
            if (ctl_make_diag_msg(0, status, &m)) send_usb(&m);
        }
        for (int b = 0; b < 2; b++) {
            if (!((s_touch_raw_tx >> b) & 1u)) continue;
            int base = b ? 20 : 10;
            uint16_t r = s_touch_raw[b];
            if (ctl_make_diag_msg(base, r & 0x7F, &m)) send_usb(&m);
            if (ctl_make_diag_msg(base + 1, (r >> 7) & 0x7F, &m)) send_usb(&m);
            if (ctl_make_diag_msg(base + 2, (r >> 14) & 0x03, &m)) send_usb(&m);
        }
        s_touch_raw_tx = 0u;
    }
    if (ctl_make_encoder_msg(hal_encoder_poll(), &m)) send_usb(&m);

    /* Host -> Play.  SysEx 7D 20 = leave the mode (handled here, not by ctl). */
    while (midi_poll(MIDI_PORT_USB, &m)) {
        if (m.type == MIDI_MSG_SYSEX && m.sysex_len >= 4u &&
            m.sysex[1] == CTL_SYSEX_ID && m.sysex[2] == CTL_SX_EXIT) {
            ctl_mode_leave();
            return;
        }
        (void)ctl_handle_in(&s_ctl, &m);
    }

    if (s_enc_down_ms && (uint32_t)(now_ms - (s_enc_down_ms & ~1u)) >= CTL_EXIT_HOLD_MS) {
        s_enc_down_ms = 0u;
        ctl_mode_leave();
        return;
    }

    if (s_ctl.scr_brt_req) {                      /* backlight asked by the host (SysEx 06) */
        ui_backend_hal_set_brightness((int)s_ctl.scr_brt_req);
        s_ctl.scr_brt_req = 0u;
    }
    if (s_ctl.dirty && !hal_ws2812_busy()) {
        push_leds();
        s_ctl.dirty = false;
    }
    {
        int cfg = hal_usb_configured() ? 1 : 0;
        if (cfg != s_last_cfg) { s_ctl.scr.dirty = true; s_last_cfg = cfg; }
        if (s_ctl.scr.dirty && (uint32_t)(now_ms - s_last_draw_ms) >= 50u) {
            draw_screen(cfg);
            s_ctl.scr.dirty = false;
            s_last_draw_ms = now_ms;
        }
    }
}

/* ------------------------------------------------------- boot flag (SD) -- */
int ctl_mode_boot_get(void)
{
    if (s_flag_cache < 0)
        s_flag_cache = (hal_sd_ready() && fat32_exists(&g_fs, CTL_FLAG_PATH)) ? 1 : 0;
    return s_flag_cache;
}

void ctl_mode_boot_toggle(void)
{
    if (!hal_sd_ready()) return;
    if (ctl_mode_boot_get()) {
        if (fat32_unlink(&g_fs, CTL_FLAG_PATH) == 0) s_flag_cache = 0;
    } else {
        static const char one[] = "1";
        if (fat32_write_file_atomic(&g_fs, CTL_FLAG_PATH, one, 1u) == 0)
            s_flag_cache = 1;
    }
    (void)fat32_sync(&g_fs);
}

void ctl_mode_boot_check(void)
{
    if (ctl_mode_boot_get()) ctl_mode_enter();
}
