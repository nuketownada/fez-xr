/* The Lorenz view's logic (src/lorenz.c) against a real FEZ synth: the trail, where points land, the zero-crossing flash,
   and taking hold with a grip. No headset or GPU: the drawing is not called. `make test` runs it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "lorenz.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static FezSynth s;
static LorenzView l;
static XrHand hands[2];
static int reg(int addr) { return fez_reg_read(&s, addr); }
static int near(float a, float b) { return a - b < 1e-4f && b - a < 1e-4f; }

/* one frame: the synth runs 11 ms (as at 90 frames a second), then the view looks */
static double now;
static void frame(void) { fez_tick(&s, 11); now += 11; lorenz_update(&l, &s, hands, now); }

int main(void) {
  fez_init(&s, 1);
  fez_load_blank(&s);
  lorenz_init(&l);
  memset(hands, 0, sizeof hands);

  /* 1) where points land: every register 0 is the cube's middle; a register at full scale reaches its side */
  V3 c = lorenz_place(&l, 0, 0, 0), x = lorenz_place(&l, 32767, 0, 0), y = lorenz_place(&l, 0, 32767, 0), z = lorenz_place(&l, 0, 0, -32768);
  CHECK(near(c.x, l.centre.x) && near(c.y, l.centre.y) && near(c.z, l.centre.z), "registers at 0: the middle of the cube");
  CHECK(v3_dot(v3_sub(x, c), l.across) > l.half * 0.999f && near(x.y, c.y), "LZX at the top: the right-hand side as you face it");
  CHECK(near(z.y, l.centre.y - l.half) && near(z.x, c.x) && near(z.z, c.z), "LZZ at the bottom: the floor of the cube (Lorenz's Z is up)");
  /* the cube faces the origin: LZY at the top comes toward you, so it is nearer the origin than the middle is */
  CHECK(v3_len(y) < v3_len(c) - l.half * 0.99f, "LZY at the top: toward where you stand");
  CHECK(fabsf(v3_dot(l.across, l.toward)) < 1e-5f && near(v3_len(l.across), 1), "across and toward are square to each other");

  /* 2) the trail: one point a frame, up to its length, then the oldest goes */
  for (int i = 0; i < 10; i++) frame();
  CHECK(l.n == 10, "a point a frame");
  for (int i = 0; i < LORENZ_TRAIL; i++) frame();
  CHECK(l.n == LORENZ_TRAIL && l.head == 10 % LORENZ_TRAIL, "full, and going round");

  /* 3) X crossing zero lights the plane, but only with a pulser to fire (LZTRIG 4 is none) */
  fez_reg_write(&s, REG_LZRATE, 20000);                          /* fast, so crossings come soon */
  int lit = 0;
  for (int i = 0; i < 2000; i++) { frame(); if (now < l.flash_until) lit = 1; }
  CHECK(!lit, "no pulser: the plane never lights");
  fez_reg_write(&s, REG_LZTRIG, 0);
  int crossings = 0, last = reg(REG_LZX);
  for (int i = 0; i < 2000; i++) {
    frame();
    if ((reg(REG_LZX) < 0) != (last < 0) && last != 0) { crossings++; if (!(now < l.flash_until)) lit = -1; }
    last = reg(REG_LZX);
  }
  CHECK(crossings > 0 && lit == 0, "with a pulser: every crossing lights the plane");

  /* 4) taking hold: a grip squeezed inside the cube; then up is LZRATE and right is LZRHO, relative to where it took hold */
  XrHand *h = &hands[HAND_RIGHT];
  h->valid = 1; h->rot.w = 1;
  h->pos = v3_add(l.centre, v3_scale(l.across, l.half + 0.2f));      /* outside, to the right */
  h->squeeze = 0.8f; frame();
  CHECK(l.grab < 0, "a grip outside the cube takes nothing");
  h->pos = l.centre; frame();
  CHECK(l.grab < 0, "nor does a grip already held when the hand comes in");
  h->squeeze = 0; frame();
  CHECK(l.hover[HAND_RIGHT], "the hand inside is seen");
  int rate0 = reg(REG_LZRATE), rho0 = reg(REG_LZRHO);
  h->squeeze = 0.8f; frame();
  CHECK(l.grab == HAND_RIGHT, "squeezed inside: it takes hold");
  h->pos = v3_add(v3_add(l.centre, v3_scale(l.across, 0.06f)), v3(0, 0.125f, 0)); frame();
  CHECK(abs(reg(REG_LZRATE) - (rate0 + 8192)) <= 1, "a quarter of the span up: a quarter of LZRATE's range faster");
  CHECK(abs(reg(REG_LZRHO) - (rho0 + 3277)) <= 1, "6 cm to the right as you face it: a tenth of LZRHO's range more");
  h->squeeze = 0.4f; frame();
  CHECK(l.grab == HAND_RIGHT, "a grip eased off a little still holds");
  h->squeeze = 0.2f; frame();
  CHECK(l.grab < 0, "let go: it lets go");
  int rate1 = reg(REG_LZRATE);
  h->pos = v3(l.centre.x, l.centre.y + 0.3f, l.centre.z); frame();
  CHECK(reg(REG_LZRATE) == rate1, "and moving after that changes nothing");
  h->squeeze = 0.8f; frame();
  h->pos = v3(l.centre.x, l.centre.y + 10, l.centre.z); frame();
  CHECK(reg(REG_LZRATE) == 32767, "LZRATE stops at the top of its range");
  h->squeeze = 0; frame();

  if (fails) { printf("%d Lorenz test(s) failed\n", fails); return 1; }
  printf("lorenz tests ok\n");
  return 0;
}
