# FEZ in VR (C99, SDL3 GPU + OpenXR)

FEZ (github.com/jonphilpott/fez) is Jon Philpott's Forth-programmable virtual analog synth: a register synth with a
token VM, a west-coast voice, pulsers, a modulation matrix and virtual devices (cellular automaton, Lorenz attractor,
Turing machine and others). This repository puts it in a VR headset: FEZ's whole desktop UI on a panel, the
controllers as its sticks and buttons, and some of its devices as things in the room you can take hold of. The README
covers running it, the controls and the layout of the code; read it first.

**Requirement: the code must be easily maintainable by humans, not just by agents.** This is FEZ's rule, and this
repository keeps it:

- Plain, boring, well-commented code. No clever tricks. If something needs explaining, simplify it.
- Comments teach a junior developer new to C, DSP, 3D graphics and OpenXR: the why and the how, not just the what.
  Long functions are split into numbered steps (`/* 1) ... */`, `/* 2) ... */`), as `cellular_update` is.
- One definition of each thing. If two places compute the same angle, colour or constant, make it one function or
  one `#define` (e.g. `cell_angle` in cellular.c). Colours come from FEZ's own `palette.h` (`scene_ink(COL_...)`), not new hues.
- Minimal libraries: plain C99, SDL3 (its GPU API and its OpenXR support), the OpenXR loader, and FEZ. Nothing else
  without a good reason.
- Write in plain sentences, in British spelling as FEZ does (colour, centre, neighbour, metres).

## FEZ is upstream, not ours

- FEZ comes in as a flake input (`fez-src`, `flake = false`), built by `flake.nix` as `libfez.a` with
  `pkg-config fez`, and checked with FEZ's own tests. It is Jon's repository: **never fork it or copy its code here.**
  If fez-xr needs something FEZ lacks or does wrong, it is a change for Jon's repository.
- While an experiment needs such a change before Jon has it, it lives in `fez-patches/` as a patch the flake applies
  (see `fez-patches/README.md`; Josh, 6 Dec 2026). Each patch is one change written as FEZ is written, with a test in
  FEZ's `test/`, ready to send to Jon as a pull request unchanged once the experiment justifies it, and deleted here
  once his FEZ has it. Keep the list short: a patch is a public function or a fix, never fez-xr's own features.
- `nix flake update fez-src` moves to Jon's latest. After an update, read what changed upstream, not just whether it
  builds: a change to how FEZ draws or names something may mean fez-xr must follow it (e.g. FEZ 0.5.22 drew CELLULAR's
  cell 0 on the left, and the drum turned round to match).
- Use FEZ's own functions instead of reimplementing them: register reads and writes through `fez_reg_read` and
  `fez_reg_write` with `REG_` names (never a bare address), the Lorenz trail through `fez_lz_advance`, notes and pulsers
  through FEZ's API.
- **What's in the room agrees with FEZ's own screens.** A device drawn in 3D reads the same way as its page in FEZ
  (orientation, which end is cell 0, colours from FEZ's palette, the same names and units on the plates), so someone
  who knows one knows the other.

## Build and test

    nix develop                       # FEZ, SDL3 with OpenXR, the loader, glslangValidator, Monado
    make test                         # our tests, against a real FEZ synth (no headset or GPU needed)
    make sim                          # Monado's simulated headset: saves sim-left-eye.ppm, prints PITCH and LPG
    nix flake check                   # builds FEZ, runs FEZ's tests, builds fez-xr and runs ours; must end "all checks passed!"
    nix develop --override-input fez-src path:../fez   # against an unpushed local FEZ checkout

Compile with `-ffp-contract=off` (the Makefile and the flake do), as FEZ does: fused multiply-add changes the Lorenz
attractor and the filters between machines, and the trail's replay must land exactly where the synth did.

A behaviour you add gets a test in `test/` against a real `FezSynth`, as the glide, Lorenz and drum tests do: drive
pretend hands (`XrHand`) through `*_update` and check the registers. Drawing is not tested. Check it with `make sim`
and `--look X,Y,Z` (see the README), and look at the picture.

## Working together: through git, not the filesystem

People work with this repository through git, mostly not through a shared checkout: Josh tries a change with
`nix run github:nuketownada/fez-xr` on the machine with the headset, and FEZ comes from Jon's GitHub, not from a
directory beside this one. So:

- A change isn't in anyone's hands until it is committed and pushed. Say which commit it is, and whether it's pushed.
- Don't point people at files in a working tree ("try ./fez-xr", "see build/..."), and don't rely on files outside the
  repository (`../fez`, a scratch directory). If something matters, it goes in the repository.
- Flakes see only what git tracks: a new file must be `git add`ed (or `git add -N`) before `nix build` or
  `nix flake check` will find it, or the check fails with "No rule to make target".

## Being honest about what has been tried

The tests and the simulated headset check logic and geometry, not how it feels in a headset or how it sounds. Say
plainly what was checked and how: in the tests, in the sim picture, or for real on a headset (and which one). Don't
call a feel or a sound right until a person has tried it. When something is tried on real hardware, or Jon or Josh
decides something, note it with the date and who, as FEZ's CLAUDE.md does: "(Josh, 5 Dec 2026)".

## Things that are true and easy to get wrong

- SDL's OpenXR support is not in a release yet (it ships with SDL 3.6). `flake.nix` pins a commit of SDL's main branch
  (`sdl-src`) and builds it with `SDL_GPU_OPENXR` on. Moving that pin can break the API.
- The theremin writes PITCH (with no new attack), LPG and DRIVE only while the right trigger is held. On release LPG
  goes to 0 (a patch with LPG 0 is silent between phrases, by design) and DRIVE goes back to the patch's. DRIVE on the
  hand's height is direct for now; it should become a pot the patch routes once there is a patch UI (Josh, 5 Dec 2026).
- The cellular drum: cell TAP faces you, TAP+1 is to its right (FEZ's page draws cell 0 at the left, and its rule calls
  cell i - 1 the left neighbour), so tile k shows rule bit 7 - k, Wolfram's numbering as printed.
- Distances in the room are metres in OpenXR's local space, the origin where the head started, -Z ahead, +Y up.
- A swidget (spatial widget) is a device as a thing in the room you take hold of: the Lorenz cube, the drum, the block board.
- The patch rack (rack.c) is the matrix's only UI in the room, rather than wiring between swidgets, which would be a
  rat's nest; fan-in through a MIX and fan-out through a MULT, one cable per jack, rather than stacking plugs; the
  weight set by turning the plug; pulses in the hands (Josh, 6 Dec 2026). After trying it, Josh found the dead zone far
  too big and holding a plug to move it and to turn it at once confusing, so the trigger turns a weight and the grip
  only moves cables, the detent is 2 degrees (it was 8), and the turn is measured about the controller's own pointing
  axis rather than the faceplate's (Josh, 6 Dec 2026). Then, so that a big change needs no letting go and turning again
  (ratcheting), the weight is set by moving the hand left and right along the rack from where the trigger was pulled,
  not by turning: 20 cm from 0 to either end, a 5 mm detent at 0 (Josh, 6 Dec 2026). The rack runs before the theremin each frame, and a trigger the
  rack is using is kept from it (`rack_uses_trigger`), since the right trigger also plays the theremin. It keeps no routes of its own: every change
  goes straight to FEZ, and when FEZ's list changes some other way the rack follows it (`follow_fez`). A MULT takes only
  a source and a MIX goes only to a destination, so every route has exactly one weight, on one plug. Its modules and
  jacks come from FEZ's tables (REG_GROUPS, SRC_TABLE, PARAM_TABLE); the faceplate is a picture drawn with FEZ's gfx.c,
  and a jack's place in the room comes from its place on the picture (`face_point`). Fixed for now; a drawer of
  modules next.
- The block board (board.c) is ahead and FEZ's own screens are at the right, past the drum, since the things in the room are
  slowly replacing them; choosing a block must not need the keyboard (Josh, 6 Dec 2026). There is one chosen block, the
  editor's (`desk.ed.blk`): the board changes it with the editor's own key, and it is "this" to the voice.
- FEZ by voice (`--talk`, talk.c): the player says what they want to hear, never the code word by word, and speech becomes
  text on this machine, never through a hosted service (Josh, 6 Dec 2026). fez-xr's C has no speech recognition, network or key:
  a helper (`blocks/helper.py`) does that, over pipes, and only `nix run .#talk` brings it, Python and Whisper. The whole patch
  goes with each request (`patchfile_write`), so the player need not explain it, and the answer is changes to the whole patch
  (Josh, 7 Dec 2026): only the lines that are to be different, in the patch file's own form, with `remove` lines of ours. They are
  put in while it plays (changes.c), never by loading a patch, which would reset the machine and undo what the hands moved
  meanwhile. They are tried twice (the helper plays them with `fez-play`, talk.c reads them again), all go in or none, and
  nothing reaches the synth until the player says yes. What became of the last few requests (yes or no, and what was there
  before) goes with each, so that a correction can be understood (Josh, 9 Dec 2026). It is on the left hand so that the right
  goes on playing.
