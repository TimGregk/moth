/* SPDX-License-Identifier: MIT */
/* ctl_mode.h -- "USB controller" mode of the composer.
 *
 * In this mode the Play stops being a Moth instrument and becomes a USB-MIDI
 * controller whose pad LEDs and screen are driven by the host (any software):
 * pads / buttons / knobs / encoder -> MIDI, host -> LEDs + screen (SysEx 7D).
 * The protocol is described in ctl_core.h, ctl_screen.h and docs/CTL_MODE.md.
 *
 * Enter : SETTINGS > MIDI > CTRL USB (push), or at power-up when the flag
 *         file CTLBOOT.FLG exists on the SD card (SETTINGS > MIDI > CTL BOOT).
 * Or    : SysEx F0 7D 21 F7 from the host while Moth runs.
 * Leave : long press (3 s) on the encoder, or SysEx F0 7D 20 F7 from the host.
 *         Moth then redraws itself; its state was never touched.
 */
#pragma once
#include <stdint.h>

int  ctl_mode_active(void);
void ctl_mode_enter(void);
void ctl_mode_leave(void);
/* One pass of the controller loop; call instead of the normal main-loop body
 * while ctl_mode_active(). */
void ctl_mode_service(uint32_t now_ms);

/* Power-up flag ("start in controller mode"), stored as CTLBOOT.FLG on the SD. */
int  ctl_mode_boot_get(void);
void ctl_mode_boot_toggle(void);
/* Call once after the SD card is mounted and the boot screen is done. */
void ctl_mode_boot_check(void);

/* Firmware revision shown in the screen header of every controller view.
 * Bump it with every released patch (v11 = SCAN fix, v12 = this header, v13 = S-4 style SCAN, v14 = knob tip + touch debounce, v15 = CELLS playhead message, v16 = popup). */
#define CTL_FW_VERSION "FW v16"

#define CTL_SX_EXIT 0x20     /* F0 7D 20 F7: leave the mode (in the mode)   */
#define CTL_SX_ENTER 0x21    /* F0 7D 21 F7: enter the mode (from Moth)     */
