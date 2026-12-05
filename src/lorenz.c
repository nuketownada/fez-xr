/* FEZ's Lorenz attractor as a thing in the room: see lorenz.h. Distances are in metres, in the local space (the origin is
   where the head was when the session began, y up, -z ahead). */
#include "lorenz.h"
#include "palette.h"
#include "audio.h"               /* TICK_CHUNKS, CHUNK: how long one of the synth's ticks is */
#include "scales.h"              /* lz_units_per_sec, lz_rho: the LORENZ page's units */
#include "gfx.h"                 /* the plate's text, in FEZ's own font */
#include <math.h>
#include <stdio.h>
#include <string.h>

#define GRAB_ON     0.5f     /* a grip squeezed past this takes hold ... */
#define GRAB_OFF    0.3f     /* ... and lets go only below this, so a grip held near the line does not flicker */
#define GRAB_MARGIN 0.05f    /* the hand may be this far outside the cube and still take hold */
#define RATE_SPAN   0.5f     /* moving the hand this far up takes LZRATE across its whole range */
#define RHO_SPAN    0.6f     /* and this far right, LZRHO (so about a centimetre a unit of rho) */
#define FLASH_MS    150.0    /* the zero plane stays lit this long after X crosses it */
#define TICK_MS     (1000.0 * TICK_CHUNKS * CHUNK / FEZ_SAMPLE_RATE)   /* the synth's tick: 5 ms */
#define MAX_REPLAY  40       /* ticks (0.2 s). A longer gap (a stall, or a patch load starting the count again) is a jump */
#define PIECE       0.002    /* replay a fast tick in pieces of at most this much of the attractor's own time (a few
                                mm on its fastest stretches at LZRATE 20000) ... */
#define MAX_PIECES  32       /* ... but no more pieces than this a tick (at the top speed the orbit is a blur anyway) */

/* The copy the replay runs on: a whole synth, because fez_lz_advance takes one, but only its attractor (lz) and the
   speed it reads (eff[REG_LZRATE]) are ever touched. It is 8 MB, almost all of it the delay and buffer rings, which stay
   untouched zero pages. */
static FezSynth ghost;

void lorenz_init(LorenzView *l) {
  memset(l, 0, sizeof *l);
  l->centre = v3(-1.0f, 0.15f, -0.7f);   /* to the left of the panel, at about head height */
  l->half = 0.30f;
  /* face the origin (where the head began): `toward` points from the cube to there, level; `across` is square to it */
  float d = sqrtf(l->centre.x * l->centre.x + l->centre.z * l->centre.z);
  l->toward = v3(-l->centre.x / d, 0, -l->centre.z / d);
  l->across = v3(l->toward.z, 0, -l->toward.x);                   /* your right as you face the cube: ahead x up */
  l->grab = -1;
}

V3 lorenz_place(const LorenzView *l, float x, float y, float z) {
  /* X across, Lorenz's Z up, Y toward you: the butterfly stands upright with its wings left and right */
  float k = l->half / 32768.0f;
  return v3_add(l->centre, v3_add(v3_add(v3_scale(l->across, x * k), v3(0, z * k, 0)), v3_scale(l->toward, y * k)));
}

static int inside(const LorenzView *l, V3 p) {                   /* in the cube's own directions, within its half size */
  float r = l->half + GRAB_MARGIN;
  V3 d = v3_sub(p, l->centre);
  return fabsf(v3_dot(d, l->across)) < r && fabsf(d.y) < r && fabsf(v3_dot(d, l->toward)) < r;
}

static V3 newest(const LorenzView *l) { return l->trail[(l->head - 1 + LORENZ_TRAIL) % LORENZ_TRAIL]; }

static void add(LorenzView *l, V3 p) {                            /* onto the trail, if it is a step on from the last */
  if (l->n && v3_len(v3_sub(p, newest(l))) < LORENZ_STEP) return;
  l->trail[l->head] = p;
  l->head = (l->head + 1) % LORENZ_TRAIL;
  if (l->n < LORENZ_TRAIL) l->n++;
}

/* The path since the last look: the ticks the synth ran, replayed on the ghost, each in pieces short enough to follow
   the curve. Returns how many points it wrote into p (as register values, x y z), 0 if it cannot replay. */
static int replay(const LorenzView *l, const FezSynth *s, float p[][3], int max) {
  unsigned long ticks = s->tick_count - l->tick;                  /* (a patch load sets the count to 0: this wraps huge) */
  if (!l->seen || ticks < 1 || ticks > MAX_REPLAY) return 0;
  ghost.lz.x = l->lx; ghost.lz.y = l->ly; ghost.lz.z = l->lz;
  ghost.lz.rho = s->lz.rho;
  ghost.lz.trig = 4;                                              /* none: the ghost's pulsers are not the synth's */
  ghost.eff[REG_LZRATE] = s->eff[REG_LZRATE];
  int m = (int)ceil(lz_units_per_sec(s->eff[REG_LZRATE]) * TICK_MS / 1000.0 / PIECE);
  if (m < 1) m = 1;
  if (m > MAX_PIECES) m = MAX_PIECES;
  int k = 0;
  for (unsigned long t = 0; t < ticks; t++)
    for (int j = 0; j < m && k < max; j++) {                       /* one piece a tick, as the synth does, is exact */
      fez_lz_advance(&ghost, TICK_MS / m);
      p[k][0] = (float)fez_lz_read(&ghost, REG_LZX); p[k][1] = (float)fez_lz_read(&ghost, REG_LZY); p[k][2] = (float)fez_lz_read(&ghost, REG_LZZ);
      k++;
    }
  return k;
}

static int clamp15(float v) { return v < 0 ? 0 : v > 32767 ? 32767 : (int)(v + 0.5f); }

void lorenz_update(LorenzView *l, FezSynth *s, const XrHand hands[2], double now_ms) {
  /* 1) the path since the last look, onto the trail, ending at the present. The replay may end a little off the
        present (the matrix moved LZRATE between ticks); that difference is added in a growing share along it, so the
        last point is the present exactly and the first hardly moves. A jump (no replay) is one straight line. */
  int x = fez_reg_read(s, REG_LZX), y = fez_reg_read(s, REG_LZY), z = fez_reg_read(s, REG_LZZ);
  float p[MAX_REPLAY * MAX_PIECES][3];
  int k = replay(l, s, p, MAX_REPLAY * MAX_PIECES);
  if (k > 0) {
    float ex = x - p[k - 1][0], ey = y - p[k - 1][1], ez = z - p[k - 1][2];
    for (int i = 0; i < k; i++) {
      float share = (float)(i + 1) / k;
      add(l, lorenz_place(l, p[i][0] + ex * share, p[i][1] + ey * share, p[i][2] + ez * share));
    }
  }
  l->now = lorenz_place(l, x, y, z);
  add(l, l->now);
  l->lx = s->lz.x; l->ly = s->lz.y; l->lz = s->lz.z;
  l->tick = s->tick_count;
  l->seen = 1;
  /* 2) X crossed zero since the last look, with a pulser to fire: light the plane (the synth fires the pulser itself) */
  if (l->n > 1 && (x < 0) != (l->last_x < 0) && l->last_x != 0 && fez_reg_read(s, REG_LZTRIG) < 4) l->flash_until = now_ms + FLASH_MS;
  l->last_x = x;
  /* 3) the hands: a grip squeezed inside the cube takes hold; while held, the hand's movement since then sets the rate
        (up and down) and rho (left and right); letting go of that grip lets go. */
  for (int h = 0; h < 2; h++) {
    const XrHand *hand = &hands[h];
    int was = l->squeezing[h];
    l->squeezing[h] = hand->valid && (was ? hand->squeeze > GRAB_OFF : hand->squeeze > GRAB_ON);
    l->hover[h] = hand->valid && inside(l, hand->pos);
    if (l->squeezing[h] && !was && l->hover[h] && l->grab < 0) {
      l->grab = h;
      l->grab_from = hand->pos;
      l->rate_from = fez_reg_read(s, REG_LZRATE);
      l->rho_from = fez_reg_read(s, REG_LZRHO);
    }
    if (l->grab == h && !l->squeezing[h]) l->grab = -1;
  }
  if (l->grab >= 0) {
    V3 moved = v3_sub(hands[l->grab].pos, l->grab_from);
    fez_reg_write(s, REG_LZRATE, clamp15(l->rate_from + moved.y / RATE_SPAN * 32767));
    fez_reg_write(s, REG_LZRHO, clamp15(l->rho_from + v3_dot(moved, l->across) / RHO_SPAN * 32767));
  }
  l->rate = fez_reg_read(s, REG_LZRATE);
  l->rho = fez_reg_read(s, REG_LZRHO);
}

void lorenz_plate_text(const LorenzView *l, char rate[32], char rho[32]) {
  /* as the LORENZ page writes them: the register's value, then what it means */
  snprintf(rate, 32, "%5d %.1f/s", l->rate, lz_units_per_sec(l->rate));
  snprintf(rho, 32, "%5d %.1f", l->rho, lz_rho(l->rho));
}

static Colour mix(Colour a, Colour b, float t) {
  Colour c = { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1 };
  return c;
}

void lorenz_draw(const LorenzView *l, Scene *sc, double now_ms) {
  /* 1) the trail, oldest to newest, fading up to cyan as the desktop page's does. (The desktop fades from the dim line
        colour, but that is drawn on black; here, against a dark room, it would vanish, so the fade starts from a dim cyan.) */
  Colour old = scene_ink(COL_CYN, 0.15f), young = scene_ink(COL_CYN, 1);
  for (int k = 1; k < l->n; k++) {
    int a = (l->head - l->n + k - 1 + 2 * LORENZ_TRAIL) % LORENZ_TRAIL, b = (a + 1) % LORENZ_TRAIL;
    scene_segment(sc, l->trail[a], l->trail[b], 0.004f, mix(old, young, (float)k / l->n));
  }
  /* 2) the present: a gold point, joined to the trail's newest point */
  if (l->n) {
    scene_segment(sc, newest(l), l->now, 0.004f, young);
    scene_box(sc, l->now, v3(0.008f, 0.008f, 0.008f), scene_ink(COL_AMB, 1));
  }
  /* 3) the plane where X is zero, as a frame: magenta for a moment each time X crosses it and fires the pulser */
  const int F = 32767;                                           /* full scale, so corners come from lorenz_place too */
  Colour plane = now_ms < l->flash_until ? scene_ink(COL_MAG, 1) : scene_ink(COL_SEL, 0.6f);
  V3 p[4] = { lorenz_place(l, 0, -F, -F), lorenz_place(l, 0, -F, F), lorenz_place(l, 0, F, F), lorenz_place(l, 0, F, -F) };
  for (int i = 0; i < 4; i++) scene_segment(sc, p[i], p[(i + 1) % 4], 0.002f, plane);
  /* 4) the cube's edges, while a hand is in it (dim: it can be taken) or holds it (gold) */
  if (l->grab >= 0 || l->hover[0] || l->hover[1]) {
    Colour edge = l->grab >= 0 ? scene_ink(COL_AMB, 1) : scene_ink(COL_LINE, 0.5f);
    for (int i = 0; i < 8; i++)
      for (int axis = 0; axis < 3; axis++) {
        if (i & (1 << axis)) continue;                           /* each edge once: from a corner with that bit clear */
        int j = i | (1 << axis);                                 /* bit 0 X, bit 1 Y, bit 2 Z */
        V3 a = lorenz_place(l, i & 1 ? F : -F, i & 2 ? F : -F, i & 4 ? F : -F);
        V3 b = lorenz_place(l, j & 1 ? F : -F, j & 2 ? F : -F, j & 4 ? F : -F);
        scene_segment(sc, a, b, 0.002f, edge);
      }
  }
  /* 5) the plate under the cube's front edge: RATE and RHO as the LORENZ page shows them, the numbers gold while held */
  V3 under = v3_add(v3_add(l->centre, v3_scale(l->toward, l->half)), v3(0, -l->half - 0.04f, 0));
  uint32_t *px = scene_label(sc, under, l->across, 0.20f);
  if (!px) return;
  Canvas c = { px, SCENE_LABEL_W, SCENE_LABEL_H, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H };
  char rate[32], rho[32];
  lorenz_plate_text(l, rate, rho);
  uint32_t value = gfx_colour(l->grab >= 0 ? COL_AMB : COL_FG), name = gfx_colour(COL_CYN);
  gfx_fill(&c, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H, gfx_colour(COL_BG));
  gfx_frame(&c, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H, gfx_colour(COL_LINE));
  gfx_text(&c, 8, 5, "RATE", 3, name);  gfx_text(&c, 8 + 4 * 15, 5, rate, 3, value);
  gfx_text(&c, 8, 34, "RHO", 3, name);  gfx_text(&c, 8 + 4 * 15, 34, rho, 3, value);
}
