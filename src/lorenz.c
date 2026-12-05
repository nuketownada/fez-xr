/* FEZ's Lorenz attractor as a thing in the room: see lorenz.h. Distances are in metres, in the local space (the origin is
   where the head was when the session began, y up, -z ahead). */
#include "lorenz.h"
#include "palette.h"
#include <math.h>
#include <string.h>

#define GRAB_ON     0.5f     /* a grip squeezed past this takes hold ... */
#define GRAB_OFF    0.3f     /* ... and lets go only below this, so a grip held near the line does not flicker */
#define GRAB_MARGIN 0.05f    /* the hand may be this far outside the cube and still take hold */
#define RATE_SPAN   0.5f     /* moving the hand this far up takes LZRATE across its whole range */
#define RHO_SPAN    0.6f     /* and this far right, LZRHO (so about a centimetre a unit of rho) */
#define FLASH_MS    150.0    /* the zero plane stays lit this long after X crosses it */

void lorenz_init(LorenzView *l) {
  memset(l, 0, sizeof *l);
  l->centre = v3(-1.0f, 0.15f, -0.7f);   /* to the left of the panel, at about head height */
  l->half = 0.30f;
  /* face the origin (where the head began): `toward` points from the cube to there, level; `across` is square to it */
  float d = sqrtf(l->centre.x * l->centre.x + l->centre.z * l->centre.z);
  l->toward = v3(-l->centre.x / d, 0, -l->centre.z / d);
  l->across = v3(-l->toward.z, 0, l->toward.x);                    /* your right, as you face the cube */
  l->grab = -1;
}

V3 lorenz_place(const LorenzView *l, int x, int y, int z) {
  /* X across, Lorenz's Z up, Y toward you: the butterfly stands upright with its wings left and right */
  float k = l->half / 32768.0f;
  return v3_add(l->centre, v3_add(v3_add(v3_scale(l->across, x * k), v3(0, z * k, 0)), v3_scale(l->toward, y * k)));
}

static int inside(const LorenzView *l, V3 p) {                   /* in the cube's own directions, within its half size */
  float r = l->half + GRAB_MARGIN;
  V3 d = v3_sub(p, l->centre);
  return fabsf(v3_dot(d, l->across)) < r && fabsf(d.y) < r && fabsf(v3_dot(d, l->toward)) < r;
}

static int clamp15(float v) { return v < 0 ? 0 : v > 32767 ? 32767 : (int)(v + 0.5f); }

void lorenz_update(LorenzView *l, FezSynth *s, const XrHand hands[2], double now_ms) {
  /* 1) the present, onto the trail */
  int x = fez_reg_read(s, REG_LZX), y = fez_reg_read(s, REG_LZY), z = fez_reg_read(s, REG_LZZ);
  l->trail[l->head] = lorenz_place(l, x, y, z);
  l->head = (l->head + 1) % LORENZ_TRAIL;
  if (l->n < LORENZ_TRAIL) l->n++;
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
  /* 2) the present: a gold point */
  if (l->n) {
    V3 now = l->trail[(l->head - 1 + LORENZ_TRAIL) % LORENZ_TRAIL];
    scene_box(sc, now, v3(0.008f, 0.008f, 0.008f), scene_ink(COL_AMB, 1));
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
}
