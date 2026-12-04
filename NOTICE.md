# Third-party notices

DJ Deck is MIT licensed (see `LICENSE`). It uses or builds on the following
third-party components and assets.

## SDL2 and SDL2_ttf

Licensed under the zlib licence. Not vendored in the source repository; release
packages bundle the aarch64 SDL2/SDL2_ttf shared libraries in `libs.aarch64/` for
convenience.

- https://github.com/libsdl-org/SDL
- https://github.com/libsdl-org/SDL_ttf

## kissfft

Bundled in `third_party/kissfft/`. BSD-3-Clause, Copyright (c) 2003-2010 Mark
Borgerding. See `third_party/kissfft/COPYING`.

## DSEG fonts

`assets/fonts/DSEG7Classic-Bold.ttf` and `assets/fonts/DSEG14Classic-Bold.ttf`.
Copyright (c) 2020, keshikan (https://www.keshikan.net), with Reserved Font Name
"DSEG". Licensed under the SIL Open Font License, Version 1.1. See
`assets/fonts/DSEG-LICENSE.txt`.

## Press Start 2P

`assets/fonts/PressStart2P-Regular.ttf`. Copyright 2012 The Press Start 2P
Project Authors (cody@zone38.net), with Reserved Font Name "Press Start 2P".
Licensed under the SIL Open Font License, Version 1.1. See
`assets/fonts/PressStart2P-OFL.txt`.

## Inspiration

The scratch pad's gesture model (a time-map for record displacement plus a
separate volume curve for crossfader cuts) was informed by:

- fynv/Scratcher (GPL-2.0): https://github.com/fynv/Scratcher
- Galactable/cut (CC0-1.0): https://github.com/Galactable/cut

The dub siren was informed by:

- ChrisBall/Dub-Siren-Files: https://github.com/ChrisBall/Dub-Siren-Files
- lonesoulsurfer/Medusa Sound Effects Modular Synth (MIT):
  https://github.com/lonesoulsurfer/Medusa_Sound_Effects_Modular_Synth

No source code from those projects is included here; only the general design
was used, and all scratch gestures and the dub siren implementation in this
project are original.
