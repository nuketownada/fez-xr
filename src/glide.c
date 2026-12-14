/* A glide: see glide.h. */
#include "glide.h"
#include <math.h>
#include <string.h>

void glide_init(Glide *g) { memset(g, 0, sizeof *g); }

/* Degree k (any integer) of the STICKS scale or colour, as 8.8 above STKROOT: the same degrees the stick plays, read as
   FEZ's stick reads them (play.c). STKSCALE is a colour (0..15) when STKTYPE is 1, else a scale number 0xGI, a group and a
   scale in it, which FEZ wraps round itself (since FEZ 0.10.1; before, a scale above 7 counted as 7). */
static int degree(FezSynth *s, int k) {
  int scale = fez_reg_read(s, REG_STKSCALE);
  return fez_reg_read(s, REG_STKTYPE) ? fez_colour_degree(scale & 15, k) : fez_scale_degree(scale, k);
}

/* The pull toward the scale. x is the pitch asked for (8.8 above the root). Between the two degrees either side of it,
   t (0 at the lower, 1 at the upper) is bent by a curve that is flat near each degree and steep half way between them:
     t < 0.5:  0.5 * (2t)^p        t >= 0.5:  1 - 0.5 * (2 - 2t)^p
   p = 1 leaves t alone (snap 0: every pitch exactly as asked). As p grows the curve spends longer near the degrees and
   crosses quickly from one to the next, but it never jumps, so a slide stays a slide (snap 1: p = 7, nearly a staircase). */
static double pull(FezSynth *s, double x, double snap) {
  if (snap <= 0) return x;
  /* 1) the degrees either side: lo <= x < hi. Degrees rise with k, so walk from a guess. */
  double guess = floor(x / 256.0 / 2);                           /* a first guess (about two semitones a degree) ... */
  int k = guess < -200 ? -200 : guess > 200 ? 200 : (int)guess;  /* ... kept inside the 200 degrees either side we walk */
  while (k > -200 && degree(s, k) > x) k--;                      /* then walk down or up to the right place */
  while (k < 200 && degree(s, k + 1) <= x) k++;
  double lo = degree(s, k), hi = degree(s, k + 1);
  /* Past the walk's ends x is not between lo and hi, and t below would leave 0..1, where pow() of a negative number gives
     nonsense or NaN. So out there it is played as asked. */
  if (hi <= lo || x < lo || x > hi) return x;
  /* 2) bend the place between them */
  double t = (x - lo) / (hi - lo), p = 1 + 6 * (snap > 1 ? 1 : snap);
  t = t < 0.5 ? 0.5 * pow(2 * t, p) : 1 - 0.5 * pow(2 - 2 * t, p);
  return lo + t * (hi - lo);
}

void glide_play(Glide *g, FezSynth *s, double above, double level, double snap) {
  double pitch = fez_reg_read(s, REG_STKROOT) + pull(s, above * 256, snap);
  g->pitch = pitch < 0 ? 0 : pitch > 32767 ? 32767 : (int)lround(pitch);
  fez_reg_write(s, REG_PITCH, g->pitch);
  level = level < 0 ? 0 : level > 1 ? 1 : level;
  fez_reg_write(s, REG_LPG, (int)lround(level * 32767));
  g->on = 1;
}

void glide_release(Glide *g, FezSynth *s) {
  if (g->on) fez_reg_write(s, REG_LPG, 0);
  g->on = 0;
}
