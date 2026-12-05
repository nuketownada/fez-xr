/* The theremin (src/theremin.c) against a real FEZ synth: the pitch along the floor, the note ticks where those pitches
   are, and DRIVE on the antenna's height (relative to where the trigger was pulled, a dead zone, a slew, and the patch's
   DRIVE back on letting go). No headset or GPU: the drawing is not called. `make test` runs it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "theremin.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static FezSynth s;
static Theremin t;
static XrHand hands[2];
static XrHand *left = &hands[HAND_LEFT], *right = &hands[HAND_RIGHT];
static double now;
static int reg(int addr) { return fez_reg_read(&s, addr); }
static void frame(void) { now += 11; theremin_update(&t, &s, left, right, now); }
static void settle(void) { for (int i = 0; i < 100; i++) frame(); }   /* 1.1 s: long past the slew */
/* the right hand d metres from the antenna (toward you), at height y */
static void right_at(float d, float y) { right->pos = v3(t.antenna.x, y, t.antenna.z + d); }

int main(void) {
  fez_init(&s, 1);
  fez_load_blank(&s);
  theremin_init(&t);
  memset(hands, 0, sizeof hands);
  left->valid = right->valid = 1; left->rot.w = right->rot.w = 1;
  left->pos = v3(t.loop.x, t.loop.y + 0.35f, t.loop.z);                 /* full volume, no pull toward the scale */
  int root = reg(REG_STKROOT), patch_drive = 5000;
  fez_reg_write(&s, REG_DRIVE, patch_drive);

  /* 1) the ticks stand where their notes play: at theremin_distance(n), n semitones over the root, at any height */
  float y0 = 0.0f;
  right->trigger = 1;
  int ok = 1;
  for (int n = -12; n <= 24; n++) {
    right_at(theremin_distance((float)n), y0);
    frame();
    if (abs(reg(REG_PITCH) - (root + n * 256)) > 1) ok = 0;
  }
  CHECK(ok, "every tick is its semitone");
  CHECK(fabsf(theremin_distance(0) - theremin_distance(1) - 0.56f / 36) < 1e-5f, "a semitone is about 1.6 cm");
  right->trigger = 0; frame();

  /* 2) DRIVE: pulled at any height, it starts at the patch's own */
  float d = theremin_distance(0);
  right_at(d, 0.20f); right->trigger = 1; settle();
  CHECK(reg(REG_DRIVE) == patch_drive, "pulled: DRIVE is the patch's, whatever the height");
  CHECK(abs(reg(REG_PITCH) - root) <= 1, "and the height does not move the pitch");
  /* a drift inside the dead zone does nothing */
  right_at(d, 0.20f + 0.025f); settle();
  CHECK(reg(REG_DRIVE) == patch_drive, "2.5 cm up: still the patch's DRIVE");
  right_at(d, 0.20f - 0.025f); settle();
  CHECK(reg(REG_DRIVE) == patch_drive, "2.5 cm down: still the patch's DRIVE");
  /* past it, a third of the span up adds a third of the range, after the slew */
  right_at(d, 0.20f + 0.03f + 0.10f); frame();
  int first = reg(REG_DRIVE), want = patch_drive + 32767 / 3;
  CHECK(first > patch_drive && first < want - 2000, "a jump is slewed: one frame moves part of the way");
  settle();
  CHECK(abs(reg(REG_DRIVE) - want) <= 2, "and then arrives: 10 cm past the dead zone is a third of DRIVE");
  CHECK(abs(reg(REG_PITCH) - root) <= 1, "the pitch has not moved");
  /* far up or down stops at the ends */
  right_at(d, 1.5f); settle();
  CHECK(reg(REG_DRIVE) == 32767, "far up: full DRIVE");
  right_at(d, -1.0f); settle();
  CHECK(reg(REG_DRIVE) == 0, "far down: none");

  /* 3) letting go puts the patch's DRIVE back (and shuts the gate) */
  right->trigger = 0; frame();
  CHECK(reg(REG_DRIVE) == patch_drive && reg(REG_LPG) == 0, "let go: the patch's DRIVE again, and the gate shut");
  /* not playing, the theremin leaves DRIVE alone, so a block or CTRL can change it */
  fez_reg_write(&s, REG_DRIVE, 9000); right_at(d, 1.5f); settle();
  CHECK(reg(REG_DRIVE) == 9000, "with the trigger up, DRIVE is the patch's to change");
  /* and the next pull takes hold at the new value, at the new height */
  right->trigger = 1; settle();
  CHECK(reg(REG_DRIVE) == 9000, "pulled again up there: that height is now the patch's DRIVE");
  right->valid = 0; frame();
  CHECK(reg(REG_DRIVE) == 9000 && reg(REG_LPG) == 0, "a right hand lost while playing lets go too");

  if (fails) { printf("%d theremin test(s) failed\n", fails); return 1; }
  printf("theremin tests ok\n");
  return 0;
}
