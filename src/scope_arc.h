/* FEZ's SCOPE as a thing in the room: the output waveform drawn along a half circle around you, from beside your left ear
   round the front to beside your right, farther away than the panel. The half circle is tilted about your left-right
   axis, so its ends are a little above your eyes and its middle rises up over the panel, facing down toward you.

   It shows what FEZ's SCOPE tab shows, the same way: 1024 samples (21 ms at 48 kHz) from a rising zero crossing in the
   left channel, so a steady tone holds still; two lanes, left (green) above right (cyan), each with a zero line (but not
   the tab's lines at plus and minus one half), tall enough that full-scale waves nearly meet; time runs from your left
   to your right. A plate at the front gives the window and the peak level, as the tab's header does.

   The samples are the copy the audio thread keeps for the desk's scope (`desk.scope`, `desk.scope_head`): read without
   the lock, as FEZ's tab reads them. */
#ifndef FEZXR_SCOPE_ARC_H
#define FEZXR_SCOPE_ARC_H

#include "fez.h"
#include "desk.h"
#include "scene.h"

#define SCOPE_ARC_SHOWN 1024        /* samples along the arc, as FEZ's SCOPE tab shows */

typedef struct {
  float radius;                     /* metres from you (the origin) to the arc */
  float tilt;                       /* radians: how far the half circle is tipped up at the front */
  float base_y;                     /* the height of its ends, beside your ears */
} ScopeArc;

void scope_arc_init(ScopeArc *a);
/* A point of the arc, whose centre is base_y straight above you: t runs 0 (beside your left ear) to 1 (beside your
   right), through the front at 0.5; `lift` metres
   off the arc along its up (square to the tilted half circle, leaning toward you at the front, straight up at the ends). */
V3 scope_arc_point(const ScopeArc *a, float t, float lift);
/* The first sample to show, as FEZ's tab finds it: a rising zero crossing in the left channel between SHOWN and twice
   that back from `head`; with none (silence, or a tone too low to cross in time), the newest SHOWN samples. `ring` is
   2 * SCOPE_RING floats, interleaved left and right; `head` is how many frames have been written. */
unsigned scope_arc_start(const float *ring, unsigned head);
void scope_arc_draw(const ScopeArc *a, Scene *sc, const float *ring, unsigned head, float peak);

#endif
