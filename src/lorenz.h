/* FEZ's Lorenz attractor as a thing in the room: its orbit drawn in three dimensions to your upper left, the last
   dozen metres of it as a trail that fades, the present as a bright point, and a plate under it with LZRATE and LZRHO as
   the LORENZ page shows them. You can take hold of it.

   What is drawn is what the synth's routes read: the registers LZX, LZY and LZZ, each one's full range (-32768..32767)
   filling one side of a cube, as the desktop's Lorenz page draws X against Z. FEZ scales each axis to fill its register,
   so the shape is close to the attractor's own. Lorenz's Z is up, the familiar butterfly. A frame stands in the plane
   where X crosses zero: that crossing fires LZTRIG's pulser, and the frame flashes when it does.

   The trail is the whole path, not one point a frame. The synth runs a few ticks (5 ms each) between frames, and at a
   high LZRATE the orbit goes a long way in one; joining a frame's point to the next would cut corners. So each frame the
   view replays those ticks on a copy of the attractor, with FEZ's own fez_lz_advance, from where it was at the last
   look, and keeps a point every LORENZ_STEP along the way. The replay ends where the synth did (exactly, unless the
   matrix moved LZRATE in between; then the small difference is spread along the replay so it still joins up).

   The cube is turned to face where you stand, so the wings spread across your view rather than one behind the other.

   Hold a grip (squeeze) with the hand inside it, then move: up and down change LZRATE (how fast it runs), left and right
   (as you face it) LZRHO (its shape: about 28 is the butterfly; lower settles into a point, higher tangles). The change is relative to
   where you took hold, like turning a knob, and it writes the registers, so the panel's LORENZ page follows. */
#ifndef FEZXR_LORENZ_H
#define FEZXR_LORENZ_H

#include "fez.h"
#include "xr.h"
#include "scene.h"

#define LORENZ_TRAIL 3000              /* points kept ... */
#define LORENZ_STEP  0.004f            /* ... one each 4 mm along the path, so the trail is the last 12 m of it */

typedef struct {
  V3 centre;                           /* where the middle of the cube (every register 0) sits in the room */
  float half;                          /* half the cube's side, metres: a register at full scale reaches this far */
  V3 across, toward;                   /* the cube is turned to face where you stand: X runs along `across` (your right as
                                          you face it), Y along `toward` (at you), Z straight up */
  V3 trail[LORENZ_TRAIL];              /* a ring of positions in the room, oldest overwritten */
  int head, n;                         /* the next slot to write, and how many are filled */
  V3 now;                              /* the present (the trail's newest point can be up to LORENZ_STEP behind it) */
  double lx, ly, lz;                   /* the attractor itself at the last look (the synth's lz.x, y, z), and ... */
  unsigned long tick;                  /* ... the synth's tick count then, so the replay knows how many ticks to run */
  int seen;                            /* there was a last look */
  int rate, rho;                       /* LZRATE and LZRHO at the last look, for the plate (drawing never reads the synth) */
  int last_x;                          /* LZX at the last look, to see it cross zero */
  double flash_until;                  /* the zero plane is lit until then (ms, the caller's clock) */
  int hover[2];                        /* each hand is inside the grab box */
  int squeezing[2];                    /* each hand's grip is held (with a gap between taking hold and letting go) */
  int grab;                            /* the hand holding it (HAND_LEFT or HAND_RIGHT), or -1 */
  V3 grab_from;                        /* where that hand was when it took hold */
  int rate_from, rho_from;             /* LZRATE and LZRHO then */
} LorenzView;

void lorenz_init(LorenzView *l);
/* Each frame, with the synth locked: add the present to the trail, and let the hands take hold. now_ms: any steady clock. */
void lorenz_update(LorenzView *l, FezSynth *s, const XrHand hands[2], double now_ms);
void lorenz_draw(const LorenzView *l, Scene *sc, double now_ms);
/* The plate's two numbers as text: LZRATE ("8000 1.1/s": the register, then the attractor's time units a second) and
   LZRHO ("15291 28.0": the register, then rho), as the LORENZ page writes them. */
void lorenz_plate_text(const LorenzView *l, char rate[32], char rho[32]);
/* Where the registers' values (LZX, LZY, LZZ) put the point in the room. */
V3 lorenz_place(const LorenzView *l, float x, float y, float z);

#endif
