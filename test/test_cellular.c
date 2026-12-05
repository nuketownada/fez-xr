/* The cellular drum's logic (src/cellular.c) against a real FEZ synth: where cells sit, the rule tiles, flipping a cell,
   turning the drum to choose the watched cell, a quick squeeze to step, and the flash at a birth. No headset or GPU: the
   drawing is not called. `make test` runs it. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "cellular.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static FezSynth s;
static CellularView c;
static XrHand hands[2];
static XrHand *right = &hands[HAND_RIGHT];
static double now;
static int reg(int addr) { return fez_reg_read(&s, addr); }
static void frame(void) { now += 11; cellular_update(&c, &s, hands, now); }
static void squeeze(float v) { right->squeeze = v; frame(); }
static void at(V3 p) { right->pos = p; frame(); }

int main(void) {
  fez_init(&s, 1);
  fez_load_blank(&s);
  cellular_init(&c);
  memset(hands, 0, sizeof hands);
  right->valid = 1; right->rot.w = 1; right->pos = v3(0, 0, 0);
  frame();

  /* 1) where cells sit: the watched one faces you, the next one up is to its right, as the CELLULAR page draws them */
  int tap = reg(REG_CATAP);
  V3 front = cellular_place(&c, tap, 0), next = cellular_place(&c, (tap + 1) % 16, 0), up = cellular_place(&c, tap, 3);
  CHECK(v3_len(front) < v3_len(c.centre) - c.radius * 0.99f, "the watched cell faces where you stand");
  CHECK(v3_dot(v3_sub(next, front), c.across) > 0, "the next cell is to its right");
  CHECK(fabsf(up.y - front.y - 3 * c.row_h) < 1e-5f, "older rows stack upward");
  CHECK(fabsf(c.across.x - c.toward.z) < 1e-5f && fabsf(c.across.z + c.toward.x) < 1e-5f, "across is your right as you face it");

  /* 2) the tiles show every pattern once, and each flips its own bit of the rule */
  int bits = 0;
  for (int k = 0; k < 8; k++) bits |= 1 << cellular_tile_bit(k);
  CHECK(bits == 0xff, "eight tiles, eight bits");
  CHECK(cellular_tile_bit(0) == 7 && cellular_tile_bit(7) == 0, "111 first, 000 last");
  CHECK(cellular_tile_bit(1) == 6 && cellular_tile_bit(3) == 4, "the seen 110 is FEZ's 110: the picture's left is the rule's left");
  /* and it is FEZ's rule as drawn: with only the seen pattern 100 alive (a cell with a live neighbour on its left makes
     a cell), one live cell moves one to the right on the drum (on its front: seen from the front, the back runs the
     other way) */
  {
    int k100 = 3, saved_rule = reg(REG_CARULE), saved_row = reg(REG_CAROW);   /* tile 3 is the seen 100 */
    fez_reg_write(&s, REG_CARULE, 1 << cellular_tile_bit(k100));
    fez_reg_write(&s, REG_CAROW, 1 << ((tap + 1) % 16));
    fez_reg_write(&s, REG_CASTEP, 1);
    int now_bit = -1;
    for (int b = 0; b < 16; b++) if ((reg(REG_CAROW) >> b) & 1) now_bit = b;
    CHECK(now_bit >= 0 && v3_dot(v3_sub(cellular_place(&c, now_bit, 0), cellular_place(&c, (tap + 1) % 16, 0)), c.across) > 0,
          "the seen 100 tile moves a cell to the right, as it shows");
    fez_reg_write(&s, REG_CARULE, saved_rule); fez_reg_write(&s, REG_CAROW, saved_row);
  }
  int rule = reg(REG_CARULE);
  at(cellular_tile(&c, 2));
  CHECK(c.at[HAND_RIGHT] == CA_AT_TILE && c.at_index[HAND_RIGHT] == 2, "a hand at a tile is seen there");
  squeeze(0.8f);
  CHECK(reg(REG_CARULE) == (rule ^ (1 << cellular_tile_bit(2))), "squeezed on a tile: its bit flips");
  squeeze(0.4f);
  CHECK(reg(REG_CARULE) == (rule ^ (1 << cellular_tile_bit(2))), "and only once while it is held");
  squeeze(0); squeeze(0.8f); squeeze(0);
  CHECK(reg(REG_CARULE) == rule, "a second squeeze flips it back");

  /* 3) a cell of the present row: the squeeze flips it; a grip already held when the hand arrives does nothing */
  int row = reg(REG_CAROW) & 0xffff;
  at(front);
  CHECK(c.at[HAND_RIGHT] == CA_AT_CELL && c.at_index[HAND_RIGHT] == tap, "a hand at the front cell is at the watched cell");
  squeeze(0.8f); squeeze(0);
  CHECK((reg(REG_CAROW) & 0xffff) == (row ^ (1 << tap)), "squeezed on a cell: it flips");
  at(v3(0, 0, 0)); squeeze(0.8f); at(front);
  CHECK((reg(REG_CAROW) & 0xffff) == (row ^ (1 << tap)), "a grip held on the way in flips nothing");
  squeeze(0);
  fez_reg_write(&s, REG_CAROW, row);

  /* 4) turning: take hold of the drum above the present row, carry the hand two cells to your right round the axis; the
        cell that comes to the front is the one that was two to the left, two down, and it is the watched one */
  unsigned gen = s.ca.gen;
  float r = c.radius + 0.02f, h = 8 * c.row_h;
  V3 on = v3_add(v3_add(c.centre, v3(0, h, 0)), v3_scale(c.toward, r));
  at(on);
  CHECK(c.at[HAND_RIGHT] == CA_AT_DRUM, "a hand on the drum above the present row is at the drum");
  squeeze(0.8f);
  CHECK(c.grab == HAND_RIGHT, "squeezed there: it takes hold");
  for (int i = 1; i <= 10; i++) {                                 /* two cells' worth, in ten frames */
    float a = -2 * (2 * (float)FEZ_PI / 16) * i / 10;
    at(v3_add(v3_add(c.centre, v3(0, h, 0)), v3_add(v3_scale(c.toward, cosf(a) * r), v3_scale(c.across, -sinf(a) * r))));
  }
  CHECK(reg(REG_CATAP) == (tap + 14) % 16, "turned two cells to the right: the watched cell is two back");
  squeeze(0);
  CHECK(c.grab < 0 && s.ca.gen == gen, "let go after turning: no step");

  /* 5) a quick squeeze on the drum runs one generation; a long one does not */
  at(on); squeeze(0.8f); squeeze(0);
  CHECK(s.ca.gen == gen + 1, "a quick squeeze: one generation");
  squeeze(0.8f);
  for (int i = 0; i < 50; i++) frame();
  squeeze(0);
  CHECK(s.ca.gen == gen + 1, "a long one: none");
  at(v3(0, 0, 0));

  /* 6) births at the watched cell light its column, but only with a pulser to fire (CATRIG 4 is none). Rule 1 turns an
        empty row full, so the watched cell is born; then full goes empty. */
  fez_reg_write(&s, REG_CARULE, 1);
  fez_reg_write(&s, REG_CAROW, 0);
  fez_reg_write(&s, REG_CATRIG, 4);
  frame();
  fez_reg_write(&s, REG_CASTEP, 1); frame();
  CHECK(!(now < c.flash_until), "no pulser: no flash");
  fez_reg_write(&s, REG_CATRIG, 1);
  fez_reg_write(&s, REG_CASTEP, 2); frame();
  CHECK(now < c.flash_until, "with a pulser: a birth lights the column, even with two generations in one frame");
  now += 1000; fez_reg_write(&s, REG_CASTEP, 1); frame();
  CHECK(!(now < c.flash_until), "a death does not");

  if (fails) { printf("%d cellular test(s) failed\n", fails); return 1; }
  printf("cellular tests ok\n");
  return 0;
}
