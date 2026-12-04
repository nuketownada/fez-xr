/* The theremin: the right hand's distance from an upright antenna is the pitch, the left hand's height over a loop is how
   loud. As on the real instrument, nearer the antenna is higher, and lower toward the loop is quieter.

   It sounds only while the right trigger is held, so hands at rest are silent and the patch's own LPG is left alone the
   rest of the time. The left trigger is the pull toward the scale (the STICKS scale: STKTYPE, STKSCALE over STKROOT):
   let go for every pitch in between, squeeze for the notes. What it plays is core/play.c's glide; this file is only
   where things are and how far apart. */
#ifndef FEZXR_THEREMIN_H
#define FEZXR_THEREMIN_H

#include "play.h"
#include "xr.h"
#include "scene.h"

typedef struct {
  V3 antenna;                 /* the foot of the pitch antenna (x and z: where it stands) */
  float antenna_height;
  V3 loop;                    /* the centre of the volume loop (a level ring) */
  float loop_radius;
  PlayGlide glide;
  int playing;                /* the right trigger is held and the right hand is tracked */
  float above, level, snap;   /* what it played last: semitones over the root, loudness 0..1, pull 0..1 (for drawing) */
} Theremin;

void theremin_init(Theremin *t);
/* Each frame, with the synth locked: play from where the hands are. */
void theremin_update(Theremin *t, FezSynth *s, const XrHand *left, const XrHand *right);
void theremin_draw(const Theremin *t, Scene *sc, const XrHand hands[2]);

#endif
