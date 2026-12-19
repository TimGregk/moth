# USB controller mode

This fork adds an optional mode in which the Polyend Play stops being a Moth
instrument and becomes a **USB-MIDI controller whose pad LEDs and screen are
driven by the host** (a DAW script, a standalone program, a web page using
Web MIDI, ...).  Nothing in Moth is touched while the mode is active: the
project, the settings and the sequencer state are left as they were, and Moth
redraws itself when you leave.

The protocol is plain MIDI plus a small SysEx set (manufacturer id `7D`,
non-commercial / educational), so any software that can send MIDI can use it.
`tools/ctl_demo.py` is a self-contained example.

*Origin.* The mode was written for a self-made drum machine / mini DAW (not
public) that wanted the Play as its hardware surface.  The protocol itself
has nothing specific to it.

## Entering and leaving
- **From the Play**: SETTINGS > MIDI page, "CTRL USB" dial (push the encoder).
- **From the host**: SysEx `F0 7D 21 F7` while Moth runs.
- **At power-up**: SETTINGS > MIDI page, "CTL BOOT" dial (push = ON/OFF).  It
  creates or removes `CTLBOOT.FLG` at the root of the SD card.
- **Leave**: hold the encoder for 3 s, or send `F0 7D 20 F7`.

While the mode is active the sequencer is stopped and Moth shows nothing; the
audio engine keeps running but plays nothing.

## Play -> host (MIDI)
| Control | Message |
|---|---|
| Pads, columns 0..15 | Note On/Off, channel 1, note = row*16 + col (velocity fixed at 100: the pads are switches) |
| Pads, columns 16..19 | Note On/Off, channel 2, note = row*4 + (col-16) |
| 12 buttons | Note On/Off, channel 3, note = 0..11 (mux channel; press them to learn which is which) |
| 15 knobs | relative CC 16..30, channel 1, value 64 + delta |
| Encoder | relative CC 15, channel 1, value 64 + delta |
| Knob touch (capacitive) | Note On/Off, channel 4, note = knob 0..14 |
| Touch diagnostics | CC on channel 4 (CC 0 = chip status, CC 10..12 and 20..22 = raw chip state) |

Knob touch is debounced in the firmware (v14): a knob counts as touched after
3 consecutive 25 ms polls and as released after 2, which removes stray
triggers.  `F0 7D 07 mode F7` selects how the capacitive chip's latched status
is released (0 none, 1 clear after read (default), 2 clear before read).

## Host -> Play: pad LEDs
LEDs can be set with notes on the same channels and notes as above (Note On
velocity = colour*8 + level from a 16-colour x 8-level palette, velocity 0 /
Note Off = off, CC 120 or 123 = all off), or with SysEx (`F0 7D <cmd> ... F7`,
all data 7-bit):

| cmd | data | role |
|---|---|---|
| 01 | `row r g b` x 20 | one whole row |
| 02 | `row col r g b` | one pad |
| 03 | `level` | global brightness 0..127 |
| 04 | – | all pads off |
| 05 | `budget` | LED power budget, 1..127 (x4 units, default 48).  The LEDs are USB-powered; a frame that exceeds the budget is dimmed to fit, which prevents brown-outs |
| 06 | `pct` | screen backlight 10..100 % (not saved) |
| 07 | `mode` | touch release mode, see above |
| 20 / 21 | – | leave / enter the mode |

## Host -> Play: screen
The screen is 320 x 240.  The firmware keeps no logic: the host sends text and
levels and chooses the view with `10 <mode>`.  Text is ASCII 0x20..0x7E, longer
text is truncated.  `14` clears everything.

| mode | view |
|---|---|
| 0 | **PARAMS**: title and 15 knob slots (5 x 3) |
| 1 | **BROWSER**: title and up to 10 lines, one highlighted |
| 2 | **CELLS**: banner, grid of coloured cells up to 8 x 16, footer, optional row headers |
| 3 | **SCOPE**: waveform with a window, a position and grains |

| cmd | data | role |
|---|---|---|
| 10 | `mode` | select the view (0..3) |
| 11 | `text` | title (<= 24 chars) |
| 12 | `line flags text` | BROWSER line 0..9; flags bit0 = selected |
| 13 | `slot level flags label 00 value` | PARAMS slot 0..14, level 0..127; flags bit0 = bipolar bar (from the centre), bit1 = highlighted; label and value <= 8 chars |
| 14 | – | clear title, lines, slots, cells, banner, footer |
| 15 | `crumb 00 main 00 right` | CELLS banner: breadcrumb (<= 24), main text (<= 12), right text (<= 12) |
| 16 | `left 00 mid 00 right` | CELLS footer, 12 chars each |
| 17 | `rows cols` | grid size, 1..8 x 1..16 |
| 18 | `row col colour flags label 00 sub` | one cell; colour 0..15 = theme track colour (0 = none); flags bit0 filled, bit1 selected (white frame), bit2 "now" (red frame); label <= 6, sub <= 4 chars |
| 19 | `row colour flags vol name` | row header (row 0..7, colour 0..15, flags bit0 mute / bit1 selected / bit2 solo, vol 0..127, name <= 5).  After the first one the grid becomes a list: track name, step blocks, M/S and a volume bar |
| 1A | `chunk v0..v31` | SCOPE waveform: 10 chunks (0..9) of 32 peaks, 0..127, = 320 columns of 1 px |
| 1B | `a_lo a_hi b_lo b_hi p_lo p_hi flags info1 00 info2` | SCOPE window start/end and position, 14-bit LSB first (full width = 16383); flags bit0 shows the position; two info lines |
| 1C | `g0..gN` (N <= 12) | SCOPE grain positions 0..127 |
| 1D | `name 00 value` | SCOPE "knob tip": name and value drawn bottom-right without leaving the view; empty name hides it (v14) |
| 1E | `col0 .. col7` | CELLS playhead (v15): the "now" column (0..15, 127 = none) of every row in ONE message, drawn on top of the cell flags.  Use it instead of the per-cell "now" flag: moving a playhead then costs one message instead of two per row, so all rows move together |
| 1F | `sel title 00 line0 00 line1 …` | Popup (v16): a centred box over any view. `sel` = highlighted line (127 = none), `title` ≤ 20 chars, up to 6 lines of ≤ 20 chars. An empty title (or `1F 7F` alone) hides it. Resend to update; the host owns the timeout |
| 30 | – | Canvas (v17): begin a new frame (shadow list emptied) |
| 31 | `x(2) y(2) w(2) h(2) col fill` | Canvas rect. Numbers are 14-bit (hi, lo). `col` 0 ink, 1 grey, 2 paper, 3 on-ink. `fill` 0 = 1 px outline |
| 32 | `x(2) y(2) w(2) font col align text` | Canvas text (<= 24 chars). `font` 0..5 (8, 9, 11, 13, 18, 22 px), `align` 0 left / 1 centre / 2 right, `w` 0 = unboxed |
| 33 | – | Canvas commit: the shadow list becomes the visible frame (an empty frame hides it). Drawn as an overlay on top of any view; view mode 4 = canvas only. Up to 96 primitives per frame |

SCOPE is drawn in the style of the Torso S-4: the waveform is light inside the
window and dark outside it, and the window edges, the position and the grains
are hairlines (an EVE rectangle is inflated by the line width, so thin
elements are drawn with sub-pixel strips).  It suits any "waveform with a
region and a cursor" display: a sampler, a granular engine, a loop editor.

## Firmware revision on screen
Every controller view shows the firmware revision (`CTL_FW_VERSION` in
`ctl_mode.h`, currently `FW v15`) in grey at the top right of the header, so
you can tell which build is flashed.  It is bumped with every patch.

## Files
New: `apps/composer/core/ctl_mode.[ch]`, `ctl_core.[ch]`, `ctl_screen.[ch]`,
`tools/ctl_demo.py`.  Edited: `apps/composer/Makefile`, `core/main.c`,
`core/app_input.c`, `pages/ui_settings.h`, `pages/ui_settings_pages.c`,
`tests/test_settings_pages.c`.
