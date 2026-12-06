/* The scope arc (src/scope_arc.c): where the half circle is, and where it starts reading the samples. No headset or GPU:
   the drawing is not called. `make test` runs it. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "scope_arc.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static float ring[2 * SCOPE_RING];

/* the ring as the audio thread leaves it after `head` frames of a sine of `period` frames (left), its opposite (right) */
static void fill_sine(unsigned head, float period) {
  for (unsigned n = head - SCOPE_RING; n != head; n++) {
    float v = 0.8f * sinf(2 * (float)FEZ_PI * (float)n / period);
    ring[2 * (n & (SCOPE_RING - 1))] = v;
    ring[2 * (n & (SCOPE_RING - 1)) + 1] = -v;
  }
}

int main(void) {
  ScopeArc a;
  scope_arc_init(&a);

  /* 1) the half circle: its ends beside your ears at base height, its front straight ahead, higher and past the panel */
  V3 l = scope_arc_point(&a, 0, 0), front = scope_arc_point(&a, 0.5f, 0), r = scope_arc_point(&a, 1, 0);
  CHECK(fabsf(l.x + a.radius) < 1e-4f && fabsf(l.y - a.base_y) < 1e-4f && fabsf(l.z) < 1e-4f, "t 0 is beside your left ear");
  CHECK(fabsf(r.x - a.radius) < 1e-4f && fabsf(r.y - a.base_y) < 1e-4f && fabsf(r.z) < 1e-4f, "t 1 is beside your right ear");
  CHECK(fabsf(front.x) < 1e-4f && front.z < -2.0f, "the middle is straight ahead, past the panel (1 m away)");
  CHECK(fabsf(front.y - a.base_y - a.radius * sinf(a.tilt)) < 1e-4f, "and raised by radius * sin(tilt)");
  int rising = 1, level = 1;
  for (int i = 1; i <= 50; i++) {
    float t0 = (i - 1) / 100.0f, t1 = i / 100.0f;
    if (scope_arc_point(&a, t1, 0).y <= scope_arc_point(&a, t0, 0).y) rising = 0;
    if (fabsf(scope_arc_point(&a, t1, 0).y - scope_arc_point(&a, 1 - t1, 0).y) > 1e-4f) level = 0;
  }
  CHECK(rising && level, "it rises from each end to the middle, the same on both sides");
  int round = 1;
  V3 centre = v3(0, a.base_y, 0);                                 /* straight above you, level with the ends */
  for (int i = 0; i <= 20; i++) if (fabsf(v3_len(v3_sub(scope_arc_point(&a, i / 20.0f, 0), centre)) - a.radius) > 1e-4f) round = 0;
  CHECK(round, "every point is the radius from its centre, above you");
  /* the lanes' up: square to the arc, leaning toward you at the front and straight up at the ends */
  V3 up_front = v3_sub(scope_arc_point(&a, 0.5f, 1), front), up_end = v3_sub(scope_arc_point(&a, 0, 1), l);
  V3 along = v3_sub(scope_arc_point(&a, 0.501f, 0), scope_arc_point(&a, 0.499f, 0));
  CHECK(fabsf(v3_len(up_front) - 1) < 1e-4f && fabsf(v3_dot(up_front, along)) < 1e-5f && fabsf(v3_dot(up_front, v3_sub(front, centre))) < 1e-4f,
        "a lift is square to the arc, and to the line from its centre to it");
  CHECK(up_front.y > 0 && up_front.z > 0, "at the front it is up and toward you: the lanes face down at you");
  CHECK(fabsf(up_end.y - cosf(a.tilt)) < 1e-4f && fabsf(up_end.x) < 1e-4f, "at the ends it has no part across");
  /* at the front, the right lane's zero line is well above the panel's top edge as you see it (16 degrees up), and even a
     full-scale dip (zero line 0.205 below the arc, 0.19 more) only comes down to it; the top stays under 1.45 m */
  V3 zero_r = scope_arc_point(&a, 0.5f, -0.205f), low = scope_arc_point(&a, 0.5f, -0.205f - 0.19f), top = scope_arc_point(&a, 0.5f, 0.395f);
  CHECK(atan2f(zero_r.y, -zero_r.z) > 19 * (float)FEZ_PI / 180, "the right lane's zero line clears the panel");
  CHECK(atan2f(low.y, -low.z) > 15.5f * (float)FEZ_PI / 180, "a full-scale dip at the front just meets the panel's edge");
  CHECK(top.y < 1.5f, "the top of the left lane is lower than before (1.53 m)");

  /* 2) the start: a rising zero crossing in the left channel, at least SHOWN back, so a steady tone holds still */
  unsigned head = 100000;
  fill_sine(head, 100);                                           /* crossings rise at every multiple of 100 */
  unsigned s = scope_arc_start(ring, head);
  CHECK(head - s >= SCOPE_ARC_SHOWN && head - s < 2 * SCOPE_ARC_SHOWN, "the start leaves SHOWN samples to draw");
  CHECK(s % 100 == 0, "and is a rising crossing of the left channel");
  fill_sine(head + 37, 100);
  CHECK(scope_arc_start(ring, head + 37) % 100 == 0, "37 frames later: the same phase, so the trace holds still");
  /* the right channel is ignored for the trigger: there it falls */
  CHECK(ring[2 * ((s - 1) & (SCOPE_RING - 1)) + 1] > 0 && ring[2 * (s & (SCOPE_RING - 1)) + 1] <= 0, "the right channel falls there: the left decides");
  memset(ring, 0, sizeof ring);
  CHECK(scope_arc_start(ring, head) == head - SCOPE_ARC_SHOWN, "silence: the newest SHOWN samples");
  fill_sine(head, 5000);                                         /* too slow to cross within the search */
  unsigned slow = scope_arc_start(ring, head);
  int crossing_in_window = 0;
  for (unsigned b = SCOPE_ARC_SHOWN; b < 2 * SCOPE_ARC_SHOWN; b++) if ((head - b) % 5000 == 0) crossing_in_window = 1;
  CHECK(crossing_in_window || slow == head - SCOPE_ARC_SHOWN, "a tone with no crossing in reach: the newest samples");
  /* head wrapping past 2^32 is fine: the ring indexes are masked and the search is by difference */
  fill_sine(50, 100);
  CHECK((50 - scope_arc_start(ring, 50)) >= SCOPE_ARC_SHOWN, "a head near zero (just started, or wrapped) still works");

  if (fails) { printf("%d scope arc test(s) failed\n", fails); return 1; }
  printf("scope arc tests ok\n");
  return 0;
}
