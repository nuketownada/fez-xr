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
#define DRIVE_DEAD 0.03f      /* the right hand can drift this far up or down from where it took hold, and DRIVE stays */
#define DRIVE_SPAN 0.30f      /* ... and past that, this much higher is all of DRIVE's range (lower, none of it) */
#define DRIVE_SLEW 60.0       /* DRIVE follows the hand with this time constant, in ms */

void theremin_init(Theremin *t) {
  t->antenna = v3(0.40f, -0.75f, -0.40f);   /* to the right, a little ahead, from about the waist */
  t->antenna_height = 0.80f;
  t->loop = v3(-0.40f, -0.50f, -0.35f);     /* to the left, a little lower than the chest */
  t->loop_radius = 0.10f;
  glide_init(&t->glide);
  t->playing = 0; t->above = t->level = t->snap = 0;
  t->hold_y = 0; t->drive_from = 0; t->drive = 0; t->last_ms = 0;
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* The pitch's one mapping, both ways: distance to semitones over the root, and back (for the ticks). Linear, so the
   notes are evenly spaced, (FAR_D - NEAR_D) / RANGE apart: about 1.6 cm a semitone. */
static float above_at(float d) { return LOW + RANGE * clamp01((FAR_D - d) / (FAR_D - NEAR_D)); }
float theremin_distance(float above) { return FAR_D - (above - LOW) / RANGE * (FAR_D - NEAR_D); }

void theremin_update(Theremin *t, FezSynth *s, const XrHand *left, const XrHand *right, double now_ms) {
  int on = right->valid && right->trigger > ON_TRIGGER;
  if (!on) {
    if (t->playing) {                                      /* let go: the gate shuts, and LPG and DRIVE are the patch's again */
      glide_release(&t->glide, s);
      fez_reg_write(s, REG_DRIVE, t->drive_from);
    }
    t->playing = 0;
    return;
  }
  if (!t->playing) {                                       /* just pulled: this height is the patch's own DRIVE */
    t->hold_y = right->pos.y;
    t->drive_from = fez_reg_read(s, REG_DRIVE);
    t->drive = (float)t->drive_from;
    t->last_ms = now_ms;
  }
  /* 1) pitch: how far the right hand is from the antenna, across the floor (its height does not matter to the pitch) */
  float dx = right->pos.x - t->antenna.x, dz = right->pos.z - t->antenna.z;
  t->above = above_at(sqrtf(dx * dx + dz * dz));
  /* 2) loudness: how high the left hand is over the loop (no left hand: silent) */
  t->level = left->valid ? clamp01((left->pos.y - t->loop.y) / LOOP_SPAN) : 0;
  /* 3) the pull toward the scale: the left trigger */
  t->snap = left->valid ? clamp01(left->trigger) : 0;
  glide_play(&t->glide, s, t->above, t->level, t->snap);
  /* 4) DRIVE: the right hand's height from where it took hold, past the dead zone, then slewed. The slew is a one-pole
        lowpass: each frame DRIVE moves the fraction 1 - e^(-dt / DRIVE_SLEW) of the way to the target, so it reaches
        about two thirds of a jump in DRIVE_SLEW ms however fast the frames come. */
  float dy = right->pos.y - t->hold_y, past = fabsf(dy) - DRIVE_DEAD;
  float target = t->drive_from + (past > 0 ? copysignf(past, dy) / DRIVE_SPAN * 32767 : 0);
  target = target < 0 ? 0 : target > 32767 ? 32767 : target;
  double dt = now_ms - t->last_ms;
  t->drive += (target - t->drive) * (float)(1 - exp(-(dt > 0 ? dt : 0) / DRIVE_SLEW));
  t->last_ms = now_ms;
  int drive = (int)lroundf(t->drive);
  if (drive != fez_reg_read(s, REG_DRIVE)) fez_reg_write(s, REG_DRIVE, drive);
  t->playing = 1;
}

void theremin_draw(const Theremin *t, Scene *sc, const XrHand hands[2]) {
  /* 1) the antenna: a thin upright rod, magenta while it plays (FEZ's colour for movement). While it plays, two collars
        on it: a grey one where the hand took hold (the patch's own DRIVE; the dead zone either side), and a gold one at
        the hand's height, brighter the more DRIVE. */
  Colour rod = t->playing ? scene_ink(COL_MAG, 1) : scene_ink(COL_CYN, 0.5f);
  scene_box(sc, v3(t->antenna.x, t->antenna.y + t->antenna_height / 2, t->antenna.z), v3(0.006f, t->antenna_height / 2, 0.006f), rod);
  if (t->playing && hands[HAND_RIGHT].valid) {
    scene_box(sc, v3(t->antenna.x, t->hold_y, t->antenna.z), v3(0.012f, DRIVE_DEAD, 0.012f), scene_ink(COL_LINE, 0.35f));
    scene_box(sc, v3(t->antenna.x, hands[HAND_RIGHT].pos.y, t->antenna.z), v3(0.014f, 0.003f, 0.014f),
              scene_ink(COL_AMB, 0.3f + 0.7f * t->drive / 32767));
  }
  /* the loop: a ring of small blocks, brighter the louder */
  Colour ring = scene_ink(COL_CYN, 0.4f + 0.6f * (t->playing ? t->level : 0));
  for (int i = 0; i < 24; i++) {
    float a = i * 2 * (float)FEZ_PI / 24;
    scene_box(sc, v3(t->loop.x + t->loop_radius * cosf(a), t->loop.y, t->loop.z + t->loop_radius * sinf(a)), v3(0.008f, 0.004f, 0.008f), ring);
  }
  /* the hands: a small see-through block at each grip, 28 mm across, so it never hides a jack or a cell it is at */
  for (int h = 0; h < 2; h++) {
    if (!hands[h].valid) continue;
    Colour c = h == HAND_RIGHT && t->playing ? scene_ink(COL_GRN, 1) : scene_ink(COL_DIM, 0.6f);
    c.a = 0.4f;
    scene_box(sc, hands[h].pos, v3(0.014f, 0.014f, 0.014f), c);
  }
  /* 2) the notes: on the level line from the antenna out toward the right hand, at the hand's height, a tick at every
        semitone of the range, taller at each octave of STKROOT. Dim until the trigger is pulled; then the line from
        the hand to the antenna is drawn too, the distance that is the pitch. */
  if (hands[HAND_RIGHT].valid) {
    V3 hand = hands[HAND_RIGHT].pos;
    float dx = hand.x - t->antenna.x, dz = hand.z - t->antenna.z, d = sqrtf(dx * dx + dz * dz);
    if (d > 0.001f) {
      float ux = dx / d, uz = dz / d, bright = t->playing ? 1.0f : 0.4f;
      for (int k = 0; k <= (int)RANGE; k++) {
        float above = LOW + k, r = theremin_distance(above);
        int octave = (int)above % 12 == 0;
        V3 at = v3(t->antenna.x + ux * r, hand.y, t->antenna.z + uz * r);
        scene_box(sc, at, v3(0.0015f, octave ? 0.012f : 0.005f, 0.0015f), octave ? scene_ink(COL_AMB, bright) : scene_ink(COL_LINE, 0.6f * bright));
      }
      if (t->playing) scene_segment(sc, hand, v3(t->antenna.x, hand.y, t->antenna.z), 0.0015f, scene_ink(COL_MAG, 0.8f));
    }
  }
}
