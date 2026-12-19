# Moth — Fork (USB controller mode)

This is a fork of **[Moth](https://github.com/cliffordmanasseh/moth)** by
[@cliffordmanasseh](https://github.com/cliffordmanasseh), an open-source
replacement firmware for the **Polyend Play** (Rev 1).

For everything about Moth itself — what it is, hardware compatibility,
installing a release, building and testing, the PC simulator, the layout of
the repository, contributing, the MCP server and the licence — see the
upstream project:

**https://github.com/cliffordmanasseh/moth**

> **Disclaimer:** this is an unofficial community project, not affiliated
> with, endorsed by or supported by Polyend.  "Polyend" and "Play" are
> Polyend's trademarks.  Installing third-party firmware is at your own risk.

This fork is based on upstream Moth v0.5.5 (synced with upstream
`cliffordmanasseh/moth` at `2f3a404`).  The `sdk/` submodule is unchanged
(`ef38fb2`).  The licence is the upstream one (MIT, see [LICENSE](LICENSE)).

## What this fork adds

An optional **USB controller mode**: the Play becomes a USB-MIDI controller
whose screen and pad LEDs are driven by the host, so any software that can
send MIDI (a DAW script, a standalone program, a Web MIDI page, ...) can use
the Play as its hardware surface.  The protocol is plain MIDI plus a small
SysEx set and is not tied to any application.  Nothing in normal Moth
operation changes: the mode is off unless you enter it, and the project,
settings and sequencer state of Moth are left untouched.

*Why it exists:* it was written to use the Play with a self-made drum
machine / mini DAW (not public).  That is the only
reason the SCOPE view (a waveform with a window and grains) and the CELLS
view exist; they are generic and usable for a sampler, a loop editor, a
step grid, and so on.

Protocol reference: [docs/CTL_MODE.md](docs/CTL_MODE.md).  Runnable example
(screen, LEDs, reading pads/knobs): [tools/ctl_demo.py](tools/ctl_demo.py).

### Entering and leaving the mode
- **Enter**: SETTINGS > MIDI page, "CTRL USB" dial (push the encoder), or
  SysEx `F0 7D 21 F7` from the host.
- **Leave**: hold the encoder for 3 s, or SysEx `F0 7D 20 F7`.
- **Start in this mode**: "CTL BOOT" dial on the same page.  It creates or
  removes `CTLBOOT.FLG` at the root of the SD card.

### MIDI controller
- Pads send notes on channels 1 and 2; the 12 buttons send notes 0..11 on
  channel 3; the 15 knobs send relative CC 16..30; the encoder sends CC 15.
- **Knob touch** (capacitive) sends notes on channel 4.  `F0 7D 07 mode F7`
  selects how the touch status is released (0 off, 1 after read, 2 before
  read), and diagnostics go out as CC on channel 4.
- **Touch debounce (v14)**: a knob counts as touched after 3 consecutive
  polls (75 ms) and as released after 2 (50 ms), which removes stray
  triggers.
- The host drives the pad LEDs (notes and SysEx `01`-`05`).

### Host-driven screen (SysEx `F0 7D <cmd> ... F7`)
Four views, selected by `10 <mode>`:
- **PARAMS** (0): title plus 15 knob slots (name, value, bar).
- **BROWSER** (1): a scrolling list.
- **CELLS** (2): a grid of up to 8 x 16 coloured cells with a banner, a
  footer and optional per-row track headers (name, mute/solo, volume).
- **SCOPE** (3), for a granular SCAN display, in the style of the Torso S-4:
  a 320-column waveform (light inside the scan window, dark outside), hairline
  window edges, scan position and grain ticks, and two info lines.
- **Knob tip (v14)**: SysEx `1D name 00 value` draws the name and value of the
  knob being touched at the bottom right of the SCOPE view, without leaving
  the view.
- **Playhead (v15)**: SysEx `1E` carries the playhead column of every CELLS row in a single message, so all tracks move together.
- **Popup (v16)**: SysEx `1F` shows a centred title + up to 6 lines (one highlighted) over any view, for choosers and value feedback.
- **Generic canvas (v17)**: SysEx `30`..`33` let the host compose any screen from rectangles and text, so new widgets (popups, choosers, value feedback) need no new firmware. See `docs/CTL_MODE.md`.
- `06 <pct>` sets the screen backlight (10..100 %, not saved).
- The firmware revision (`CTL_FW_VERSION` in `ctl_mode.h`, currently
  `FW v15`) is shown at the top right of every controller view.

### Changes by file
- New: `apps/composer/core/ctl_mode.[ch]` (mode, touch polling, drawing),
  `ctl_core.[ch]` (MIDI/SysEx protocol), `ctl_screen.[ch]` (screen state and
  SysEx parsing), `tools/ctl_demo.py` (example host).
- Small edits: `apps/composer/core/main.c`, `core/app_input.c`,
  `apps/composer/Makefile`, `pages/ui_settings.h`, `pages/ui_settings_pages.c`,
  `tests/test_settings_pages.c`.
- New: `docs/CTL_MODE.md`; `.gitignore` has an exception so that it is tracked
  despite the `*.md` rule.
- New: `.github/workflows/board-image.yml`.

### Building the firmware
The workflow `.github/workflows/board-image.yml` builds the firmware image
(`.ppf`, artifact `moth_ctl`) on GitHub Actions.  It runs on every push to
`main` and can be started by hand with **Run workflow** on any branch.  Flash
the `.ppf` as described in the upstream README (web flasher, or SD
emergency mode).
