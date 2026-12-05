/* The theremin: see theremin.h. Distances are in metres, in the local space (the origin is where the head was when the
   session began, y up, -z ahead). */
#include "theremin.h"
#include "palette.h"
#include <math.h>

#define NEAR_D     0.04f      /* a hand this close to the antenna (or closer) plays the top of the range */
#define FAR_D      0.60f      /* ... and this far (or farther) the bottom */
#define LOW        -12.0f     /* the range, in semitones over STKROOT: an octave below it ... */
#define RANGE      36.0f      /* ... to two above */
#define LOOP_SPAN  0.35f      /* the left hand this high over the loop is full volume */
#define ON_TRIGGER 0.2f       /* the right trigger past this plays */

void theremin_init(Theremin *t) {
  t->antenna = v3(0.40f, -0.75f, -0.40f);   /* to the right, a little ahead, from about the waist */
  t->antenna_height = 0.80f;
  t->loop = v3(-0.40f, -0.50f, -0.35f);     /* to the left, a little lower than the chest */
  t->loop_radius = 0.10f;
  play_glide_init(&t->glide);
  t->playing = 0; t->above = t->level = t->snap = 0;
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

void theremin_update(Theremin *t, FezSynth *s, const XrHand *left, const XrHand *right) {
  int on = right->valid && right->trigger > ON_TRIGGER;
  if (!on) {
    if (t->playing) play_glide_release(&t->glide, s);           /* let go: the gate shuts, and LPG is the patch's again */
    t->playing = 0;
    return;
  }
  /* 1) pitch: how far the right hand is from the antenna, across the floor (its height does not matter) */
  float dx = right->pos.x - t->antenna.x, dz = right->pos.z - t->antenna.z;
  float d = sqrtf(dx * dx + dz * dz);
  t->above = LOW + RANGE * clamp01((FAR_D - d) / (FAR_D - NEAR_D));
  /* 2) loudness: how high the left hand is over the loop (no left hand: silent) */
  t->level = left->valid ? clamp01((left->pos.y - t->loop.y) / LOOP_SPAN) : 0;
  /* 3) the pull toward the scale: the left trigger */
  t->snap = left->valid ? clamp01(left->trigger) : 0;
  play_glide(&t->glide, s, t->above, t->level, t->snap);
  t->playing = 1;
}

void theremin_draw(const Theremin *t, Scene *sc, const XrHand hands[2]) {
  /* the antenna: a thin upright rod, magenta while it plays (FEZ's colour for movement) */
  Colour rod = t->playing ? scene_ink(COL_MAG, 1) : scene_ink(COL_CYN, 0.5f);
  scene_box(sc, v3(t->antenna.x, t->antenna.y + t->antenna_height / 2, t->antenna.z), v3(0.006f, t->antenna_height / 2, 0.006f), rod);
  /* the loop: a ring of small blocks, brighter the louder */
  Colour ring = scene_ink(COL_CYN, 0.4f + 0.6f * (t->playing ? t->level : 0));
  for (int i = 0; i < 24; i++) {
    float a = i * 2 * (float)FEZ_PI / 24;
    scene_box(sc, v3(t->loop.x + t->loop_radius * cosf(a), t->loop.y, t->loop.z + t->loop_radius * sinf(a)), v3(0.008f, 0.004f, 0.008f), ring);
  }
  /* the hands: a small block at each grip */
  for (int h = 0; h < 2; h++) {
    if (!hands[h].valid) continue;
    Colour c = h == HAND_RIGHT && t->playing ? scene_ink(COL_GRN, 1) : scene_ink(COL_DIM, 0.6f);
    scene_box(sc, hands[h].pos, v3(0.02f, 0.02f, 0.02f), c);
  }
  /* while playing, a row of dots from the right hand to the antenna: the distance that is the pitch */
  if (t->playing && hands[HAND_RIGHT].valid) {
    V3 from = hands[HAND_RIGHT].pos, to = v3(t->antenna.x, from.y, t->antenna.z);
    for (int i = 1; i < 10; i++) scene_box(sc, v3_add(from, v3_scale(v3_sub(to, from), i / 10.0f)), v3(0.004f, 0.004f, 0.004f), scene_ink(COL_MAG, 0.8f));
  }
}
