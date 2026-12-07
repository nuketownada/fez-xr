/* The block board's logic (src/board.c) against a real FEZ desk: where the tiles are, choosing a block, and which pulsers run
   it. No headset or GPU. `make test` runs it. */
#include <stdio.h>
#include <string.h>
#include "board.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static FezSynth s;
static Desk d;
static Board b;
static XrHand hands[2];
static XrHand *left = &hands[HAND_LEFT];
static void frame(void) { board_update(&b, &d, hands); }
static void grip(float v) { left->squeeze = v; frame(); }
static void at(int tile) { left->pos = board_tile(&b, tile); frame(); }

int main(void) {
  fez_init(&s, 1);
  desk_init(&d, &s);
  board_init(&b);
  left->valid = 1; left->rot.w = 1;
  frame();

  /* 1) where the tiles are: the blocks left to right, as the editor's grid, each a hand's width of its own */
  CHECK(board_tile(&b, 0).x < board_tile(&b, 15).x, "block 0 at the left, F at the right");
  CHECK(v3_len(v3_sub(board_tile(&b, 1), board_tile(&b, 0))) > 0.045f, "tiles are 5 cm apart");
  CHECK(board_tile(&b, NUM_BLOCKS).y > board_tile(&b, 0).y, "the pulsers are in the row above");

  /* 2) choosing a block: a pulse on coming to it, and the grip takes it; the editor has the same one */
  at(5);
  CHECK(b.at[HAND_LEFT] == 5 && b.buzz[HAND_LEFT].amplitude > 0 && d.ed.blk == 0, "at a tile: a pulse, nothing chosen");
  frame();
  CHECK(b.buzz[HAND_LEFT].amplitude == 0, "one pulse, not one a frame");
  grip(1);
  CHECK(d.ed.blk == 5, "the grip chooses it");
  at(9);
  CHECK(d.ed.blk == 5, "a held grip passing over another does not");
  grip(0); grip(1);
  CHECK(d.ed.blk == 9, "a fresh one does");
  grip(0); at(2); grip(1); grip(0);
  CHECK(d.ed.blk == 2, "back to an earlier one");
  left->pos = v3_add(board_tile(&b, 7), v3_scale(b.normal, 0.10f));
  grip(1); grip(0);
  CHECK(d.ed.blk == 2, "10 cm in front of a tile is not at it");

  /* 3) pulsers: each turns on and off for the chosen block alone */
  for (int i = 0; i < NUM_BLOCKS; i++) fez_reg_write(&s, REG_BP0 + i, 0);
  at(NUM_BLOCKS + 3); grip(1); grip(0);
  at(NUM_BLOCKS + 1); grip(1); grip(0);
  CHECK(fez_reg_read(&s, REG_BP0 + 2) == 10 && fez_reg_read(&s, REG_BP0 + 3) == 0, "P3 and P1 run block 2, and no other");
  at(NUM_BLOCKS + 3); grip(1); grip(0);
  CHECK(fez_reg_read(&s, REG_BP0 + 2) == 2, "again: P3 no longer does");

  if (fails) { printf("%d board test(s) failed\n", fails); return 1; }
  printf("board tests ok\n");
  return 0;
}
