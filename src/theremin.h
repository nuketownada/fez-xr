/* The theremin: the right hand's distance from an upright antenna is the pitch, the left hand's height over a loop is how
   loud. As on the real instrument, nearer the antenna is higher, and lower toward the loop is quieter.

   It sounds only while the right trigger is held, so hands at rest are silent and the patch's own LPG is left alone the
   rest of the time. The left trigger is the pull toward the scale (the STICKS scale: STKTYPE, STKSCALE over STKROOT):
   let go for every pitch in between, squeeze for the notes. What it plays is the glide (glide.c); this file is only
   where things are and how far apart.

   The right hand's height along the antenna is DRIVE (the mixer's overdrive), relative to where the trigger was
   pulled, like a knob: pull at any height and it starts at the patch's own DRIVE; raise the hand for more, lower it for
   less. A little movement either way does nothing (hands drift up and down while they play), and DRIVE follows the
   hand with a short slew. Letting go puts the patch's DRIVE back. While the trigger is held DRIVE is the theremin's,
   as PITCH and LPG are: a block writing it at the same time loses. */
#ifndef FEZXR_THEREMIN_H
#define FEZXR_THEREMIN_H

#include "glide.h"
#include "xr.h"
#include "scene.h"

typedef struct {
  V3 antenna;                 /* the foot of the pitch antenna (x and z: where it stands) */
  float antenna_height;
  V3 loop;                    /* the centre of the volume loop (a level ring) */
  float loop_radius;
  Glide glide;
  int playing;                /* the right trigger is held and the right hand is tracked */
  float above, level, snap;   /* what it played last: semitones over the root, loudness 0..1, pull 0..1 (for drawing) */
  float hold_y;               /* the right hand's height when the trigger was pulled: the patch's own DRIVE */
  int drive_from;             /* the patch's DRIVE then, put back on letting go */
  float drive;                /* DRIVE as it is now, slewing toward where the hand asks (0..32767) */
  double last_ms;             /* the last update, for the slew */
} Theremin;

void theremin_init(Theremin *t);
/* Each frame, with the synth locked: play from where the hands are. */
void theremin_update(Theremin *t, FezSynth *s, const XrHand *left, const XrHand *right, double now_ms);
/* How far from the antenna (across the floor, in metres) the right hand plays `above` semitones over STKROOT, with no
   pull toward the scale. The drawing's note ticks stand there. */
float theremin_distance(float above);
void theremin_draw(const Theremin *t, Scene *sc, const XrHand hands[2]);

#endif
