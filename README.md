# Moth

Moth is an open-source replacement firmware for the **Polyend Play**: a
16-track polyphonic synth composer.  Every track runs one of the synth
engines and is polyphonic, and an 8-lane step sequencer with 17
generators drives them.  The whole instrument is played from the Play's pads,
buttons, knobs and screen.

> **Disclaimer:** Moth is an unofficial community project.  It is not
> affiliated with, endorsed by or supported by Polyend.  "Polyend" and
> "Play" are Polyend's trademarks.  Installing third-party firmware is at
> your own risk.

- **16 tracks**, each with its own patterns, from 1 step to 16 bars.
- **Four engines**: wavetable (the subtractive core), FM, drums and sample.
  Each track also has an effects rack.
- **A step sequencer with 17 generators** (Euclid, Markov, Life, Ants and
  more) that fill the 8-lane step grid.  It is seeded and deterministic.
- **SESSION and SONG**: launch clips and patterns, then arrange sections.
- **Mixing**: two sends (reverb A, delay B) and track inserts.
- **More**: a modulation matrix per track, live recording, automation, a
  12 MiB SDRAM sample pool (64 slots), and a sample browser and editor for WAV
  files in `SAMPLES/` on the SD card.

Projects and settings are saved on the SD card.

**New to Moth?** Read the illustrated [user manual](docs/MANUAL.md) (an offline copy is `docs/MANUAL.html`).  Its pictures are taken from the PC simulator by `tools/manual_shots.py`.

## Install a release

> **Hardware compatibility:** **Polyend Play Rev 1** only (NXP MK66F18 ARM Cortex-M4F @ 180 MHz) — **not** Play Rev 2 (NXP i.MX RT) or Polyend Play+. The web flasher checks the chip first. For Play Rev 2 (i.MX RT) and Play+, see **[Fly](https://github.com/gramster/fly)**, an independent fork of Moth by [@gramster](https://github.com/gramster) targeting the i.MX RT boards.

Prebuilt firmware images (`moth-v*_p0_0xb1000.ppf`), the 1-page Quick-Start PDF,
the offline `MANUAL.html`, and `SHA256SUMS.txt` are published on
[GitHub Releases](https://github.com/cliffordmanasseh/moth/releases).

**Easiest way (Windows / macOS / Linux — no Python, no drivers):**

1. Download the latest `moth-v*_p0_0xb1000.ppf` from [GitHub Releases](https://github.com/cliffordmanasseh/moth/releases/latest).
2. Open the **[Moth Web Flasher](https://cliffordmanasseh.github.io/moth/)** in Chrome, Edge, or Brave.
3. Drop the `.ppf` file, put your Play into USB update mode, click **Connect Play**, and click **Flash Firmware**.
4. Power-cycle your Play to boot Moth.
5. For the factory presets, copy `PRESET_W.BNK`, `PRESET_F.BNK` and `PRESET_D.BNK` from [`presets/banks/`](presets/banks/) to the top level of a FAT32 SD card. Do this before saving presets of your own, which go in the same files.

*(Or flash from the command line with `sdk/tools/play_flash.py` — see [Build the firmware](#build-the-firmware) below.)*

## Getting the source

The board support package is the separate moth-sdk project, included as a
git submodule in `sdk/`:

```
git clone --recursive https://github.com/cliffordmanasseh/moth.git
# or, in an existing clone:
git submodule update --init --recursive
```

Both the host tests and the board build need `sdk/`.

## Requirements

- **Host build and tests:** a C11 compiler (gcc or clang), GNU make and
  Python 3.
- **Board image:** the Arm GNU toolchain (`arm-none-eabi-gcc`; the release
  gates were measured with 14.2.rel1).
- **Simulator:** the X11 and ALSA development headers, plus `mkfs.fat`
  (`dosfstools`) for SD card images.
- **USB flashing & board profiling:** `pyusb` in `build/flashenv` (or run the
  `moth_setup` MCP tool).
- **Optional:**
  - the Bridgetek EVE emulator, for the screen walks;
  - Renode, for `make asm-test`;
  - valgrind headers, for `make fxprof`.

Put the toolchain on `PATH`, or copy `config.mk.example` to `config.mk` and
set the paths there.  `config.mk` is untracked and both Makefiles read it.

## Build and test on the host

```
make help          # the main targets, one line each
make test          # every host test, golden hashes, determinism, layering
make fx-test       # FX, LIQUID and SHATTER suites
make fuzz          # persistence fuzz under ASan/UBSan
make rect-sweep    # every host-linkable screen x page x value extreme
make render        # render tests/scripts/*.txt to tests/golden/wav/
make asm-test      # bare-metal ARM Cortex-M4F DSP verification in Renode
```

Generated reports and screenshots go to `build/`.

### Test status

On a clean checkout `make test`, `make fx-test`, `make check-san` and
`make fuzz-all` all pass (a clean `make test` takes about two minutes with
`-j8`).  `make test` stops at the first failure; `make -k test` keeps going.

`make walk` and `make buttons-test` are not part of `make test` and are not
yet working: they need the EVE emulator, the walk's first `shot` waits for a
frame swap that an idle screen never makes, and `buttons-test` expects an
older page layout.

## Build the firmware

```
make -C apps/composer PLAY=1 IMAGE_NAME=<tag> image
```

This writes `apps/composer/build/<tag>_p0_0xb1000.ppf`.  To build diagnostic or
live board-profiling images (clean first with `make -C apps/composer clean`):

```
make -C apps/composer PLAY=1 "P2_DEFINES=-DSOAK=1 -DENGINE_PROFILE=1" image   # live WK/STATS profiling via tools/board_link.py
make -C apps/composer PLAY=1 "P2_DEFINES=-DP2_DIAG=1" image                    # diagnostic image
```

The release gates build the image and check it statically:

```
tools/gates.sh <tag>
```

They check flash use against the 0xB1000 app window and the SRAM headroom
against the measured peak stack.  They also check that every object agrees
on the shared struct layouts, that header dependencies are complete, and
that no libm member or newlib printf is linked.  The gates never flash.

Flashing and read-back verification (only the `0x0..0xB1000` app window is
touched; bootloader is never modified):

```
python3 -m venv build/flashenv && build/flashenv/bin/pip install pyusb
build/flashenv/bin/python sdk/tools/play_flash.py <image.ppf> --no-verify --results none
# power-cycle the Play, then verify SHA-256 read-back:
build/flashenv/bin/python sdk/tools/play_flash.py <image.ppf> --verify-only --results none
```

See `sdk/README.md` for udev rules (`sdk/tools/70-play.rules`) and update mode.

## PC simulator

The simulator runs the real firmware code on the host, in an X11 window or
headless.  It needs the X11 and ALSA development headers.  By default it
draws with the SDK's built-in rasteriser.  If the Bridgetek EVE emulator is
installed (`EVE_EMU_ROOT` in `config.mk`), it uses that instead, which
matches the panel more closely and adds display-list dumps.

```
make sim                                   # build apps/composer/build/sim/composer
apps/composer/build/sim/composer           # launch interactive Play window
apps/composer/build/sim/composer --headless --script s.txt --shots out/
```

The simulator models the Play faceplate skin and supports headless script
playback, PNG screenshot capture, and WAV/video recording (`sdk/sim/`).  A
script is a list of `pad`, `key`, `button`, `turn`, `knob`, `wait` and
`shotnow` lines; see `sdk/sim/` for the full set.

The screen walks need the emulator:

```
make walk WALK_SCREENS=sound   # walk one screen, or all of them
make buttons-test              # the six right-hand buttons on every screen
```

See "Test status" above for the current state of these two targets.

## Fuzzing the UI

`tools/fuzz_ui.py` presses random pads, screen keys, buttons, knobs and the
encoder on the real firmware in the headless simulator, built with ASan and
UBSan.  It reports sanitizer errors, crashes, hangs and non-zero exits, and
keeps each failing script (`build/fuzz_ui/seed<N>.sim`) so the run replays:

```
make fuzz-ui FUZZ_SEEDS=1-40 FUZZ_JOBS=8            # build the ASan sim, run 40 seeds
tools/fuzz_ui.py minimize build/fuzz_ui/seed7.sim   # shrink a failing script
```

It runs in real time (about 90 s for 600 events), so run many seeds in
parallel.  Give every bug it finds a unit test that fails before the fix.

## Layout

```
engine/          voice pool, tracks and the synth engines (plain C11)
engine/engines/  one file (or a few) per engine
fx/              insert and master effects (plain C11)
seq/             clock, step sequencer, generators, scales, MOD matrix
model/           project, patterns, session, automation, samples
rt/              real-time command queue, resolution and telemetry
ui/              display lists, Big Type renderer, fonts, theme
apps/composer/   the Play application (see apps/composer/README.md)
docs/            user manual (MANUAL.md, MANUAL.html, simulator screenshots)
                 and CTL_MODE.md (USB controller mode, fork only)
host/            PC tools: renderer, engine benchmark
tests/           host tests, golden files and render scripts
tools/           generators, release gates, profilers, simulator walks, moth_mcp.py
presets/         factory sounds: the .syn starter sounds are built into the
                 firmware (tools/gen_composer_presets.py); banks/*.BNK are
                 the preset banks, copy them to the SD card root
sdk/             moth-sdk submodule (libplay, simulator, flashing tools)
.mcp.json        MCP client configuration pointing to tools/moth_mcp.py
```

`engine/`, `fx/`, `seq/`, `model/` and `rt/` are plain C11 and never include
anything from `sdk/`; `make test` enforces this.  Only `apps/` touches
libplay.

The host build uses the same strict floating-point flags as the board DSP
build:

```
-Wall -Wextra -Werror -Wdouble-promotion -fsingle-precision-constant
```

## Fork notes: USB controller mode (this fork only)

This fork ([TimGregk/moth](https://github.com/TimGregk/moth)) adds an
optional **USB controller mode** on top of upstream Moth v0.5.5, so the Play
can act as a MIDI controller with a host-driven screen and LEDs (used with
the CityLoops drum machine).  Nothing in normal Moth operation changes: the
mode is off unless you enter it, and the sequencer and project state are left
untouched.  Full protocol and details: [docs/CTL_MODE.md](docs/CTL_MODE.md)
(written in French).

- **Enter / leave**: SETTINGS > MIDI page, "CTRL USB" dial (push the encoder),
  or SysEx `F0 7D 21 F7` from the host.  Leave with a 3 s encoder hold or
  SysEx `F0 7D 20 F7`.  "CTL BOOT" starts the Play in this mode (it creates or
  removes `CTLBOOT.FLG` at the SD card root).
- **Controller protocol**: pads send notes on channels 1 and 2, the 12 buttons
  send notes 0..11 on channel 3, the knobs send relative CC 16..30 and the
  encoder sends CC 15.  The host drives the pad LEDs (notes and SysEx 01-05).
- **Host-driven screen** (SysEx `F0 7D <cmd> ... F7`): four views selected by
  `10 <mode>`: PARAMS (0), BROWSER (1), CELLS grid up to 8x16 with banner,
  footer and per-row track headers (2), and SCOPE (3).  SCOPE shows a 320-column
  waveform with the scan window, the scan position and live grains, for a
  granular SCAN display.  `06 <pct>` sets the backlight (10..100 %, not saved).
- **Build**: `.github/workflows/board-image.yml` builds the firmware image
  (`.ppf`) on GitHub Actions.  It runs on every push to `main` and can be
  started by hand with **Run workflow** on any branch.
- **Synced with upstream** `cliffordmanasseh/moth` at `2f3a404` (documentation
  changes only since v0.5.5 code); the `sdk/` submodule is unchanged.

Changes from this fork, by file: new `apps/composer/core/ctl_mode.[ch]`,
`ctl_core.[ch]` and `ctl_screen.[ch]`; small edits to `core/main.c`,
`core/app_input.c`, `apps/composer/Makefile`, `pages/ui_settings.h`,
`pages/ui_settings_pages.c` and `tests/test_settings_pages.c`; new
`docs/CTL_MODE.md` and `.github/workflows/board-image.yml`.

## Contributing

Work in a `feat/*`, `fix/*` or `chore/*` branch and open a pull request.
Before you open it:

- run `make test` and `make check-san fuzz-all`;
- build the image and run `tools/gates.sh <tag>`.

## MCP server

The repository ships a zero-dependency Python stdio MCP server
(`tools/moth_mcp.py`) configured in `.mcp.json` so AI coding clients can
connect directly to Moth's build, test, and profiling workflows:

- `moth_doctor`, `moth_setup` — inspect toolchains, simulator headers, udev
  rules, and bootstrap `sdk/` + `config.mk` + `build/flashenv` (`pyusb`).
- `moth_overview`, `moth_memory_map`, `moth_search_params` — architecture,
  `.ramfunc` call rules, Flash/SRAM/SDRAM budgets, and parameter lookup.
- `moth_test`, `moth_gates` — host test suite and release gates.
- `moth_build`, `moth_flash` — clean builds (`release`, `profile`, `diag`,
  `sim`) and safe `.ppf` contract check / USB flashing / read-back verification.
- `moth_sim_check`, `moth_sim_run`, `moth_profile`, `moth_board_profile`, `moth_board_screenshot` —
  headless PC simulator script runs (screenshots/WAV), twin checks, offline/host
  profilers, live USB `WK`/`STATS` measurements on a board running the
  `profile` image, and live USB screen capture.

## Licence

Moth is released under the [MIT License](LICENSE).  Third-party components
(the Inter Tight font and the puff inflater) keep their own licences; see
[`THIRD_PARTY.md`](THIRD_PARTY.md).  The SDK in `sdk/` has its own licence
file.
