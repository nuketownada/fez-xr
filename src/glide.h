/* A glide: any pitch, any loudness, for a hand that moves freely (the theremin). Each call writes PITCH, with no attack, and
   LPG, so the sound follows the hand. It is only register writes, through FEZ's public calls (fez_reg_write, and
   fez_scale_degree / fez_colour_degree for the pull toward a scale), so it lives here rather than in FEZ's core.

   It uses the STICKS settings: the pitch is in semitones above STKROOT, and the scale it is pulled toward is STKTYPE and
   STKSCALE's, so the stick and the theremin play in the same key.
     above   semitones over STKROOT, fractions welcome, below it too. Not range-checked: the pitch is clamped to PITCH's
             range, and a pitch farther than 200 degrees from the root is played as asked, with no pull.
     level   how far the gate opens, 0..1 (clamped).
     snap    the pull toward the nearest degree, 0..1 (above 1 counts as 1): 0 plays exactly what is asked, 1 all but steps
             from degree to degree, and anything between still slides without jumping.
   Call these with the synth locked, like any other write to it. Like FEZ's own swells it writes LPG; if one of those is
   open at the same moment, the last writer wins. */
#ifndef FEZXR_GLIDE_H
#define FEZXR_GLIDE_H

#include "fez.h"

typedef struct {
  int on;                 /* 1 while LPG is ours: release puts it back to 0 */
  int pitch;              /* the pitch last played (8.8) */
} Glide;

void glide_init(Glide *g);
void glide_play(Glide *g, FezSynth *s, double above, double level, double snap);
void glide_release(Glide *g, FezSynth *s);   /* shut the gate it opened (and only if it did) */

#endif
