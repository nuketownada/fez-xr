# FEZ in VR

[FEZ](https://github.com/jonphilpott/fez), Jon Philpott's Forth-programmable synth, in a VR headset. This is the first
cut: the whole desktop FEZ on a panel floating in front of you, the controllers as FEZ's sticks and buttons, a
theremin to play with your hands, some of FEZ's devices as things in the room you can take hold of (swidgets: spatial
widgets), and the modulation matrix as patch cables on a rack. The target is the Valve Index on Linux through SteamVR; anything with an OpenXR
runtime should work.

The synth and its screens are FEZ's own code: Jon's repository as it is, nothing forked, built by `flake.nix` as a
library (`libfez.a`, `pkg-config fez`) and checked there with FEZ's own test suite. This repository adds only the
OpenXR front end.

## Running it

You need Nix (flakes), a Vulkan GPU, and an OpenXR runtime.

    nix run github:nuketownada/fez-xr      # start SteamVR first: it is the active OpenXR runtime once it has run

With no headset, `nix run github:nuketownada/fez-xr#sim -- --shot left.ppm` runs it on a simulated one and saves the
left eye's picture (see Testing). `nix build` leaves the program in `result/bin/fez-xr`; `nix flake check` builds
everything and runs FEZ's tests and ours.

To work on it:

    git clone https://github.com/nuketownada/fez-xr.git && cd fez-xr
    nix develop
    make run            # or make sim, make test

A window on the computer shows the same picture as the panel. **It has the keyboard**, so click it and every desktop
key works as in FEZ: the editor, Ctrl+Enter to apply, F1 for the help page, the KEYS piano, and the rest.

## Playing

| Control | What it does |
| --- | --- |
| Right trigger, held | the theremin plays: the right hand's distance from the antenna (the upright rod, to your right) is the pitch, nearer is higher, three octaves from an octave under STKROOT |
| Right hand height, trigger held | DRIVE (the mixer's overdrive), relative to where you pulled the trigger: higher is more, lower is less, the patch's own DRIVE back when you let go |
| Left hand height | the theremin's loudness: over the loop (the ring to your left) is louder, down at it is silent |
| Left trigger | how strongly the pitch is pulled to the notes of the STICKS scale (STKTYPE, STKSCALE): let go for every pitch in between, squeeze for the notes |
| Thumbsticks | pots MP0..MP3, as the handheld's sticks: centred at rest, so a route swings its register around where the patch set it |
| Right A, B; left A, B | fire pulsers P0, P1, P2, P3 (Touch: A B on the right, X Y on the left) |
| A grip, held inside the Lorenz cube | take hold of the attractor: move up and down for LZRATE (speed), left and right for LZRHO (shape; about 28 is the butterfly). Relative to where you took hold, like a knob |
| A grip on a cell of the drum's bottom (gold) row | flip that cell (CAROW) |
| A grip on a rule tile | flip that bit of CARULE |
| A grip on the drum, turned | the cell that comes round to face you is the watched one (CATAP) |
| A quick grip on the drum, not turned | run one generation (CASTEP), as Space does on the CELLULAR page |
| A grip on a free jack of the rack | a new cable out of it, its other end in your hand: let go at a free jack it can go into to plug it in, anywhere else to drop it |
| A grip on a plug, pulled away | unplug it (the route goes) and carry it to another jack |
| A grip on a block's tile of the board | choose that block: the board shows its code, and FEZ's editor has it too |
| A grip on a pulser's tile (P0 to P3) | that pulser runs the chosen block, or no longer does |
| A trigger at a plug with a weight, hand moved left or right | the route's weight, until you let go of the trigger: right more, left less, from where the trigger was pulled (20 cm is 0 to either end, with a 5 mm detent at 0). The theremin does not hear a trigger the rack is using |

**The sky**: `nix run` puts a 360 degree picture round the room, a desert under the Milky Way for now. `-- --sky picture.png` has
another: an equirectangular PNG, twice as wide as high (8192 x 4096 is as sharp as the Index shows), its middle straight ahead.
`-- --sky-light 0.5` is brighter (0 to 1, usually 0.3: FEZ's colours are made for black), and `-- --sky none` is the dark.

**The block board** is straight ahead: the chosen block's code, the sixteen blocks as tiles along the bottom, marked as the
grid over FEZ's editor is (amber chosen, magenta as it runs, red halted), and the four pulsers that can run it. FEZ's own
screens are to your right, past the drum.

**FEZ by voice**: `nix run github:nuketownada/fez-xr#talk` (with `-- --mic Valve` for a microphone other than the default).
Say what you want to hear, see on the board what would change in the patch, and say yes or no. Nothing changes until you say
yes. It can change anything a patch holds, all at once: registers, routes, pulsers, and the code in any of the blocks. So
"four on the floor kick at 138" works from a blank patch: it writes the block, wires it and turns the pulser on. It is all on
the left hand:

| Left hand, with `#talk` | What it does |
| --- | --- |
| Upper button (B; Touch: Y), held | listen while you say what you want ("add a lead on the mod voice", "make it darker"); with changes on show, say what to change in them. The whole patch goes with it, so "the counter" or "twice as fast" needs no explaining |
| Lower button (A; Touch: X), with changes on show | yes: they go in, all together, while it plays |
| Upper button, a tap | no: drop the changes, or drop a request asked by mistake while it is worked on. With nothing on show: offer to put back what the last yes changed |

On the board, settings that change are cyan ("CUTOFF 12000 > 7000"), new lines of code green, and what goes red. "This" means
the block chosen on the board; after a yes that only changed others, the board goes to the first of them. Putting back undoes
the settings and the code, but not what the new code wrote to other registers while it ran.

The upper button does not fire P3 then, and the lower one fires P2 except when it says yes. Your voice becomes words on this
computer (whisper.cpp); the words, the patch and FEZ's manual go to Anthropic's API, where Claude Opus writes the changes
(a few cents a request, or about 50 for the first and after five quiet minutes), so it needs a key: `ANTHROPIC_API_KEY`, or a
profile from `ant auth login`. How well it works, and how that was tested, is in `blocks/README.md`. Without `#talk`, fez-xr
opens no microphone and talks to nothing.

whisper.cpp hears on the processor unless told otherwise. `#talk-cuda` hears on an NVIDIA card instead, with the better
model, small.en (Josh, 14 Dec 2026); it is compiled on the machine the first time, since nixpkgs' binary cache has no CUDA,
and that takes a while. The `talk` package has the choice as an option, `whisperBackend`: `"cpu"` (the default), `"cuda"`,
`"vulkan"` or `"rocm"`, for example `fez-xr.packages.x86_64-linux.talk.override { whisperBackend = "vulkan"; }` in a NixOS
configuration. Another option, `whisperModel`, is Whisper's model: `"base.en"` (the default) or `"small.en"`, which hears
better and on a graphics card is nearly as quick. Whisper runs as a server for as long as `#talk` does, on this computer
only, so the model is loaded once.

**The Lorenz attractor** floats to your upper left: FEZ's Lorenz device drawn in three dimensions, the last dozen
metres of its orbit as a trail fading up to cyan, the present as a gold point. It shows the registers the matrix reads
(LZX, LZY, LZZ, each one's range filling the cube; Lorenz's Z is up), turned so the two wings spread across your view.
The line between the wings is the plane where X crosses zero: when LZTRIG names a pulser, it flashes magenta each time
the crossing fires it. The cube's edges show when a hand can take hold (dim) and while one holds it (gold). A plate
under it shows RATE and RHO as the LORENZ page does (the register, then the speed in the attractor's time units a
second, or rho), the numbers gold while you hold it.

The trail is the whole path, however fast it runs: the synth ticks a few times between frames, so each frame the view
replays those ticks on a copy of the attractor with FEZ's own `fez_lz_advance`, from where it was at the last look,
and keeps a point every 4 mm along the way. The replay lands exactly where the synth did.

**The cellular automaton** is a drum to your right. FEZ's 16 cells are a ring (cell 15's neighbour is cell 0), so here
they run round the drum: the present row along the bottom in gold, the generations before it stacked above, fading, as
the CELLULAR page scrolls. The watched cell (CATAP) faces you, its column shaded; it flashes magenta when a cell is born
there and fires CATRIG's pulser. In front of it, eight rule tiles: each shows three neighbours as they look on the drum
and, beneath, what they make (gold: alive). As on FEZ's page, cell 0 is at the left and a cell's lower-numbered
neighbour is on its left, the one the rule calls left, so the tiles read as Wolfram's numbering: Rule 30 looks as it
does in the textbooks. A plate under the
tiles shows RULE, TAP, the live cells and the pulser. The blank patch never steps the automaton (a block writing
CASTEP does that; Rule 30 Rain is an example), but a quick grip on the drum steps it once.

**The patch rack** is under the panel at about waist height, tilted toward you: FEZ's modulation matrix as patch
cables. Each module is one of FEZ's register groups, named as FEZ names it, with a jack for each of its matrix sources
(outputs, in cyan on a dark backing) and each of its parameters (inputs, in white): LORENZ, LFO ENVELOPE NOISE and POTS on
the left, VOICE and MIXER on the right. In the middle are three of our own: a MULT (one source to up to four places) and
two MIXes (up to four sources into one destination, each with its own weight). A jack takes one cable, as a real one
does, so a second source into CUTOFF goes through a MIX.

A cable from a source to a destination is a route in FEZ's matrix. Its weight sits on the plug where it goes in (into
the destination, or into a MIX): pull the trigger with the controller at that plug and move your hand right for more or
left for less, and a ring round it shows the weight, magenta for more and red for less, as on FEZ's MATRIX page. Only
left and right along the rack count, and 20 cm takes it from 0 to either end, so the whole range is one sweep of the
arm. The grip moves cables; the trigger sets weights. Each cable is lit by what it carries, green for more and red
for less, as the page's NOW column. A new cable's weight is 0, as a new route on the MATRIX page is. The hands feel it:
a small pulse when a hand comes to a jack it can take hold of, a tick every eighth of the weight's range, a firmer one
at 0, one as a plug goes in or comes out, and a long strong one when the rack refuses a plug (the same source into one
destination twice, which FEZ keeps as one route, or a seventeenth route).

The rack keeps no routes of its own: what plays is FEZ's list, and the MATRIX page shows the same routes. Routes made
some other way (a patch loaded, the word ROUTE, the MATRIX page) are given cables, through a free MULT or MIX when their
jacks are taken; one the rack cannot show (TM's, say, which has no module yet) is counted as not shown on the plate over
the rack's right end, beside the number of routes in use. The rack is fixed for now; a drawer of modules to choose from
is the next step. Where its cables go is not saved: a loaded patch is laid out afresh.

**The scope** is a half circle around you, 2.5 m away: from beside your left ear, up over the panel in front, to
beside your right. It's tipped 20 degrees, so its ends are a little above eye height and its middle rises to about
1.1 m, the lanes reaching about 1.45 m, facing down at you. Along it runs what FEZ's SCOPE tab shows: 21 ms of the output from a
rising zero crossing in the left channel (so a steady tone holds still), left in green above, right in cyan below, each
with a zero line, tall enough that full-scale waves nearly meet, time running from your left to your right. A plate at the front gives the window and the peak.

The theremin writes PITCH (with no new attack) and LPG while the right trigger is held, and sets LPG back to 0 when
you let go, so a patch with LPG at 0 is silent between phrases. Ticks on the level line from the antenna toward your
right hand mark every semitone (about 1.6 cm apart), taller and gold at each octave of STKROOT.

The right hand's height is DRIVE, like a knob: wherever you pull the trigger is the patch's own DRIVE, and 30 cm higher
than that is all of it (lower, none). The first 3 cm either way do nothing, so a hand that drifts while it plays leaves
it alone, and DRIVE follows the hand with a short slew (60 ms). A grey collar on the antenna marks where you took hold
and the dead zone; a gold one at your hand's height brightens with DRIVE. Letting go puts the patch's DRIVE back. This
is meant to move to a pot (MP5 and up) once there is a patch UI, so the patch decides what the height does. What it plays is the glide (`src/glide.c`: register
writes, and an optional pull toward the scale); `src/theremin.c` is only where the antenna and the loop are.

## Without a headset

`make sim` runs the program on Monado with the null compositor and a simulated headset: no headset, no screen, no
sound card. Pretend hands hold still and play the theremin; after a second the left eye's view is saved as
`sim-left-eye.ppm` and the synth's PITCH and LPG are printed. With the hands 10 cm from the antenna and 20 cm over the
loop at half pull, it prints `PITCH 20598 LPG 18724`. `SIM_HANDS=0 ./tools/sim.sh ./fez-xr --shot x.ppm` runs it with
no hands (`PITCH 15360 LPG 0`: nothing touched). `--seconds S` takes the shot after S seconds instead, and
`--look X,Y,Z` turns the eye to a point of the room first: `--seconds 15 --look -1,0.15,-0.7` shows the Lorenz cube,
`--look 0.85,0,-0.5` the drum, `--look 0,-0.62,-0.65` the patch rack.

## How it is put together

    src/xr.c        OpenXR: the session, the eyes' swapchains, the frame loop, the controllers (actions and bindings for
                    Index, Touch and the plain profile) and their haptics
    src/scene.c     drawing with SDL's GPU API: the pictures on panels (FEZ's screens, the board), coloured boxes for the rest
    src/glide.c     any pitch and loudness from register writes, with a pull toward the STICKS scale
    src/theremin.c  the theremin's geometry, into the glide
    src/lorenz.c    the Lorenz attractor in the room, and taking hold of it
    src/cellular.c  the cellular automaton's drum, its rule tiles, and turning it
    src/scope_arc.c the output waveform on a half circle around you, as FEZ's SCOPE tab draws it
    src/rack.c      the patch rack: FEZ's modulation matrix as cables, plugging them, setting their weights, and the hands' pulses
    src/board.c     the block board: choosing a block, and the pulsers that run it
    src/talk.c      `--talk`: FEZ by voice, the buttons, what would change on the board, and the helper (blocks/helper.py)
    src/changes.c   changes to a patch as text: reading, checking, putting them in while it plays, and taking them back
    src/text.c      text in rows, for the pages drawn on the panels
    src/speech.c    `--record`: recording speech while FEZ plays, to test speech recognition with (blocks/README.md)
    src/main.c      the synth, its screens, the sound, the keyboard, and the frame loop
    shaders/        the shaders, the scene's and the sky's (GLSL, compiled to SPIR-V by the Makefile)
    test/           the glide's, the theremin's, the Lorenz view's, the drum's, the scope arc's, the rack's, the board's, the speech recorder's, the changes' and the voice's tests (FEZ's own run when the flake builds it)
    tools/sim.sh    Monado with no headset, for tests
    blocks/         FEZ by voice: the helper that hears and writes the changes, and the test bench for it (blocks/README.md)

**Which FEZ**: `flake.lock` pins a commit of github.com/jonphilpott/fez. `nix flake update fez-src` moves it to Jon's
latest. To try a FEZ change you have not pushed, `nix develop --override-input fez-src path:../fez` builds against a
local checkout. While an experiment needs something FEZ does not have yet, the change is kept in `fez-patches/` as a
patch the flake applies to FEZ before building it, on its way to Jon as a pull request (see `fez-patches/README.md`); a
patched FEZ calls itself `0.6.1+3` and so on (FEZ 0.6.1 with three patches). There are none at the moment.

SDL's OpenXR support is on SDL's main branch and ships with SDL 3.6; until then `flake.nix` pins one commit of it and
builds it with OpenXR on. The code follows FEZ's own style: plain C99, comments that teach, nothing clever.

## Not yet

- Seeing your hands' controllers properly: they are small see-through blocks for now.
- Moving the panel; pointing at it to press its keys (the keyboard does it all for now).
- A drawer of modules for the rack, to choose what is on it; jacks for the sources with no module yet (CV, SLEW,
  CELLULAR's CADENS, SEQUENCER, TURING, KEYBOARD); a readout of each destination's value.
- Pulses in the hands for the Lorenz cube and the drum, as the rack has.
- Strikes timed by deceleration, the trombone.
- Turning pulsers on and off, and setting their rates, from the board by hand (the voice can); running a block once.
- Loading and saving patches by voice.
- A standalone headset build (Quest, Frame). The code is portable C and OpenXR; the packaging is the work.

The sky is Rogland Clear Night from Poly Haven (polyhaven.com), CC0.

Co-authored by Ada and Joshua Perry.
