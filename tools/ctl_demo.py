#!/usr/bin/env python3
"""Demo for the Moth USB controller mode (see docs/CTL_MODE.md).

Shows how a host drives the Play's screen and pad LEDs with MIDI SysEx, and
how it reads pads, buttons, knobs and knob touch.  The encoders below are
dependency-free; sending and receiving needs `pip install mido python-rtmidi`.

  ctl_demo.py --dump              print the SysEx messages as hex (no MIDI needed)
  ctl_demo.py --list              list MIDI ports
  ctl_demo.py --port "Play"       send the demo and print what the Play sends
"""
import argparse, math, sys, time

ID = 0x7D


def asc(t, n):
    return [c if 0x20 <= c <= 0x7E else 0x20 for c in t.encode("ascii", "replace")[:n]]


def sx(cmd, *data):
    return [0xF0, ID, cmd, *[d & 0x7F for d in data], 0xF7]


# ---- screen ----------------------------------------------------------------
def view(mode):          return sx(0x10, mode)                      # 0 PARAMS 1 BROWSER 2 CELLS 3 SCOPE
def title(t):            return sx(0x11, *asc(t, 24))
def clear():             return sx(0x14)
def slot(i, level, label, value, bipolar=False, hi=False):
    return sx(0x13, i, level, (1 if bipolar else 0) | (2 if hi else 0), *asc(label, 8), 0, *asc(value, 8))
def banner(crumb, main, right): return sx(0x15, *asc(crumb, 24), 0, *asc(main, 12), 0, *asc(right, 12))
def footer(l, m, r):     return sx(0x16, *asc(l, 12), 0, *asc(m, 12), 0, *asc(r, 12))
def grid(rows, cols):    return sx(0x17, rows, cols)
def cell(r, c, colour, flags, label, sub=""): return sx(0x18, r, c, colour, flags, *asc(label, 6), 0, *asc(sub, 4))
def scope_wave(peaks):   # 320 values 0..127
    return [sx(0x1A, k, *peaks[k * 32:(k + 1) * 32]) for k in range(10)]
def scope_meta(a, b, pos, info1, info2, show_pos=True):   # a, b, pos in 0..1
    f = lambda x: (int(x * 16383) & 127, int(x * 16383) >> 7)
    return sx(0x1B, *f(a), *f(b), *f(pos), 1 if show_pos else 0, *asc(info1, 24), 0, *asc(info2, 24))
def scope_grains(pos):   return sx(0x1C, *[int(p * 127) for p in pos[:12]])
def scope_tip(name, value): return sx(0x1D, *asc(name, 24), 0, *asc(value, 24))
def backlight(pct):      return sx(0x06, pct)
# ---- pad LEDs --------------------------------------------------------------
def pad(row, col, r, g, b): return sx(0x02, row, col, r >> 1, g >> 1, b >> 1)   # 7-bit colour
def brightness(level):   return sx(0x03, level)


def demo():
    out = [clear(), view(2), banner("DEMO > CELLS", "HELLO", "120 BPM"), footer("PLAY", "TRACK 1", "UNDO"), grid(4, 8)]
    for r in range(4):
        for c in range(8):
            out.append(cell(r, c, 1 + (r * 8 + c) % 15, 1 if (r + c) % 3 == 0 else 0, "S%d" % (r * 8 + c + 1)))
    out += [pad(r, c, 255 if (r + c) % 2 else 0, 60, 120) for r in range(8) for c in range(20)]
    yield out
    peaks = [int(127 * abs(math.sin(i / 20.0)) * (1 - i / 400.0)) for i in range(320)]
    yield [view(3), title("SCOPE DEMO"), *scope_wave(peaks), scope_meta(0.2, 0.8, 0.4, "WIN 20-80%", "POS 40%"),
           scope_grains([0.3, 0.45, 0.6]), scope_tip("DENSITY", "32/s")]
    yield [view(0), title("PARAMS"), *[slot(i, i * 8, "KNOB %d" % (i + 1), str(i * 8)) for i in range(15)]]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dump", action="store_true"); ap.add_argument("--list", action="store_true")
    ap.add_argument("--port", help="substring of the Play's MIDI port name")
    a = ap.parse_args()
    if a.dump:
        for step in demo():
            for m in step: print(" ".join("%02X" % b for b in m))
        return
    try:
        import mido
    except ImportError:
        sys.exit("pip install mido python-rtmidi   (or use --dump)")
    if a.list or not a.port:
        print("in :", mido.get_input_names()); print("out:", mido.get_output_names()); return
    pick = lambda names: next((n for n in names if a.port.lower() in n.lower()), None)
    o, i = pick(mido.get_output_names()), pick(mido.get_input_names())
    if not o or not i: sys.exit("port not found, try --list")
    with mido.open_output(o) as out, mido.open_input(i) as inp:
        out.send(mido.Message("sysex", data=[ID, 0x21]))                  # enter the controller mode
        time.sleep(1.0)
        for step in demo():
            for m in step:
                out.send(mido.Message("sysex", data=m[1:-1])); time.sleep(0.004)   # keep the USB queue (16 msgs) happy
            t0 = time.time()
            while time.time() - t0 < 4:                                   # show what the Play sends
                for msg in inp.iter_pending(): print(msg)
                time.sleep(0.01)
        out.send(mido.Message("sysex", data=[ID, 0x20]))                  # leave


if __name__ == "__main__":
    main()
