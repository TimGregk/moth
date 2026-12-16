/* SPDX-License-Identifier: MIT */
#include <string.h>
#include "ctl_screen.h"

void scr_init(scr_state_t *s)
{
    memset(s, 0, sizeof *s);
    s->mode = SCR_MODE_PARAMS;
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

bool scr_handle_sysex(scr_state_t *s, const uint8_t *d, unsigned n)
{
    /* d[0]=F0 d[1]=7D d[2]=cmd ... d[n-1]=F7 */
    const uint8_t *body = d + 3;
    const uint8_t *end = d + n - 1;          /* points at F7 */
    unsigned len = (unsigned)(end - body);

    switch (d[2]) {
    case SCR_SX_MODE:
        if (len != 1u || body[0] > 1u) break;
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
