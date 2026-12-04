# DJ Deck

A two-deck DJ app for small ARM handhelds, built as a
[PortMaster](https://portmaster.games/) port. It is written in C++17 with SDL2 +
SDL2_ttf and draws a fixed 640x480 monochrome "Casio digital watch / LCD" UI in
the Game Boy palette.

Developed and tested on an **Anbernic RG35XX H** running **muOS** (aarch64).
The goal is to run on any PortMaster handheld; only aarch64 is currently
packaged, armhf is untested (see [Building](#building)).

## Features

- Two independent decks, each decoding through the `ffmpeg` CLI
  (wav/mp3/flac/ogg/opus/m4a/aac/aiff/wma).
- Pitch-preserving **tempo sync** (WSOLA time-stretch) with CDJ-style **jog
  nudge**. Unsynced playback uses a cheap direct read; the stretcher is only
  engaged when the tempo actually changes.
- Background **beat analysis** (BPM + beat/downbeat grid) from a bundled port of
  brick-cdj's detector with kissfft.
- Per-deck **low/mid/high EQ**, filter, and a **bipolar volume fader**.
- **CUE** audition, **PLAY**, **SYNC** with octave folding (e.g. 70 -> 140 to
  match the other deck), and a recursive **track browser**.
- **Scratch pad**: one grid block is a performance pad. In control mode a stick
  flick fires a short, BPM-synced scratch. Each direction is a different
  classic technique (baby / chirp / reverse baby / flare) with hand-shaped
  motion and crossfader cuts. The gesture reads around the playhead and always
  returns to it, so playback stays exactly in time.
- Zero-latency **three-band master limiter** with a level meter that turns red
  while the final stage clamps. Master crossfader and gain exist in the engine
  (defaults are used in the UI).

## Download

Grab the packaged port from the
[Releases](https://github.com/rasanaruto-lgtm/dj-deck/releases) page (asset
`djdeck.zip`). Put `DJDeck.sh` in your ports folder and the `djdeck/` folder next
to it, then add music.

Compatibility: builds are **aarch64** and need **glibc >= 2.38** and **ffmpeg**.
SDL2 and SDL2_ttf are bundled in the release, so the system SDL version does not
matter. armhf / older-glibc devices need their own build (see
[Roadmap](#roadmap--wanted)).

## Install (PortMaster handheld)

A port package looks like this:

```
DJDeck.sh                    # launcher (goes to ROMS/Ports)
djdeck/
    dj_deck.aarch64          # binary
    assets/fonts/            # required DSEG + Press Start 2P fonts
    assets/music/            # your tracks (you supply these)
    port.json
    gameinfo.xml
    dj_deck.gptk
```

Put the port in your PortMaster ports directory, drop audio files into
`djdeck/assets/music`, and launch **DJ Deck**. The launcher loads the first two
tracks into decks A and B; the in-app browser scans `assets/music` recursively.

Runtime requirement: **`ffmpeg`** must be on the device. muOS ships
`/usr/bin/ffmpeg`; other CFWs may need it installed.

## Controls

### Gamepad (SDL GameController; RG35XX H mapping from muOS)

| Input | Action |
| --- | --- |
| D-pad Right | Play/pause deck A |
| A | Play/pause deck B |
| D-pad Down | Cue deck A (hold to audition) |
| B | Cue deck B (hold to audition) |
| D-pad Up | Sync deck A to deck B |
| X | Sync deck B to deck A |
| L1 / L2 | Scrub deck A forward / back |
| R1 / R2 | Scrub deck B forward / back |
| D-pad Left | Mute/unmute deck A |
| Y | Mute/unmute deck B |
| SELECT | Tap: open/close browser; hold ~1.5 s: quit |
| START | Hold = alt mode (shoulders trim BPM) |
| MENU | Quit |
| Left stick | Deck A: move the grid cursor, or adjust the active block |
| Right stick | Deck B: move the grid cursor, or adjust the active block |
| L3 | Deck A: toggle cursor / control mode |
| R3 | Deck B: toggle cursor / control mode |

Each deck is a 3x3 grid: left column HIGH / MID / LOW, centre FILTER, right
column the volume fader (spanning two rows), plus a **SCRATCH** pad in the
bottom-right cell.

In **cursor mode** the current block has a thick black outline and the stick
moves the highlight. Press **L3/R3** to enter **control mode** for that block:
it inverts to black/bright green and the stick adjusts it. Press **L3/R3** again
to return to cursor mode.

**Scratch pad:** move the cursor onto **SCR**, press **L3/R3** to arm it, then
flick the stick once per scratch:

| Flick | Gesture |
| --- | --- |
| Up | Baby: small backswing, then smooth forward-back |
| Down | Chirp: forward open, backstroke cut |
| Left | Reverse baby (back first) |
| Right | Flare: two pushes on the beat and the "and", chopped backstrokes |

Each gesture is one beat at the current effective BPM. It reads around the
playhead and returns to it, so sync and song position are untouched.

**Alt mode:** hold **START** and tap **L1/R1** to raise deck A/B BPM by 1, or
**L2/R2** to lower it by 1. A manual trim disengages tempo sync on that deck.

### Keyboard (desktop)

Play A/B = `q`/`w`, cue A/B = `c`/`v`, sync A/B = `a`/`d`, browser = `Tab`,
mute A/B = `z`/`y`, toggle deck A/B cursor/control = `5`/`6`,
nudge A = `1`/`2`, nudge B = `3`/`4`, Shift+`1`/`2` = deck A BPM +/-1,
Shift+`3`/`4` = deck B BPM +/-1, hold `s` to quit, `Esc` quits, arrows adjust
master/crossfader. In the browser, holding `Up`/`Down` accelerates the scroll.
See `src/ui/App.cpp` for exact handling.

## Building

Requirements:

- CMake >= 3.20 and a C++17 compiler
- SDL2 and SDL2_ttf development files
- `ffmpeg` at runtime

### Host build (Linux, native aarch64)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/dj_deck path/to/track.mp3
```

If SDL2 is not in a standard location, pass `-DSDL2_PREFIX=/path/to/sdk`, where
the prefix contains `include/SDL2` and `lib`. `scripts/build.sh` does the same
and honours the `SDL2_PREFIX` and `BUILD_DIR` environment variables.

### Cross-compiling for a handheld

Target the device architecture and a glibc no newer than the firmware (muOS
2601.x ships glibc 2.38):

- **aarch64-linux-gnu**, glibc <= 2.38.
- Link against the device's SDL2 (2.0.28) and SDL2_ttf (2.0.22), or bundle the
  `.so` files in `libs.<arch>/`.
- `std::filesystem` / `std::thread` are fine. Zig works as a self-contained
  cross compiler, e.g. `zig c++ -target aarch64-linux-gnu.2.38 ...` (compile the
  bundled kissfft `.c` files with `zig cc`, then link).
- The app uses `SDL_GetBasePath()` to find `assets/fonts/`, so ship `assets/`
  beside the binary.

The launcher picks `dj_deck.$DEVICE_ARCH` (falling back to
`dj_deck.aarch64`), so an armhf build can be shipped as `dj_deck.armhf` alongside
the aarch64 one once tested.

### Packaging

```sh
SDL2_PREFIX=/path/to/sdk ./scripts/build.sh
ARCH=aarch64 ./scripts/package.sh
# -> dist/djdeck.zip
```

`scripts/package.sh` lays out the PortMaster zip (`DJDeck.sh` + `djdeck/`) and
does not include any music.

## Architecture

```
src/
  main.cpp                 entry point
  core/
    Engine.cpp/.h          mixes two Decks, crossfader, master gain, limiter
    Deck.cpp/.h            one turntable: decode, transport, cue, nudge, EQ,
                           gain, scratch gestures
    TimeStretcher.cpp/.h   streaming WSOLA (pitch-preserving tempo)
    Equalizer.h            per-deck low/mid/high + filter
    MasterLimiter.h        zero-latency 3-band + final peak limiter
    BeatGrid.h             beat/downbeat grid + BPM
    IAudioEngine.h         UI-facing interface + DeckSnapshot
    AudioFormat.h          internal format (48 kHz stereo) + waveform peaks
  analyze/
    BrickBpm.cpp           brick-cdj BPM/beat detector wrapper
    brickbpm/              detector + WAV helper (kissfft-based)
  decode/
    AudioFile.cpp          decode via ffmpeg CLI, peak computation
  sinks/
    SdlSink.cpp            SDL audio output (ALSA on device)
  ui/
    App.cpp/.h             event loop, input (SDL controller + keyboard), browser
    View.cpp/.h            drawing: waveform, watch bar, decks, faders, browser
    Layout.cpp/.h          geometry
    TextRenderer.cpp/.h    DSEG7/DSEG14/PressStart2P text
    Theme.h                palette + 640x480
third_party/kissfft/       bundled FFT used by the BPM detector
assets/fonts/              DSEG7, DSEG14, Press Start 2P (+ licenses)
```

### Audio chain

`ffmpeg` -> f32 stereo @48 kHz (`AudioFile`) -> waveform peaks -> background
BPM/beat analysis (`BrickBpm`) -> playback:

- unsynced (tempo ~ 1.0) uses a direct read at the effective rate (1x or a small
  nudge bend), cheap and click-free;
- synced / keylock uses the WSOLA `TimeStretcher` (tempo changes without pitch
  shift).

Then per-deck EQ + gain, then `Engine` mixes both decks (equal-power
crossfader, master gain), applies the three-band limiter, and hands the buffer
to `SdlSink`.

The scratch pad bypasses the stretcher while a gesture runs: it reads
`nominal + offset(t)` with linear interpolation, where `offset` is a keyframed
time-map (smoothstep between control points) multiplied by a volume curve for
crossfader cuts. `offset` is zero at both ends, so the nominal playhead keeps
advancing at the normal rate and the track lands exactly where it would have.

### Tempo / sync

`Engine::sync(to, from)` matches `to`'s effective BPM to `from`'s, folding by
octaves to the octave nearest `to`'s own BPM, so half/double-time detections
still match. Sync changes tempo only; the playhead does not move. Phase is
aligned with jog nudge.

## Performance notes

- EQ biquads run in float; the whole EQ/low-pass chain is bypassed when flat.
- Unity-rate playback uses a contiguous copy path with no interpolation.
- The background analysis thread, track loader and ffmpeg decoder run at reduced
  priority so they cannot starve the audio callback.
- Output buffer defaults to 256 frames (~5.3 ms at 48 kHz); override with
  `DJ_AUDIO_BUFFER=<frames>`.
- `DJ_DEBUG_LOG=1` enables `dj_debug.log` telemetry (off by default).
- `--bench` renders both decks and prints ms/block and realtime percentage.
- `--selftest` checks playback, analysis and the scratch gestures.

## Known limitations

- Track decoding shells out to `ffmpeg`; no bundled decoder.
- Beat detection is the brick-cdj detector; occasional half/double-time is
  expected and compensated by octave folding on sync.
- Only aarch64 has been tested on hardware. The cut/scratch gestures are
  tunable but currently one fixed set.
- Some UI layout below the watch bar is still being iterated on the device.

## Roadmap / wanted

- **4-channel output**: one output for cue headphones and a second output (USB-C
  to headphone jack, or the built-in speakers) for the main mix, so you can
  pre-listen on headphones while the crowd hears the master. The engine would
  need a separate cue/mix path and a 4-channel audio device instead of the
  current single stereo master. Tracked in
  [#1](https://github.com/rasanaruto-lgtm/dj-deck/issues/1).
- **armhf build** for older PortMaster handhelds (current release is aarch64,
  glibc >= 2.38).
- More scratch gestures / per-pad configuration.
- Finishing the lower UI layout pass.

## Credits and licences

- App code: MIT, see [LICENSE](LICENSE).
- SDL2 and SDL2_ttf: zlib licence.
- kissfft: BSD-3-Clause, bundled in `third_party/kissfft/`.
- DSEG fonts by keshikan: SIL OFL 1.1.
- Press Start 2P by CodeMan38: SIL OFL 1.1.
- Scratch gesture model inspired by [fynv/Scratcher](https://github.com/fynv/Scratcher)
  (time-map + volume curve) and [Galactable/cut](https://github.com/Galactable/cut)
  (cut-fader gating). No source code from those projects is included.

See [NOTICE.md](NOTICE.md) for details.
