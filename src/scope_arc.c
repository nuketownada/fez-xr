/* FEZ's SCOPE along a half circle around you: see scope_arc.h. Distances are in metres, in the local space (the origin
   is where the head was when the session began, y up, -z ahead). */
#include "scope_arc.h"
#include "palette.h"
#include "gfx.h"
#include <math.h>
#include <stdio.h>

#define SEARCH     (2 * SCOPE_ARC_SHOWN)  /* how far back to look for the trigger, as FEZ's tab does */
#define SEGMENTS   512        /* straight pieces along the arc for each trace: two samples each */
#define RAIL_SEGS  64         /* ... and for the zero and half lines, which are smooth */
#define LANE_GAP   0.205f     /* each lane's zero line, this far above (left) or below (right) the arc */
#define LANE_HALF  0.19f      /* a full-scale sample (1.0) reaches this far from its zero line: at full scale the two
                                 lanes come within 3 cm of each other */
#define CORE_W     0.006f     /* the beam: a bright core this far either side of the trace ... */
#define GLOW_W     0.016f     /* ... in a dimmer glow this far, as FEZ draws its phosphor beam */
#define RAIL_W     0.002f

void scope_arc_init(ScopeArc *a) {
  a->radius = 2.5f;                  /* well behind the panel (1 m away) */
  a->tilt = 20 * (float)FEZ_PI / 180;
  a->base_y = 0.22f;                 /* the ends a little over eye height; the front rises radius * sin(tilt) more, to about
                                        1.08 m, so the top of the left lane is about 1.45 m up and the bottom of the right
                                        one, at full scale, just meets the panel's top edge as you see it */
}

/* The half circle, before tipping, lies level around you: t = 0 is your left (-x), 0.5 straight ahead (-z), 1 your right.
   Tipping it by `tilt` about the x axis (your left-right) lifts the front and leaves the ends where they are:
     level:   (r sin th, 0, -r cos th)          th = (t - 0.5) * pi, from -90 to +90 degrees
     tipped:  (r sin th, r cos th sin tilt, -r cos th cos tilt)
   Its up, square to the tipped half circle, is (0, cos tilt, sin tilt): straight up tipped toward you by the same angle,
   so at the front the lanes face you as you look up at them. */
V3 scope_arc_point(const ScopeArc *a, float t, float lift) {
  float th = (t - 0.5f) * (float)FEZ_PI, s = sinf(a->tilt), c = cosf(a->tilt);
  V3 on = v3(a->radius * sinf(th), a->base_y + a->radius * cosf(th) * s, -a->radius * cosf(th) * c);
  return v3_add(on, v3(0, lift * c, lift * s));
}

/* Out from you along the tipped half circle at t: things drawn behind the beam are pushed this way, so the beam is in
   front of its own glow, and the glow in front of the rails. */
static V3 outward(const ScopeArc *a, float t, float by) {
  float th = (t - 0.5f) * (float)FEZ_PI;
  return v3(by * sinf(th), by * cosf(th) * sinf(a->tilt), -by * cosf(th) * cosf(a->tilt));
}

unsigned scope_arc_start(const float *ring, unsigned head) {
  unsigned mask = SCOPE_RING - 1;
  for (unsigned back = SCOPE_ARC_SHOWN; back < SEARCH; back++) {
    unsigned i = head - back;
    if (ring[2 * ((i - 1) & mask)] < 0.0f && ring[2 * (i & mask)] >= 0.0f) return i;
  }
  return head - SCOPE_ARC_SHOWN;
}

/* A line along the arc at a fixed lift: a ribbon `half_w` either side, in RAIL_SEGS pieces, set back `back` metres. */
static void rail(const ScopeArc *a, Scene *sc, float lift, float half_w, float back, Colour col) {
  for (int i = 0; i < RAIL_SEGS; i++) {
    float t0 = (float)i / RAIL_SEGS, t1 = (float)(i + 1) / RAIL_SEGS;
    V3 p0 = v3_add(scope_arc_point(a, t0, lift), outward(a, t0, back)), p1 = v3_add(scope_arc_point(a, t1, lift), outward(a, t1, back));
    V3 up = v3_sub(scope_arc_point(a, t0, lift + half_w), scope_arc_point(a, t0, lift));
    scene_quad(sc, v3_scale(v3_add(p0, p1), 0.5f), v3_scale(v3_sub(p1, p0), 0.5f), up, col);
  }
}

/* One ear's lane: the zero line, then the beam, glow first and core in front. Like FEZ's tab, the beam is thickened up
   and down (along the arc's up), not square to the trace. FEZ's tab also draws lines at plus and minus one half; here
   they are left out, so the two lanes' waves can run nearly into each other (Josh, 5 Dec 2026). ch: 0 left, 1 right. */
static void lane(const ScopeArc *a, Scene *sc, const float *ring, unsigned start, int ch, float zero, int colour) {
  rail(a, sc, zero, RAIL_W, 0.02f, scene_ink(COL_LINE, 1));
  unsigned mask = SCOPE_RING - 1;
  for (int pass = 0; pass < 2; pass++) {
    float half_w = pass == 0 ? GLOW_W : CORE_W, back = pass == 0 ? 0.01f : 0;
    Colour col = pass == 0 ? scene_ink(colour, 0.35f) : scene_ink(colour, 1);
    V3 prev = v3(0, 0, 0);
    for (int i = 0; i <= SEGMENTS; i++) {
      float t = (float)i / SEGMENTS;
      float v = ring[2 * ((start + (unsigned)(i * SCOPE_ARC_SHOWN / SEGMENTS)) & mask) + ch];
      v = v > 1 ? 1 : v < -1 ? -1 : v;
      V3 p = v3_add(scope_arc_point(a, t, zero + v * LANE_HALF), outward(a, t, back));
      if (i > 0) {
        V3 up = v3_sub(scope_arc_point(a, t, half_w), scope_arc_point(a, t, 0));
        scene_quad(sc, v3_scale(v3_add(prev, p), 0.5f), v3_scale(v3_sub(p, prev), 0.5f), up, col);
      }
      prev = p;
    }
  }
}

void scope_arc_draw(const ScopeArc *a, Scene *sc, const float *ring, unsigned head, float peak) {
  if (!ring) return;
  /* 1) where to start: both lanes from the same sample, so a time difference between the ears shows as a shift */
  unsigned start = scope_arc_start(ring, head);
  /* 2) the two lanes, left above the arc and right below it, in the tab's colours */
  lane(a, sc, ring, start, 0, LANE_GAP, COL_GRN);
  lane(a, sc, ring, start, 1, -LANE_GAP, COL_CYN);
  /* 3) the plate at the front, over the left lane, like the tab's header (under the right lane it would be behind the panel) */
  V3 over = scope_arc_point(a, 0.5f, LANE_GAP + LANE_HALF + 0.08f);
  uint32_t *px = scene_label(sc, over, v3(1, 0, 0), 0.45f);
  if (!px) return;
  Canvas cv = { px, SCENE_LABEL_W, SCENE_LABEL_H, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H };
  char buf[32];
  gfx_fill(&cv, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H, gfx_colour(COL_BG));
  gfx_frame(&cv, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H, gfx_colour(COL_LINE));
  gfx_text(&cv, 8, 5, "SCOPE", 3, gfx_colour(COL_AMB));
  snprintf(buf, sizeof buf, "%.0f ms", SCOPE_ARC_SHOWN * 1000.0 / FEZ_SAMPLE_RATE);
  gfx_text(&cv, 8 + 8 * 15, 5, buf, 3, gfx_colour(COL_DIM));
  gfx_text(&cv, 8, 34, "PEAK", 3, gfx_colour(COL_CYN));
  snprintf(buf, sizeof buf, "%.2f", peak);
  gfx_text(&cv, 8 + 5 * 15, 34, buf, 3, gfx_colour(COL_FG));
  gfx_text(&cv, 8 + 11 * 15, 34, "L", 3, gfx_colour(COL_GRN));
  gfx_text(&cv, 8 + 13 * 15, 34, "R", 3, gfx_colour(COL_CYN));
}
