/* FEZ's Lorenz attractor as a thing in the room: its orbit drawn in three dimensions to your upper left, the last dozen
   seconds of it as a trail that fades, the present as a bright point. You can take hold of it.

   What is drawn is what the synth's routes read: the registers LZX, LZY and LZZ, each one's full range (-32768..32767)
   filling one side of a cube, as the desktop's Lorenz page draws X against Z. FEZ scales each axis to fill its register,
   so the shape is close to the attractor's own. Lorenz's Z is up, the familiar butterfly. A frame stands in the plane
   where X crosses zero: that crossing fires LZTRIG's pulser, and the frame flashes when it does.

   The cube is turned to face where you stand, so the wings spread across your view rather than one behind the other.

   Hold a grip (squeeze) with the hand inside it, then move: up and down change LZRATE (how fast it runs), left and right
   (as you face it) LZRHO (its shape: about 28 is the butterfly; lower settles into a point, higher tangles). The change is relative to
   where you took hold, like turning a knob, and it writes the registers, so the panel's LORENZ page follows. */
#ifndef FEZXR_LORENZ_H
#define FEZXR_LORENZ_H

#include "fez.h"
#include "xr.h"
#include "scene.h"

#define LORENZ_TRAIL 1200              /* points kept: one a frame, about 13 s at 90 frames a second */

typedef struct {
  V3 centre;                           /* where the middle of the cube (every register 0) sits in the room */
  float half;                          /* half the cube's side, metres: a register at full scale reaches this far */
  V3 across, toward;                   /* the cube is turned to face where you stand: X runs along `across` (your right as
                                          you face it), Y along `toward` (at you), Z straight up */
  V3 trail[LORENZ_TRAIL];              /* a ring of positions in the room, oldest overwritten */
  int head, n;                         /* the next slot to write, and how many are filled */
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
/* Where the registers' values (LZX, LZY, LZZ) put the point in the room. */
V3 lorenz_place(const LorenzView *l, int x, int y, int z);

#endif
