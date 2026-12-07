/* The block board: FEZ's sixteen blocks of code as a thing in front of you, so that choosing one needs no keyboard. Its
   picture is the block's code, with a row of tiles under it for the sixteen blocks, as the grid over FEZ's editor has
   them, and four more for the pulsers that can run it.

   What the hands do, with the grip:
     - on a block's tile: choose it. It is the editor's block too (there is one choice, the editor's), and what "this"
       means to the voice (talk.h)
     - on a pulser's tile: that pulser runs the chosen block, or no longer does, as Ctrl+1 to Ctrl+4 in the editor
   A hand that comes to a tile feels a small pulse.

   A tile reads as the editor's grid does: the chosen block amber, a block that just ran flashing magenta, one that has
   halted red, an empty one dim; a square at the top right for changes not applied, at the bottom right for a block a pulser
   runs. A pulser's tile is magenta when it runs the block; when it does not, its name is dim if that pulser is off. */
#ifndef FEZXR_BOARD_H
#define FEZXR_BOARD_H

#include <stdint.h>
#include "desk.h"
#include "xr.h"
#include "scene.h"

#define BOARD_W      1024                /* the picture, pixels: the size of a panel */
#define BOARD_H      600
#define BOARD_TILE   64                  /* a tile is this big each way: sixteen fill the picture's width */
#define BOARD_TEXT_H (BOARD_H - 2 * BOARD_TILE)   /* the code's part, above the tiles' two rows (talk.h draws there too) */
#define BOARD_TILES  (NUM_BLOCKS + NUM_PULSERS)   /* tile numbers: the blocks, then the pulsers */

typedef struct {
  V3 centre, right, up, normal;          /* where it is: its middle, and its directions (unit vectors); normal: out of it toward you */
  float metres_per_px;
  int squeezing[2];                      /* each grip is held (with a gap between taking hold and letting go) */
  int at[2];                             /* the tile each hand is at, or -1 */
  XrBuzz buzz[2];                        /* this frame's pulse for each hand */
} Board;

void board_init(Board *b);
/* Each frame, with the synth locked. */
void board_update(Board *b, Desk *d, const XrHand hands[2]);
/* The picture, BOARD_W x BOARD_H pixels, and placing it (as panel `which`). */
void board_paint(const Board *b, const Desk *d, uint32_t *pixels);
void board_draw(const Board *b, Scene *sc, int which, const uint32_t *pixels);
V3   board_tile(const Board *b, int tile);   /* the middle of a tile, in the room */

#endif
