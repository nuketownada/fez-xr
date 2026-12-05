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

/* one frame: the synth runs two of its 5 ms ticks (about 90 frames a second), then the view looks. `ticks` keeps where
   the attractor was after every tick, in the room, to check the trail follows the whole path. */
#define TICK_MS 5.0
static double now;
static V3 ticks[4];
static int nticks;
static void frame_of(int n) {
  nticks = 0;
  for (int i = 0; i < n; i++) {
    fez_tick(&s, TICK_MS);
    if (nticks < 4) ticks[nticks++] = lorenz_place(&l, reg(REG_LZX), reg(REG_LZY), reg(REG_LZZ));
  }
  now += n * TICK_MS;
  lorenz_update(&l, &s, hands, now);
}
static void frame(void) { frame_of(2); }

static float to_segment(V3 p, V3 a, V3 b) {                         /* the distance from p to the line from a to b */
  V3 d = v3_sub(b, a);
  float len2 = v3_dot(d, d), t = len2 > 0 ? v3_dot(v3_sub(p, a), d) / len2 : 0;
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  return v3_len(v3_sub(p, v3_add(a, v3_scale(d, t))));
}
static float to_trail(V3 p) {                         /* from p to the nearest part of the trail, or of its last bit to now */
  float best = l.n ? to_segment(p, l.trail[(l.head - 1 + LORENZ_TRAIL) % LORENZ_TRAIL], l.now) : 1e9f;
  for (int k = 1; k < l.n; k++) {
    int a = (l.head - l.n + k - 1 + 2 * LORENZ_TRAIL) % LORENZ_TRAIL, b = (a + 1) % LORENZ_TRAIL;
    float d = to_segment(p, l.trail[a], l.trail[b]);
    if (d < best) best = d;
  }
  return best;
}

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
  /* facing the cube, ahead is -toward; your right is ahead x up = (-ahead.z, 0, ahead.x) */
  CHECK(near(l.across.x, l.toward.z) && near(l.across.z, -l.toward.x), "across is your right as you face the cube, not your left");

  /* 2) the trail: a point each LORENZ_STEP along the path, through every tick the synth ran, even when the orbit goes a
        long way in a frame. Fast: about 13 of the attractor's units a second, several centimetres a tick. */
  fez_reg_write(&s, REG_LZRATE, 20000);
  for (int i = 0; i < 300; i++) frame();                          /* out of the start, onto the wings */
  float worst = 0, longest = 0, shortest = 1, moved = 0;
  for (int i = 0; i < 200; i++) {
    frame_of(1 + i % 3);                                         /* one to three ticks a frame, as frames come unevenly */
    for (int t = 0; t < nticks; t++) { float d = to_trail(ticks[t]); if (d > worst) worst = d; }
    moved += nticks > 1 ? v3_len(v3_sub(ticks[nticks - 1], ticks[0])) / (nticks - 1) : 0;
  }
  for (int k = 1; k < l.n - 1; k++) {                              /* (the newest gap can be short: the present is kept) */
    int a = (l.head - l.n + k - 1 + 2 * LORENZ_TRAIL) % LORENZ_TRAIL, b = (a + 1) % LORENZ_TRAIL;
    float g = v3_len(v3_sub(l.trail[b], l.trail[a]));
    if (g > longest) longest = g;
    if (g < shortest) shortest = g;
  }
  CHECK(moved / 200 > 0.01f, "(the test is fast enough: the orbit moves over a centimetre a tick)");
  CHECK(worst < 0.0005f, "the trail passes through every tick the synth ran");
  CHECK(shortest >= LORENZ_STEP * 0.999f && longest < LORENZ_STEP * 3, "points a step apart, more or less");
  CHECK(v3_len(v3_sub(l.now, lorenz_place(&l, reg(REG_LZX), reg(REG_LZY), reg(REG_LZZ)))) < 1e-6f, "the present is the synth's");
  for (int i = 0; i < 3000; i++) frame();
  CHECK(l.n == LORENZ_TRAIL, "full, then the oldest goes");
  /* a patch load starts the synth's tick count again: no replay, one straight line, and replaying again after */
  fez_load_blank(&s);
  fez_reg_write(&s, REG_LZRATE, 20000);
  frame(); frame();
  for (int t = 0; t < nticks; t++) CHECK(to_trail(ticks[t]) < 0.0005f, "after a patch load: the path again");

  /* the plate: the register, then its meaning, as the LORENZ page writes it */
  char rate[32], rho[32];
  fez_reg_write(&s, REG_LZRATE, 8000); fez_reg_write(&s, REG_LZRHO, 15291); frame();
  lorenz_plate_text(&l, rate, rho);
  CHECK(!strcmp(rate, " 8000 1.1/s") && !strcmp(rho, "15291 28.0"), "plate: RATE 8000 1.1/s, RHO 15291 28.0");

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
  CHECK(l.rate == 32767, "and the plate follows");
  h->squeeze = 0; frame();

  if (fails) { printf("%d Lorenz test(s) failed\n", fails); return 1; }
  printf("lorenz tests ok\n");
  return 0;
}
