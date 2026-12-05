/* FEZ's cellular automaton as a thing in the room: a drum to your right. Its 16 cells are a ring (in FEZ the row wraps
   round: cell 15's neighbour is cell 0), so here they are one: the present row runs round the bottom of the drum in gold,
   and the generations before it stack upward, fading, as the CELLULAR page's picture scrolls. The watched cell (CATAP)
   faces you, its column shaded, and the column flashes magenta when a cell is born there and fires CATRIG's pulser.

   What the hands do, all with the grip (the triggers are the theremin's):
     - squeeze on a cell of the present row: it flips (CAROW);
     - squeeze on one of the eight rule tiles in front of the drum: that bit of CARULE flips. Each tile is a pattern of
       three neighbours, as they look in the picture, with what it makes beneath;
     - take hold of the drum anywhere else and turn it: the cell that ends up facing you is the watched one (CATAP);
     - a quick squeeze on the drum, without turning it, runs one generation (CASTEP), as Space does on the page.
   A plate under it shows RULE, TAP, how many cells are alive and the pulser it fires. */
#ifndef FEZXR_CELLULAR_H
#define FEZXR_CELLULAR_H

#include "fez.h"
#include "xr.h"
#include "scene.h"

#define CELLULAR_ROWS 24                /* generations shown up the drum, the present at the bottom */

enum { CA_AT_NOTHING, CA_AT_TILE, CA_AT_CELL, CA_AT_DRUM };   /* what a hand is at */

typedef struct {
  V3 centre;                            /* the drum's axis at the height of the present row */
  float radius, row_h;                  /* metres */
  V3 toward, across;                    /* level: from the drum to where you stand, and your right as you face it */
  V3 tiles;                             /* the middle of the row of rule tiles */
  unsigned gen;                         /* the synth's generation count at the last look, and ... */
  int row;                              /* ... its row then, to see births at the watched cell */
  int seen;                             /* there was a last look */
  double flash_until;                   /* the watched column is lit until then (ms) */
  int squeezing[2];                     /* each grip is held (with a gap between taking hold and letting go) */
  int at[2], at_index[2];               /* what each hand is at (CA_AT_...), and which tile or cell */
  int grab;                             /* the hand turning the drum, or -1 */
  float grab_angle;                     /* the hand's angle round the axis at the last look while turning */
  float turned_by;                      /* cells turned since taking hold (not whole: the drum follows the hand) */
  int tap_from, turned;                 /* CATAP when it took hold; it has been turned at least half a cell */
  double grab_ms;                       /* when it took hold */
  int rule, tap, trig, alive;           /* the registers at the last look, for drawing */
} CellularView;

void cellular_init(CellularView *c);
/* Each frame, with the synth locked: births, and the hands. now_ms: any steady clock. */
void cellular_update(CellularView *c, FezSynth *s, const XrHand hands[2], double now_ms);
/* hist, n: the rows to stack, oldest first (the desk keeps them for the CELLULAR page: desk.dev.ca_hist, ca_n). */
void cellular_draw(const CellularView *c, Scene *sc, const uint16_t *hist, int n, double now_ms);
/* Where cell `bit` of the row `age` generations back sits on the drum (the middle of its face), as it is turned now. */
V3 cellular_place(const CellularView *c, int bit, int age);
/* The middle of rule tile k, counted from the left (0..7), and which bit of CARULE it shows. */
V3 cellular_tile(const CellularView *c, int k);
int cellular_tile_bit(int k);

#endif
