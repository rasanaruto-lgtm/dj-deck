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
- **Tempo sync** with CDJ-style **jog nudge**. Tiny drift/nudges use smooth
  varispeed; real tempo changes use the **SoundTouch** keylock engine (the
  low-power engine Mixxx ships as its fallback; QuickSeek on, pitch preserved).
  On the RG35XX H SoundTouch has ~3x real-time headroom; Rubber Band's Faster
  engine measured ~1.4x per deck and caused audio-callback underruns here.
  Loops and slips map the source through the keylock when keylocked, so
  they keep the same pitch; at 1x they use the direct read for exact timing.
- Background **beat analysis** (BPM + beat/downbeat grid) from a bundled port of
  brick-cdj's detector with kissfft.
- Per-deck **low/mid/high EQ**, a **bipolar low-pass/high-pass filter** with a
  **tempo-synced delay** and **reverb**, and a **bipolar volume fader**.
- **Scratch pad**: one grid block is a performance pad. In control mode a stick
  flick fires a short, BPM-synced scratch, with a different motion per direction.
  The gesture reads around the playhead and cuts back to it, so the track stays
  exactly in time.
- **Dub siren** (master voice, controlled from deck A's pad): a classic dub
  siren with a sine LFO pitch wobble, warm low-pass, tape echo and a high-passed stereo reverb.
  Hold the stick to sweep pitch or LFO speed; hold length and flick
  strength shape it. See [Controls](#controls).
- **Break pad** (deck B): hold **R3** on the block right of HIGH to loop a
  random jungle break from `assets/breaks`, tempo-matched to the last deck
  that started playing. BPM comes from the filename or parent folder; WAVs are
  decoded natively and one is pre-decoded in the background, so pressing R3 is
  instant. Playback is varispeed (pitch follows, like pitching a break).
- **Dub delay + reverb** live in the centre filter pad: **up = tempo-synced
  delay** (dotted eighth), **down = reverb**; combine with the filter by holding
  a diagonal. Both are additive sends with the same **L3/R3** latch. The
  bottom-middle block is free.
- **Dub siren and break pad follow the loudest deck fader** (at least unity), so
  they stay audible and never sit quieter than the track.
- **Folder browser**: browse the music folder tree; the top **.. BACK** row
  (or **L1**) goes up, **A/B** opens a folder or loads a file. Files show BPM on
  the left; **X** sorts name/BPM, **Y** analyzes missing BPMs in the background
  (22.05 kHz, 45 s segments, 3 workers) with progress and cancel.
- **CUE** audition, **PLAY**, **SYNC** with octave folding (e.g. 70 -> 140 to
  match the other deck), and a recursive **track browser**.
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
    dj_deck.aarch64          # binary (or dj_deck.armhf)
    libs.aarch64/            # optional bundled SDL2/SDL2_ttf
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
| L1 | Deck A loop start; in the browser = go up a folder |
| L2 | Deck A loop end / leave loop |
| R2 | Deck B loop start (inner shoulder) |
| R1 | Deck B loop end / leave loop (outer shoulder) |
| SELECT + L1/L2 | Scrub deck A forward / back |
| SELECT + R2/R1 | Scrub deck B forward / back |
| D-pad Left | Mute/unmute deck A |
| Y | Mute/unmute deck B |
| SELECT + START | Tap: open / close the track browser; hold ~1.2 s: quit |
| START | Hold = alt mode (shoulders trim BPM) |
| MENU | Quit |
| Left stick | Deck A: move the grid cursor, or adjust the active block |
| Right stick | Deck B: move the grid cursor, or adjust the active block |
| L3 | Deck A: toggle cursor / control mode (on FILTER with the stick held: latch it) |
| R3 | Deck B: toggle cursor / control mode; on **BREAKS**: hold = play the break |

Each deck is a 3x3 grid: left column HIGH / MID / LOW, centre FILTER, right
column the volume fader (spanning two rows), plus a **SCRATCH** pad in the
bottom-right cell. The centre **FILTER** block also holds the dub delay (up) and
reverb (down). The bottom-middle block is the **SLIP** roll. Deck A also has a
**DUB** pad in the block to the right of HIGH; deck B's block to the right of
HIGH is the **BREAKS** pad.

In **cursor mode** the current block has a thick black outline and the stick
moves the highlight. **Hold L3/R3** to control the highlighted block: it inverts
to black/bright green and the stick adjusts it. Release L3/R3 to stop controlling
it (the value stays). A **quick tap of L3/R3 with the stick centred zeroes that
block**: EQ → 0 dB, FILTER → filter/delay/reverb off, fader → 0, dub/break/slip
→ off. The **FILTER** block can also be **locked**: a quick double-tap of L3/R3
lights the padlock; a single tap zeroes it; hold and move to take control back.

**Filter / dub FX (centre block, both decks):** the stick is absolute —
**left/right = low-pass / high-pass**, **up = tempo-synced delay** (dotted
eighth, quarter on the right channel), **down = reverb**. Centre is dry/open; a
diagonal combines filter with delay or reverb. While holding a direction, click
**L3/R3** to latch the whole state and leave control mode; a padlock shows on the
block. The fully closed low-pass and high-pass keep the track audible (a little
resonance, gentler cutoff) instead of sounding muted.

**Loops:** tap **L1** / **R2** at the playhead to set a loop start (exactly
there — no beat-grid snap); tap **L2** / **R1** to close it. Only the length is
quantised, to the nearest normal division — **1/8, 1/4, 1/2, 1, 2, 3 or 4
beats**; tap the same end button again to leave the loop.
The looped section of the deck waveform is shown **inverted** (green background
becomes black, the black waveform becomes green), so you can see exactly what is
looping. The physical right buttons are ordered **L1 L2 R2 R1** left-to-right.
Deck B mirrors deck A: **L1's function (loop start, scrub forward, BPM +, page)
is on R2** (the inner shoulder) and **L2's function (loop end/exit, scrub back,
BPM −) is on R1** (the outer shoulder).

**Slip roll (bottom-middle block, both decks):** hold **L3/R3** and push the
stick to roll the audio **without moving the live playhead**: **up = 1/8 beat,
left = 1/4, down = 1/2, right = 1**. It keeps rolling while the button is held
and the playhead keeps running underneath; release L3/R3 and playback jumps to
where the track would be — the position is never lost.

**Scrub:** hold **SELECT** and use **L1/L2** for deck A or **R2/R1** for deck B
(the plain shoulders are loops now).

**Track browser:** hold **SELECT** and press **START** (either order) to open or
close it — a quick tap. Keeping both held for ~1.2 s quits the port. It opens in the last folder used (the music root initially). Folders
are listed first, then tracks; a **.. BACK** row at the top (also **L1**) goes up
a folder; **R2** jumps a page. **A/B** opens the highlighted folder or loads the
highlighted track into deck A/B.

Files show the BPM on the left. **X** toggles the sort between name and BPM;
**Y** analyzes every track that does not have a BPM yet, in the background at
22.05 kHz over the first 45 s with 3 parallel workers (the header shows
progress; press **Y** again to cancel). Analysis is independent of playback, so
pause the decks for the fastest scan.

Each result is cached per track in `/mnt/mmc/djdeck_cache`, **outside the port
folder**, so it survives app updates and browser open/close. The browser and
deck loads reuse the same cache: an already-analyzed track is never re-analyzed
when loaded on a deck (the deck still has to decode the audio for playback, but
skips the BPM analysis). The old `assets/music/.bpm_cache.tsv` is migrated
automatically. Delete the cache directory to force a full re-analysis.

**Scratch pad (bottom-right block):** move the cursor onto **SCR**, hold
**L3/R3** and flick the stick once per scratch (release after the flick):

| Flick | Gesture |
| --- | --- |
| Up | Baby: backswing, slow forward, quick back |
| Down | Chirp: forward open, backstroke cut |
| Left | Reverse baby (back first) |
| Right | Flare: one punchy forward push |

The gesture is one beat at the current effective BPM. It plays the good scratch
motion, then cuts back to the live playhead under the fader, so the track keeps
playing exactly in time.

**Break pad (deck B, block right of HIGH):** select **BREAKS** and hold **R3**
to loop a random file from `assets/breaks`; release to stop. The BPM is read
from the filename or the parent folder (e.g. `Drum Loops/Apache 165.5/...`);
170 is the fallback. It beatmatches to the **last deck that started playing** (or the
other deck if that one is stopped, then 170), and keeps following it while held;
the pad shows the matched tempo. WAV breaks are decoded by a small native reader
and one is prepared in the background, so R3 is instant and the UI does not
freeze. Playback is varispeed, so the pitch follows like pitching a break. It
plays on the master bus, independent of deck B.

**Dub siren (deck A, block right of HIGH):** move the cursor onto **DUB** and
hold **L3**. Hold the stick:

| Hold | Effect |
| --- | --- |
| Up | Glide the base pitch up (longer hold = higher) |
| Down | Glide the base pitch down (longer hold = lower) |
| Left | Slow the LFO wobble (longer hold = slower) |
| Right | Speed the LFO wobble (longer hold = faster) |

The stick deflection (flick strength) sets the wobble depth and how fast the
held parameter moves. Release to gate it off; the tape echo and reverb tail ring
out. The siren is a master voice: the deck A fader and crossfader do not affect
it, only master gain and the limiter do. Deck B's equivalent block is still
free.

**Alt mode:** hold **START** and tap **L1/R2** to raise deck A/B BPM by 1, or
**L2/R1** to lower it by 1. A manual trim disengages tempo sync on that deck.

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

The launcher picks `dj_deck.$DEVICE_ARCH` (falling back to `dj_deck.aarch64`),
so an armhf build can be shipped as `dj_deck.armhf` alongside the aarch64 one
once tested.

### Packaging

```sh
SDL2_PREFIX=/path/to/sdk ./scripts/build.sh
ARCH=aarch64 LIBS_DIR=/path/to/sdk/lib ./scripts/package.sh
# -> dist/djdeck.zip
```

`scripts/package.sh` lays out the PortMaster zip (`DJDeck.sh` + `djdeck/`), can
bundle SDL libraries, and never includes any music.

## Architecture

```
src/
  main.cpp                 entry point
  core/
    Engine.cpp/.h          mixes two Decks, crossfader, master gain, limiter
    Deck.cpp/.h            one turntable: decode, transport, cue, nudge, EQ,
                           gain, scratch gestures, dub siren mix
    TimeStretcher.cpp/.h   SoundTouch keylock (QuickSeek; Mixxx fallback engine)
    DubSiren.cpp/.h        saw+sub siren, sine LFO, low-pass, tape echo, reverb
    Equalizer.h            per-deck low/mid/high + bipolar LP/HP filter
    ModFx.h                per-deck tempo-synced delay + reverb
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

- playback is a direct read at the effective rate (tempo, sync or nudge) with
  cubic interpolation, cheap, click-free and free of time-stretch artefacts;
  the pitch follows the speed like vinyl.

Then per-deck EQ + gain, then `Engine` mixes both decks (equal-power
crossfader, master gain), applies the three-band limiter, and hands the buffer
to `SdlSink`.

The scratch pad reads `nominal + offset(t)` with linear interpolation, where `offset` is a keyframed
time-map (smoothstep between control points) multiplied by a volume curve for
crossfader cuts. It fades and cuts back to the live playhead at the end, so the
track lands exactly where it would have. The scratch is mixed **after** the
deck EQ/filter stage, so filtering the track does not dull it; the deck volume
fader and crossfader still apply.

The dub siren is a separate voice generated in `DubSiren` and mixed on the
master bus, independent of deck A's fader and the crossfader. Master gain and
the limiter still apply. Its reverb send and echo send are high-passed so the
tail stays clear of low-end mud. The DUB pad is on deck A for now, and the siren keeps
playing even if deck A is paused or empty.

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
- The dub siren is on deck A only for now; deck B's matching block is free.
- The breaks pad is varispeed (pitch follows the tempo). Non-WAV breaks fall
  back to ffmpeg in the background. The device breaks folder was trimmed to the
  Programmed Loops set; the app loops whatever WAVs are left there.
- Small tempo drift/nudges are varispeed; larger changes use SoundTouch
  keylock. Loops/slips are source-mapped through the keylock when keylocked so
  they keep its pitch; at 1x they read directly. The audio buffer is 512
  frames to leave the keylock enough callback headroom (override with
  DJ_AUDIO_BUFFER).
- The browser analyze-all runs at 22.05 kHz over 45 s segments with 3 workers;
  a large library still takes a little while, but it is background and can be
  cancelled. The persistent per-track cache (BPM + grid) makes sorting and deck
  loads instant afterwards.
- Delay/reverb/filter share the centre pad; the bottom-middle block is the slip
  roll.
- Jungle breaks are not included in the repo/release; drop them in
  `assets/breaks` with the BPM in the filename.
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
- A matching deck B performance pad.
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
  (cut-fader gating).
- Dub siren inspired by [ChrisBall/Dub-Siren-Files](https://github.com/ChrisBall/Dub-Siren-Files)
  (main oscillator + LFO + tape echo) and
  [lonesoulsurfer/Medusa](https://github.com/lonesoulsurfer/Medusa_Sound_Effects_Modular_Synth)
  (MIT dub siren: pitch/LFO/depth/echo).
- No source code from those projects is included; all implementation here is
  original.

See [NOTICE.md](NOTICE.md) for details.
