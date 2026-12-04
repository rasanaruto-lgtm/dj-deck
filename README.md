# DJ Deck

A two-deck DJ app for small ARM handhelds (developed against the **Anbernic RG35XX H**
running **muOS**, aarch64). C++17, SDL2 + SDL2_ttf, fixed **640×480** screen.

Monochrome "Casio digital watch / LCD" look using the Game Boy palette.

---

## Feature summary

- Two independent decks, each decoding via the `ffmpeg` CLI (wav/mp3/flac/ogg/opus/
  m4a/aac/aiff/wma).
- Pitch-preserving **tempo sync** (WSOLA time-stretch) and CDJ-style **jog nudge**.
  Unsynced playback uses a cheap direct path (varispeed only while nudging) so two
  decks stay light on the CPU and scrubbing does not click.
- **Beat analysis** in the background (BPM + beat/downbeat grid), from a bundled port of
  brick-cdj's detector with kissfft.
- Per-deck **low/mid/high EQ**, filter, and a **bipolar volume fader**.
- **Scratch pad**: one grid block is a performance pad. In control mode a stick
  flick fires a short, BPM-synced scratch, with a different motion per direction.
  The scratch reads around the playhead and always returns to it, so the track
  stays exactly in time and lands on the spot it would have reached anyway.
- **CUE** audition (hold at the cue to preview; PLAY latches it), **PLAY**, **SYNC**
  (tempo match with octave folding, e.g. 70→140 to match the other deck).
- **Track browser** over `assets/music` (recursive). Loading is asynchronous and closes
  the browser; loading onto a deck that is playing is refused.
- Zero-latency **three-band master limiter** (low/mid/high peak limiting plus a final
  peak safety stage) with a level meter that turns red while the final stage clamps.
- Master **crossfader** and **master gain** exist in the engine but are not shown in the
  UI (defaults are used).

---

## Build (desktop, Windows/MinGW)

Requirements: CMake ≥ 3.20, MinGW-w64 g++, SDL2 + SDL2_ttf development files.

```powershell
cd dj-deck
cmake -S . -B build -G Ninja -DSDL2_PREFIX=C:/msys64/mingw64
cmake --build build
./build/dj_deck.exe
```

`SDL2_PREFIX` must contain `include/SDL2`, `lib`, and `bin`. The build copies `assets/`
(fonts) next to the executable. On MSYS2 shells the MinGW `bin` dir must be on `PATH`
or `cc1plus.exe` fails to find its DLLs.

### Cross-compiling for the device (aarch64 / muOS)

- Target **aarch64-linux-gnu**, glibc **≤ 2.38** (muOS 2601.x ships glibc 2.38).
- Link against the device's SDL2 (**2.0.28**) and SDL2_ttf (**2.0.22**); either use the
  device `.so` files as link inputs or bundle libraries into `libs.aarch64/`.
- `std::filesystem`, `std::thread`, etc. are fine. Zig can be used as a self-contained
  cross compiler, e.g. `zig c++ -target aarch64-linux-gnu.2.38 ...` (compile the bundled
  kissfft `.c` files with `zig cc`, then link the rest with `zig c++`).
- The app uses `SDL_GetBasePath()` to find `assets/fonts/`, so ship `assets/` beside the
  binary.

---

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
| SELECT | Tap: open/close browser · Hold ~1.5 s: quit |
| START | Hold = alt mode (see below) |
| MENU | Quit |
| Left stick | Deck A: move the grid cursor, or adjust the active block |
| Right stick | Deck B: move the grid cursor, or adjust the active block |
| L3 | Deck A: toggle between cursor mode and control mode |
| R3 | Deck B: toggle between cursor mode and control mode |

Each deck is a 3x3 grid: left column HIGH / MID / LOW, centre FILTER, right
column the volume fader (spanning two rows), plus a **SCRATCH** pad in the
bottom-right cell. In **cursor mode**
the current block has a thick black
outline and the stick moves the highlight around the grid. Press **L3/R3** to enter
**control mode** for that block: it inverts to black/bright green and the stick
adjusts it. Press **L3/R3** again to release control and return to cursor mode.
In the track browser, holding **D-pad Up/Down** scrolls progressively faster.

**Scratch pad (bottom-right block):** move the cursor onto **SCR** and press
**L3/R3** to arm it (control mode). Flick the stick once in any direction to fire
a scratch: **up** = baby (smooth forward-back), **down** = chirp (forward with the
fader open, backstroke cut), **left** = reverse baby, **right** = flare (one
punchy forward push with a chopped backstroke). Each gesture is two beats at
the current effective BPM and ends with a short cut back to the live playhead,
so there is no audible catch-up and the track keeps playing exactly in time.
Press **L3/R3** again to leave the pad.

**Alt mode:** hold **START** and tap **L1/R1** to raise deck A/B BPM by 1, or
**L2/R2** to lower deck A/B BPM by 1. Each click is exactly 1 BPM. A manual trim
disengages tempo sync on that deck.

### Keyboard (desktop)

Play A/B = `q`/`w`, cue A/B = `c`/`v`, sync A/B = `a`/`d`, browser = `Tab`,
mute A/B = `z`/`y`, toggle deck A/B cursor/control = `5`/`6`,
nudge A = `1`/`2`, nudge B = `3`/`4`, Shift+`1`/`2` = deck A BPM +/-1,
Shift+`3`/`4` = deck B BPM +/-1, hold `s` to quit, `Esc` quits, arrows adjust
master/crossfader. In the browser, holding `Up`/`Down` (or `a`/`c`) accelerates the
scroll. See `src/ui/App.cpp` for exact handling.

---

## Architecture

```
src/
  main.cpp                 entry point
  core/
    Engine.cpp/.h          mixes two Decks, crossfader, master gain, 3-band limiter
    Deck.cpp/.h            one turntable: decode, transport, cue, nudge, EQ, gain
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
    AudioFile.cpp          decode via ffmpeg CLI (popen), peak computation
  sinks/
    SdlSink.cpp            SDL audio output (ALSA on device)
  ui/
    App.cpp/.h             event loop, input (SDL controller + keyboard), browser
    View.cpp/.h            drawing: waveform, watch bar, decks, faders, browser
    Layout.cpp/.h          geometry (Rect, DeckLayout, Layout)
    TextRenderer.cpp/.h    DSEG7/DSEG14/PressStart2P text with ink metrics
    Font.h                 bitmap fallback font
    Theme.h                palette + 640x480
third_party/kissfft/       bundled FFT used by the BPM detector
assets/fonts/              DSEG7, DSEG14, PressStart2P (+ licenses)
assets/music/              tracks (browser scans here; recursive)
```

### Audio chain

`ffmpeg` → f32 stereo @48 kHz (`AudioFile`) → waveform peaks → background BPM/beat
analysis (`BrickBpm`) → playback:
- unsynced (tempo ≈ 1.0) uses a **direct read** at the effective rate (1× or a small
  nudge bend) — cheap and click-free;
- synced/keylock uses the **WSOLA `TimeStretcher`** (tempo changes without pitch shift).

Then per-deck EQ + gain, then `Engine` mixes both decks (equal-power crossfader, master
gain), applies the **three-band limiter**, and hands the buffer to `SdlSink`.

The limiter is zero-latency: two cascaded one-pole low-passes split low/mid/high, each
band has a linked-stereo peak limiter with its own release, and a final peak limiter
guarantees the output ceiling. The band sums reconstruct the input exactly when no
band is limiting.

### Performance notes

- EQ biquads run in float and the whole EQ/low-pass chain is bypassed when flat/open.
- Unity-rate playback uses a contiguous copy path with no interpolation and can skip
  the post gain stage entirely; tempo/sync uses the optimized WSOLA path.
- WSOLA precomputes the mono reference/search window once per grain instead of
  recomputing stereo mono sums for every candidate.
- The background analysis thread, track loader and `ffmpeg` decoder run at reduced
  priority so they cannot starve the audio callback.
- Output buffer defaults to **256 frames** (~5.3 ms at 48 kHz); override with
  `DJ_AUDIO_BUFFER=<frames>` if needed.
- `DJ_DEBUG_LOG=1` enables the old `dj_debug.log` telemetry (off by default).
- `--bench` renders both decks for a few seconds and prints ms/block and real-time
  percentage per path; useful on the device.

The UI never touches DSP: it reads `Engine::deck(i)` → `DeckSnapshot` and calls
`IAudioEngine` methods.

### Tempo / sync

`Engine::sync(to, from)` matches `to`'s effective BPM to `from`'s, folding by octaves
(×2 / ÷2) to the octave nearest `to`'s own BPM, so half/double-time detections still
match. Sync changes tempo only — it does not move the playhead. A newly loaded track
starts at its original speed (tempo reset to 1.0).

---

## Port layout (muOS)

The card layout used on the device:

```
<card>/ports/djdeck/              payload
    dj_deck.aarch64               cross-compiled binary
    libs.aarch64/                 optional bundled .so files
    assets/fonts/                 DSEG fonts (required)
    assets/music/                 tracks
    dj_deck.gptk                  legacy gamepad->keyboard map (unused: app reads SDL pad)
    port.json, gameinfo.xml
<card>/ROMS/Ports/DJDeck.sh       launcher (PortMaster-style)
```

The launcher sources PortMaster's `control.txt` / `device_info.txt`, exports
`SDL_GAMECONTROLLERCONFIG` (needed for SDL to recognise the pad as "Deeplay-keys"),
sets **`SDL_VIDEODRIVER=mali`** (muOS exposes only a "mali" SDL video driver; there is no
`/dev/dri` and no dummy driver), then runs the binary.

Runtime requirement: **`ffmpeg`** must be on the device (muOS ships `/usr/bin/ffmpeg`).
SSH for development: enable Secure Shell in muOS; `ssh root@muos.local` (password
`root`). The card's user partition is `/mnt/mmc`.

---

## Known limitations / notes

- Track decoding shells out to `ffmpeg`; no bundled decoder.
- Beat/BPM detection is the brick-cdj detector; occasional half/double-time is expected
  and compensated by octave folding on sync.
- UI layout below the watch bar is still being iterated on the device.
