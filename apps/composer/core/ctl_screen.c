/* SPDX-License-Identifier: MIT */
#include <string.h>
#include "ctl_screen.h"

void scr_init(scr_state_t *s)
{
    memset(s, 0, sizeof *s);
    s->mode = SCR_MODE_PARAMS;
    memset(s->now_col, 0xFF, sizeof s->now_col);
    s->pop_sel = 0xFFu;
    s->dirty = true;
}

/* Copy ASCII text [p, end) into dst (capacity cap chars + NUL).  Returns false
 * if a byte is not printable ASCII. */
static bool copy_text(scr_state_t *s, char *dst, unsigned cap,
                      const uint8_t *p, const uint8_t *end)
{
    unsigned n = 0;
    for (const uint8_t *q = p; q < end; q++)
        if (*q < 0x20u || *q > 0x7Eu) return false;
    for (; p < end; p++) {
        if (n >= cap) { s->truncated++; break; }
        dst[n++] = (char)*p;
    }
    dst[n] = '\0';
    return true;
}

/* Split [p, end) at 0x00 bytes into at most n text fields.  Missing fields
 * are empty.  Returns false on a non-printable byte or a field too long
 * (truncated and counted, like copy_text). */
static bool split_text(scr_state_t *s, char out[][SCR_TEXT + 1], const unsigned *cap,
                       unsigned n, const uint8_t *p, const uint8_t *end)
{
    for (unsigned k = 0; k < n; k++) {
        const uint8_t *q = p;
        while (q < end && *q != 0u) q++;
        if (!copy_text(s, out[k], cap[k], p, q)) return false;
        p = (q < end) ? q + 1 : end;
    }
    return true;
}

static void set_if(scr_state_t *s, char *dst, const char *src)
{
    if (strcmp(dst, src) != 0) { memcpy(dst, src, strlen(src) + 1u); s->dirty = true; }
}

bool scr_handle_sysex(scr_state_t *s, const uint8_t *d, unsigned n)
{
    /* d[0]=F0 d[1]=7D d[2]=cmd ... d[n-1]=F7 */
    const uint8_t *body = d + 3;
    const uint8_t *end = d + n - 1;          /* points at F7 */
    unsigned len = (unsigned)(end - body);

    switch (d[2]) {
    case SCR_SX_MODE:
        if (len != 1u || body[0] > 4u) break;
        if (s->mode != body[0]) { s->mode = body[0]; s->dirty = true; }
        s->rx_msgs++;
        return true;

    case SCR_SX_TITLE: {
        char tmp[SCR_TEXT + 1];
        if (!copy_text(s, tmp, SCR_TEXT, body, end)) break;
        if (strcmp(tmp, s->title) != 0) {
            memcpy(s->title, tmp, strlen(tmp) + 1u);
            s->dirty = true;
        }
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_LINE: {
        char tmp[SCR_TEXT + 1];
        unsigned i;
        if (len < 2u || body[0] >= SCR_LINES) break;
        i = body[0];
        if (!copy_text(s, tmp, SCR_TEXT, body + 2, end)) break;
        if (strcmp(tmp, s->line[i]) != 0) {
            memcpy(s->line[i], tmp, strlen(tmp) + 1u);
            s->dirty = true;
        }
        {
            uint8_t sel = (uint8_t)(body[1] & SCR_FLAG_SELECTED);
            if (s->line_selected[i] != sel) {
                s->line_selected[i] = sel;
                s->dirty = true;
            }
        }
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_SLOT: {
        const uint8_t *sep;
        char lab[SCR_TEXT + 1], val[SCR_TEXT + 1];
        unsigned i;
        if (len < 4u || body[0] >= SCR_SLOTS) break;
        i = body[0];
        /* text part: label, 0x00, value */
        for (sep = body + 3; sep < end && *sep != 0u; sep++) { }
        if (sep >= end) break;                   /* no separator */
        if (!copy_text(s, lab, SCR_LABEL, body + 3, sep)) break;
        if (!copy_text(s, val, SCR_VALUE, sep + 1, end)) break;
        if (strcmp(lab, s->label[i]) || strcmp(val, s->value[i]) ||
            s->level[i] != body[1] || s->flags[i] != (body[2] & 3u)) {
            memcpy(s->label[i], lab, strlen(lab) + 1u);
            memcpy(s->value[i], val, strlen(val) + 1u);
            s->level[i] = body[1];
            s->flags[i] = (uint8_t)(body[2] & 3u);
            s->dirty = true;
        }
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_BAND: {
        char f[3][SCR_TEXT + 1];
        static const unsigned cap[3] = { SCR_TEXT, SCR_BAND_TEXT, SCR_BAND_TEXT };
        if (!split_text(s, f, cap, 3, body, end)) break;
        set_if(s, s->crumb, f[0]); set_if(s, s->bmain, f[1]); set_if(s, s->bright, f[2]);
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_FOOT: {
        char f[3][SCR_TEXT + 1];
        static const unsigned cap[3] = { SCR_BAND_TEXT, SCR_BAND_TEXT, SCR_BAND_TEXT };
        if (!split_text(s, f, cap, 3, body, end)) break;
        for (unsigned k = 0; k < 3; k++) set_if(s, s->foot[k], f[k]);
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_GRID:
        if (len != 2u || body[0] < 1u || body[0] > SCR_CELL_ROWS ||
            body[1] < 1u || body[1] > SCR_CELL_COLS) break;
        if (s->grid_rows != body[0] || s->grid_cols != body[1]) {
            s->grid_rows = body[0]; s->grid_cols = body[1]; s->dirty = true;
        }
        s->rx_msgs++;
        return true;

    case SCR_SX_CELL: {
        char f[2][SCR_TEXT + 1];
        static const unsigned cap[2] = { SCR_CELL_LABEL, SCR_CELL_SUB };
        unsigned r, c;
        if (len < 4u || body[0] >= SCR_CELL_ROWS || body[1] >= SCR_CELL_COLS ||
            body[2] > 15u) break;
        r = body[0]; c = body[1];
        if (!split_text(s, f, cap, 2, body + 4, end)) break;
        {
            bool txt = (r < SCR_LBL_ROWS && c < SCR_LBL_COLS);
            if (s->cell_col[r][c] != body[2] || s->cell_flag[r][c] != (body[3] & 7u) ||
                (txt && (strcmp(s->cell_label[r][c], f[0]) || strcmp(s->cell_sub[r][c], f[1])))) {
                s->cell_col[r][c] = body[2];
                s->cell_flag[r][c] = (uint8_t)(body[3] & 7u);
                if (txt) {
                    memcpy(s->cell_label[r][c], f[0], strlen(f[0]) + 1u);
                    memcpy(s->cell_sub[r][c], f[1], strlen(f[1]) + 1u);
                }
                s->dirty = true;
            }
        }
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_ROW: {
        char f[1][SCR_TEXT + 1];
        static const unsigned cap[1] = { 5 };
        unsigned r;
        if (len < 4u || body[0] >= SCR_CELL_ROWS || body[1] > 15u || body[2] > 7u ||
            body[3] > 127u) break;
        r = body[0];
        if (!split_text(s, f, cap, 1, body + 4, end)) break;
        if (!s->rows_hdr || s->row_col[r] != body[1] || s->row_flag[r] != body[2] ||
            s->row_vol[r] != body[3] || strcmp(s->row_name[r], f[0])) {
            s->rows_hdr = true;
            s->row_col[r] = body[1]; s->row_flag[r] = body[2]; s->row_vol[r] = body[3];
            memcpy(s->row_name[r], f[0], strlen(f[0]) + 1u);
            s->dirty = true;
        }
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_SCOPE: {
        unsigned ch, i, changed = 0;
        if (len != 1u + SCR_SCOPE_CHUNK || body[0] >= SCR_SCOPE_COLS / SCR_SCOPE_CHUNK) break;
        ch = body[0];
        for (i = 0; i < SCR_SCOPE_CHUNK; i++)
            if (s->scope[ch * SCR_SCOPE_CHUNK + i] != body[1 + i]) {
                s->scope[ch * SCR_SCOPE_CHUNK + i] = body[1 + i]; changed = 1;
            }
        if (changed) s->dirty = true;
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_SCOPEMETA: {
        char f[2][SCR_TEXT + 1];
        static const unsigned cap[2] = { SCR_TEXT, SCR_TEXT };
        uint16_t a, b, p;
        if (len < 7u) break;
        a = (uint16_t)(body[0] | (body[1] << 7)); b = (uint16_t)(body[2] | (body[3] << 7));
        p = (uint16_t)(body[4] | (body[5] << 7));
        if (!split_text(s, f, cap, 2, body + 7, end)) break;
        if (s->scope_a != a || s->scope_b != b || s->scope_pos != p ||
            s->scope_flags != (body[6] & 1u) || strcmp(s->scope_info[0], f[0]) ||
            strcmp(s->scope_info[1], f[1])) {
            s->scope_a = a; s->scope_b = b; s->scope_pos = p; s->scope_flags = (uint8_t)(body[6] & 1u);
            memcpy(s->scope_info[0], f[0], strlen(f[0]) + 1u);
            memcpy(s->scope_info[1], f[1], strlen(f[1]) + 1u);
            s->dirty = true;
        }
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_GRAINS: {
        unsigned i;
        if (len > SCR_GRAINS) break;
        if (s->n_grain != len) { s->n_grain = (uint8_t)len; s->dirty = true; }
        for (i = 0; i < len; i++)
            if (s->grain[i] != body[i]) { s->grain[i] = body[i]; s->dirty = true; }
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_TIP: {
        char f[2][SCR_TEXT + 1];
        static const unsigned cap[2] = { SCR_TEXT, SCR_TEXT };
        if (!split_text(s, f, cap, 2, body, end)) break;
        if (strcmp(s->tip[0], f[0]) || strcmp(s->tip[1], f[1])) {
            memcpy(s->tip[0], f[0], strlen(f[0]) + 1u);
            memcpy(s->tip[1], f[1], strlen(f[1]) + 1u);
            s->dirty = true;
        }
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_NOW: {
        uint8_t nc[SCR_CELL_ROWS];
        if (len > SCR_CELL_ROWS) break;
        memset(nc, 0xFF, sizeof nc);
        for (unsigned i = 0; i < len; i++) nc[i] = (body[i] < SCR_CELL_COLS) ? body[i] : 0xFFu;
        if (memcmp(nc, s->now_col, sizeof nc) != 0) { memcpy(s->now_col, nc, sizeof nc); s->dirty = true; }
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_CV_BEGIN:
        s->cv_ns = 0u; s->rx_msgs++; return true;

    case SCR_SX_CV_RECT: {
        scr_cv_op_t *o;
        if (len != 10u || s->cv_ns >= SCR_CV_OPS || body[8] > 3u) break;
        o = &s->cv_shadow[s->cv_ns++];
        o->type = SCR_CV_RECT; o->x = (uint16_t)(body[0] << 7 | body[1]); o->y = (uint16_t)(body[2] << 7 | body[3]);
        o->w = (uint16_t)(body[4] << 7 | body[5]); o->h = (uint16_t)(body[6] << 7 | body[7]);
        o->col = body[8]; o->fill = body[9] ? 1u : 0u; s->rx_msgs++; return true;
    }

    case SCR_SX_CV_TEXT: {
        scr_cv_op_t *o;
        unsigned tl;
        if (len < 10u || s->cv_ns >= SCR_CV_OPS || body[6] > 5u || body[7] > 3u || body[8] > 2u) break;
        tl = len - 9u; if (tl > SCR_CV_TEXT) tl = SCR_CV_TEXT;
        o = &s->cv_shadow[s->cv_ns++];
        o->type = SCR_CV_TEXT_OP; o->x = (uint16_t)(body[0] << 7 | body[1]); o->y = (uint16_t)(body[2] << 7 | body[3]);
        o->w = (uint16_t)(body[4] << 7 | body[5]); o->font = body[6]; o->col = body[7]; o->align = body[8];
        memcpy(o->txt, body + 9, tl); o->txt[tl] = 0; s->rx_msgs++; return true;
    }

    case SCR_SX_CV_COMMIT:
        memcpy(s->cv_live, s->cv_shadow, sizeof(scr_cv_op_t) * s->cv_ns); s->cv_nl = s->cv_ns; s->dirty = true; s->rx_msgs++; return true;

    case SCR_SX_POPUP: {                         /* sel title 00 line0 00 line1 ... */
        char f[1 + SCR_POP_LINES][SCR_TEXT + 1];
        static const unsigned cap[1 + SCR_POP_LINES] = { SCR_POP_TEXT, SCR_POP_TEXT, SCR_POP_TEXT, SCR_POP_TEXT,
                                                         SCR_POP_TEXT, SCR_POP_TEXT, SCR_POP_TEXT };
        unsigned nf = 1u;
        if (len < 1u) break;
        for (const uint8_t *q = body + 1; q < end; q++) if (*q == 0u) nf++;
        if (nf > 1u + SCR_POP_LINES) break;
        if (!split_text(s, f, cap, 1u + SCR_POP_LINES, body + 1, end)) break;
        {
            uint8_t n = (len > 1u && f[0][0]) ? (uint8_t)(nf - 1u) : 0u, sel = body[0] < n ? body[0] : 0xFFu;
            if (!f[0][0] || len == 1u) { n = 0u; f[0][0] = 0; }
            if (s->pop_n != n || s->pop_sel != sel || strcmp(s->pop_title, f[0])) s->dirty = true;
            for (unsigned i = 0; i < SCR_POP_LINES; i++)
                if (strcmp(s->pop_line[i], f[1 + i])) { memcpy(s->pop_line[i], f[1 + i], strlen(f[1 + i]) + 1u); s->dirty = true; }
            memcpy(s->pop_title, f[0], strlen(f[0]) + 1u);
            s->pop_n = n; s->pop_sel = sel;
        }
        s->rx_msgs++;
        return true;
    }

    case SCR_SX_CLEAR: {
        scr_state_t fresh;
        if (len != 0u) break;
        scr_init(&fresh);
        fresh.mode = s->mode;
        fresh.rx_msgs = s->rx_msgs + 1u;
        fresh.rx_bad = s->rx_bad;
        fresh.truncated = s->truncated;
        *s = fresh;                              /* dirty = true from init */
        return true;
    }

    default:
        break;
    }
    s->rx_bad++;
    return false;
}

int scr_bar_px(uint8_t level, bool bipolar, int width)
{
    int v = level > 127u ? 127 : level;
    if (!bipolar) return (v * width + 63) / 127;
    /* centre = 64: 0..63 grow left, 64..127 grow right */
    {
        int half = width / 2;
        int px = ((v - 64) * half) / 63;
        return px < -half ? -half : px;
    }
}
