# huruecho — a Space Echo-style tape echo for PipeWire

A clean-room Roland RE-201-style **tape echo with spring reverb**: a tape
loop per channel (one record head, three playback heads), the 12-way RE-201
mode selector, Repeat Rate tape speed, Intensity feedback up to
self-oscillation, Bass/Treble echo tone, Echo and Reverb volumes, wow &
flutter, tape drive saturation and a 3-spring reverb tank. Three shells
over one C DSP core (the window is built separately, see below):

- **LADSPA plugin** `huruecho.so` (`huruecho_tape_echo`, id 26001, 2 in / 2 out /
  Bypass) for a PipeWire filter chain or a hururack slot.
- **CLI** `huruecho` — offline render via ffmpeg, `--raw`, `--print-config`,
  `--emit-conf`, presets.
- **Qt6/QML window** — built separately (see the Window section).

## DSP core

- **Tape path (per channel)**: input gain → record saturator
  (`tanh(rec·g)/g`, `g = 0.7 + 5.3·drive`) → tape ring → three playback-head
  reads (fractional cubic interpolation, wow-modulated delays) → fixed tape
  loss (1-pole LP ~7 kHz + HP ~45 Hz) → Bass low shelf (250 Hz) and Treble
  high shelf (3 kHz), each ±12 dB at the extremes (0.5 neutral). Feedback
  (`intensity × 1.12`, unity near 0.89) is taken from that filtered echo
  signal, so above ~0.89 the loop self-oscillates, bounded by the record
  saturator. The dry path is untouched by drive/EQ: with Echo/Reverb
  volumes at 0 and 0 dB in/out gains the output is the input exactly.
- **Head delays** follow Repeat Rate (`0` slow/long, `1` fast/short):
  head 1 = 177→69 ms, head 2 = 337→131 ms, head 3 = 489→189 ms
  (`h1 = 177 − 108·rr`, `h2 = 337 − 206·rr`, `h3 = 489 − 300·rr` ms).
  All three heads are always read; their gains slew (~5 ms) between 0 and 1
  per mode, so mode changes crossfade heads without resetting the tape.
- **Modes** (RE-201 selector positions):

  | mode | heads | reverb | | mode | heads | reverb |
  |---|---|---|---|---|---|---|
  | 1 | 1 | – | | 7 | 3 | ✔ |
  | 2 | 2 | – | | 8 | 1+2 | ✔ |
  | 3 | 3 | – | | 9 | 2+3 | ✔ |
  | 4 | 2+3 | – | | 10 | 1+3 | ✔ |
  | 5 | 1 | ✔ | | 11 | 1+2+3 | ✔ |
  | 6 | 2 | ✔ | | 12 | – | ✔ (reverb only) |

- **Wow & flutter**: the read delays are speed-modulated by two slow wow
  sines (~0.55/0.83 Hz, dominant) plus smaller flutter (~6.5/8.7 Hz), at
  `wow = 1` roughly ±0.7 % peak delay deviation. Phases accumulate
  continuously (rotating phasors); the right channel's LFOs are offset by a
  fixed phase, so stereo sources stay stereo and mono rows get a subtle
  spread. The two channels also run different spring delay sets.
- **Spring reverb (per channel)**: three parallel springs (~24/31/39 ms,
  scaled to the sample rate), each a feedback delay loop containing a
  dispersive chain of 8 allpasses with growing delays and a
  HP ~250 Hz + LP ~5 kHz loop filter (per-spring loop gains 0.86–0.89,
  measured T60 ≈ 1.4 s). Input is post-input-gain, pre-tape; the tank
  always runs and the mode gate (slew ~5 ms) applies it at the output.
- **Live changes** (`he_apply_rt`): the first call after init applies
  instantly (plugin and CLI stay bit-identical from the start); later
  calls blend preset scalars (~10 ms) at a 32-frame control rate and slew
  shelf coefficients (~5 ms), head gains, the reverb gate, delay lengths
  and volumes per sample — no clicks, no state resets, no allocation on
  the audio thread. `he_apply` is the instant path (CLI/harnesses).
- Supported rates: 44100 / 48000 / 96000 / 192000, always the true rate
  handed to `he_init`. Output is finite at all extremes (10 s at
  intensity/drive/reverb max, ±24 dB gains, is in the harness).

## Live editing

Same hand-off as huruverb/hurusat: the full preset lives in
`$XDG_RUNTIME_DIR/huruecho-<uid>.shared` (`$HURUECHO_SHARED` overrides,
schema 1), written by the window under a seqlock and read by the LADSPA
plugin every block, so knob moves apply live with no restart. The plugin
publishes input/output spectrum and levels back into the same file. A
second `activate()` (PipeWire suspend/resume) keeps the mapping and the
live parameters. The LADSPA surface is just Input L/R, Output L/R, Bypass.

## Presets

`.echo` files are plain `key = value` lines in canonical order
(`mode`, `repeat_rate`, `intensity`, `bass`, `treble`, `echo_vol`,
`reverb_vol`, `wow`, `drive`, `input`, `output`; the parser also accepts
`input_db`/`output_db`). Bundled in `presets/`:

`space_echo` (mode 7, the defaults), `dub`, `slapback`, `surf`, `psych`,
`vocal`, `organ`, `spring` (mode 12, reverb only) and `runaway`
(intensity pinned at self-oscillation). `huruecho --list-presets` merges
`./presets/` with `~/.config/huruecho/presets/`.

## Chain routing, bypass and latency

- **True bypass, no restart** (`huruecho-ctl bypass`, or the window's
  `bypass:` button): makes the recorded hardware sink the default sink and
  moves every playing stream onto it *now*. No samples enter the chain —
  this is not the plugin's own Bypass control, which still runs the graph.
  The chain config stays installed but idle; `huruecho-ctl use` routes back
  the same instant way, and `off` remains the full uninstall, with its
  restart. With an input selected (source mode) there is no default-sink
  routing to move, so bypass mutes `huruecho.playback` instead.
- **Persistent low latency (requested)**: the emitted chain asks for
  `node.latency = "<frames>/48000"` (default `256/48000`, ~5.3 ms versus
  PipeWire's 1024-frame/21 ms default quantum), from `HURUECHO_LATENCY` at
  emit time. It is a *request*, not a guarantee: the daemon accepts a
  quantum change while the graph runs, but the *driver* owns the quantum.
  Read it back when it matters: `pw-top`'s QUANT column, or
  `keep quantum:<n>` in the daemon's own log (`PIPEWIRE_DEBUG=4`), while
  audio flows. Tune with `HURUECHO_LATENCY=512 huruecho-ctl on` (re-emit)
  or disable the request with `HURUECHO_LATENCY=0`. Smaller is not free:
  every block must finish inside one quantum, so a heavy echo can xrun at
  256 where 512/1024 would be clean.
- **Source-mode bypass needs the node id.** The id comes from
  `wpctl status -n` (then `wpctl inspect -n`, then `pw-dump` when it
  exists) — `wpctl inspect` takes an id only in WirePlumber 0.5.x, and
  `pw-dump` belongs to `pipewire-utils`, which a minimal bootc image does
  not carry. On a host where none of the three works, source-mode
  `use`/`bypass` fail with "huruecho.playback node not found" instead of
  silently doing nothing.
- **Live quantum pin** (`huruecho-ctl latency 256` / `latency auto`): sets
  `clock.force-quantum` in PipeWire's settings metadata
  (`pw-metadata -n settings`), session-wide and immediate, cleared by
  `latency auto` or a PipeWire restart. It needs `pw-metadata`
  (`pipewire-utils`) — on an image without it the command says which
  package is missing, and `HURUECHO_LATENCY` at emit time is the
  persistent way to set the quantum instead.
- **Input `system`** (default): the chain is the `huruecho.sink` virtual
  sink. **Input `<source>`** (`huruecho-ctl sources`): the capture stream
  taps that source — a mic feeds the chain, a sink monitor taps that sink
  — and the result plays to the output sink, leaving the default sink
  alone. The two are emitted differently, because a `.monitor` name
  exists only inside pipewire-pulse: a mic is a plain `target.object`,
  while a monitor is emitted as the native sink tap WirePlumber links
  without the Pulse layer — `stream.capture.sink = true` with the sink
  itself as `target.object` (the suffix is stripped). **Output `<sink>`**:
  the playback pin recorded in the emitted config, in both input modes.
- Selections are validated against the live device list (a dry run
  validates too: listing is read-only), stored in
  `~/.local/state/huruecho/input|target`, and take effect by rewriting the
  config and restarting PipeWire (~2 s, the pins live in the daemon
  config). Two things keep that restart from firing needlessly:
  re-selecting the device already selected is a no-op
  (`output already X (no restart)`), and while the chain is idle a
  selection is only recorded (`output recorded: X (enable the chain with:
  huruecho-ctl on)`) instead of installing the config and enabling the
  chain behind your back. While `huruecho_tape_echo` is a hururack slot
  the rack owns this routing — `huruecho-ctl input|output|retarget`
  selections refuse (exit 1, nothing written, no restart) and point at
  `hururack-ctl input|output`; bare `input`/`output` reads and `status`
  are unaffected.

## Window

`huruecho-gui` is a Qt6/QML window over the same C core (built with
CMake, see below): it edits the preset, writes it to the shared file the
LADSPA plugin reads live, and shows the spectrum/levels the plugin
publishes back.

![huruecho window](docs/screenshot.png)

- **Header**: preset ◀ name ▶ (name opens the preset popup; the arrows
  step through `presets/` merged with `~/.config/huruecho/presets/`), undo
  ↶ / redo ↷, reset, and the RE-201 **mode strip** — 12 buttons for modes
  1–12 (the accent button is the current head combination).
- **Canvas**: the live output spectrum (log frequency) over a
  tape-transport diagram — a record head at the left, the three playback
  heads placed proportionally to their delays (H1/H2/H3 with ms labels,
  lit in accent when the mode enables them), and the spring-tank zigzag
  on the right, lit yellow when the mode routes reverb. The current mode
  name and head times head the diagram.
- **Knobs** (drag or wheel): Repeat Rate, Intensity, Bass, Treble, Echo
  Vol, Reverb Vol, Wow, Drive (all 0–100 %) and In/Out (−24…+24 dB).
  Intensity drives the feedback toward self-oscillation (~0.89+).
  Edits are undoable, clear the preset name, and persist to
  `~/.local/state/huruecho/last.echo` (`$XDG_STATE_HOME/huruecho/`),
  which the next window start reloads.
- **Footer**: `in`/`out` device pickers (in starts with *System audio
  (huruecho.sink)*) and a refresh button, then the chain toggle, the
  true-bypass button while the chain is on, a chain-live dot, in/out
  levels and the status line. While a hururack slot owns this echo
  (`hururack --slot-of huruecho_tape_echo`), the pickers lock and dim
  and the rack hint takes their place — routing is then set in hururack.

```bash
bash bin/gui-test              # build in the Qt image, ctest, offscreen render
huruecho-gui                   # the window (a second launch raises the first)
huruecho-gui --status          # one line: preset · mode · chain live/idle · shared path
huruecho-gui --demo --shot out.png   # offscreen render with seeded state
huruecho-gui --help | --version
```

`--demo` (with `--shot`) seeds a Space-Echo-flavoured state (mode 11,
synthetic spectrum, placeholder devices) so the render needs no audio
session. Presets are the bundled `.echo` files; loading one is also how
the window gets its values. The window builds separately from the
Makefile C targets: `bin/gui-build` uses the host Qt6 devel files when
present, otherwise the `ghcr.io/wegweg7979/hurunagus-hyprland` podman
image (`HURUECHO_GUI_BUILD_IMAGE` overrides the image).

## Install and use

```bash
make install                 # huruecho, huruecho.so, huruecho-ctl, presets -> ~/.local
make install-gui             # builds the window, installs huruecho-gui + .desktop + icon
huruecho-ctl on              # writes 90-huruecho-sink.conf, restarts PipeWire
huruecho-ctl bypass          # true bypass, no restart (use = back in)
huruecho-ctl latency 256     # pin the graph quantum live (latency auto releases)
huruecho-ctl sources|sinks   # selectable inputs / outputs
huruecho-ctl input NAME      # tap that source through the echo (input system = default)
huruecho-ctl output NAME     # play the echo to that sink
huruecho-ctl status
huruecho-ctl off             # removes config, restores the default sink
./huruecho --preset dub in.wav out.wav
./huruecho --print-config --mode 11 --intensity 0.9
./huruecho --list-presets
```

CLI knobs: `--mode 1..12` (strict integer), `--repeat-rate`, `--intensity`,
`--bass`, `--treble`, `--echo`, `--reverb`, `--wow`, `--drive`, `--in`,
`--out` (all clamped per the preset ranges), `--preset` / `--config`,
`--rate` for `--raw`, plus `--emit-conf [--plugin PATH] [--target NAME]
[--input NAME|system]`.

## Verification

```bash
bash bin/echo-check          # harness + presets + CLI/ffmpeg + host check +
                             # private PipeWire chain-check + ctl dry-run
make check                   # harness + smooth + lifecycle + fs + host check
./tools/echo_harness         # head delays, modes, intensity/self-osc,
                             # bass/treble, wow spread, drive harmonics,
                             # dry identity, spring T60/density, stability
./tools/he_smooth_check      # click ratios + he_apply_rt convergence
./tools/he_fs_check          # same ms delays at 44.1/48/96/192 kHz, buffers
./tools/he_host_check ./huruecho.so   # descriptor, plugin==CLI bit-identical,
                             # live shared-file edit, bypass, meters, re-activate
./tools/shared_lifecycle_check        # fresh/round-trip/short/corrupt/backup
bash bin/chain-check         # emitted config in a private PipeWire host
bash bin/ctl-check           # huruecho-ctl dry run
bash bin/gui-test            # Qt6 window: CMake build, ctest (model + QML
                             # wiring, offscreen), offscreen --demo render
```

`bin/ctl-check` exercises the device pickers end to end in its dry-run
sandbox: a sink monitor is emitted as the native tap
(`stream.capture.sink`, suffix stripped), re-selecting the current
input/output reports a no-op and does not restart, a name `pactl` does not
list is refused, a selection made while the chain is off is only recorded,
source-mode bypass resolves `huruecho.playback` through `wpctl status -n`
(stub `wpctl` that rejects `inspect -n`, so an image with no `pw-dump`
still works), and `latency` names the missing `pw-metadata` instead of
blaming PipeWire. `bin/chain-check` also greps the monitor-tap emission
shape against a private PipeWire host.

## Layout

```
src/huruecho_dsp.{c,h}      tape-echo + spring DSP core (public C API)
src/huruecho_presets.c      .echo parser/printer, mode table/names, defaults
src/huruecho_shared.{c,h}   window <-> plugin mmap + spectrum (schema 1)
src/huruecho_ladspa.c       LADSPA plugin (id 26001, huruecho_tape_echo)
src/huruecho_cli.c          offline renderer + --emit-conf
src/gui/echomodel.{h,cpp}   EchoModel: preset + undo, shared-mmap hand-off,
                             spectrum/level poll, chain/device/rack control
src/gui/main.cpp            huruecho-gui (window, --status, --shot/--demo)
src/gui/Main.qml            window layout: header + mode strip, knobs, footer
src/gui/EchoCanvas.qml      spectrum + tape transport (heads, spring tank)
src/gui/Knob.qml            rotary knob (drag/wheel, emits edited(v))
src/gui/theme.{h,cpp}       live Omarchy theme colours/radius/font
CMakeLists.txt              Qt6 window build (huruecho_gui_core, HuruEcho module)
tests/gui_tests.cpp         model tests (sandboxes, fake huruecho-ctl/hururack)
tests/qml_wiring_tests.cpp  offscreen Main.qml wiring (mode strip, pickers, rack lock)
pkgbuild/                   huruecho-gui.desktop + tape-reel icon
docs/screenshot.png         offscreen --demo render of the window
glue/                       shared spectrum/mmap/LADSPA glue (do not edit)
tools/echo_harness.c        numeric DSP checks
tools/he_host_check.c       LADSPA wrapper checks
tools/he_smooth_check.c     live-parameter click/convergence checks
tools/he_fs_check.c         sample-rate / buffer-bound checks
tools/shared_lifecycle_check.c  shared-file lifecycle checks
presets/                    bundled .echo presets
bin/                        huruecho-ctl, chain-check, ctl-check, echo-check,
                            gui-build, gui-test (Qt window build/test)
```
