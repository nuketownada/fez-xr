/* FEZ's cellular automaton as a drum in the room: see cellular.h. Distances are in metres, in the local space. */
#include "cellular.h"
#include "palette.h"
#include "gfx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define CELLS       16
#define STEP_ANGLE  (2 * (float)FEZ_PI / CELLS)   /* one cell round the drum */
#define GRAB_ON     0.5f      /* a grip squeezed past this takes hold, and lets go only below GRAB_OFF (as the Lorenz cube) */
#define GRAB_OFF    0.3f
#define CELL_REACH  0.035f    /* a hand this near the middle of a present cell's face is at that cell */
#define TILE_W      0.036f    /* a rule tile's size, and the gap to the next */
#define TILE_H      0.05f
#define TILE_GAP    0.01f
#define TILE_DEPTH  0.06f     /* a hand this far in front of or behind the tiles is still at one */
#define DRUM_MARGIN 0.05f     /* the drum can be taken hold of this far outside it */
#define TAP_MS      400.0     /* a squeeze let go within this, the drum not turned, runs one generation */
#define FLASH_MS    150.0

void cellular_init(CellularView *c) {
  memset(c, 0, sizeof *c);
  c->centre = v3(0.85f, -0.12f, -0.5f);  /* to the right of the panel (and of the antenna, as you look), the present row a
                                            little below the eyes */
  c->radius = 0.11f;                      /* about 4.3 cm of the drum's face to a cell */
  c->row_h = 0.018f;
  float d = sqrtf(c->centre.x * c->centre.x + c->centre.z * c->centre.z);
  c->toward = v3(-c->centre.x / d, 0, -c->centre.z / d);           /* from the drum to the origin, where the head began */
  c->across = v3(c->toward.z, 0, -c->toward.x);                    /* your right as you face it: ahead x up */
  c->tiles = v3_add(v3_add(c->centre, v3_scale(c->toward, c->radius + 0.05f)), v3(0, -0.07f, 0));
  c->grab = -1;
}

/* The angle of a cell round the drum, 0 facing you, growing to your left: cell TAP faces you and TAP+1 is to its left,
   as the CELLULAR page draws cell 15 at the left and cell 0 at the right. While the drum is held it is drawn turned with
   the hand, between whole cells. */
static float cell_angle(const CellularView *c, int bit) { return (bit - (c->tap_from + c->turned_by * (c->grab >= 0))) * STEP_ANGLE; }

static V3 round_axis(const CellularView *c, float angle, float r, float height) {   /* a point on a circle round the axis */
  return v3_add(v3_add(c->centre, v3(0, height, 0)), v3_add(v3_scale(c->toward, cosf(angle) * r), v3_scale(c->across, -sinf(angle) * r)));
}

V3 cellular_place(const CellularView *c, int bit, int age) {
  float a = c->grab >= 0 ? cell_angle(c, bit) : (bit - c->tap) * STEP_ANGLE;
  return round_axis(c, a, c->radius, age * c->row_h);
}

/* The tiles run left to right as a picture of the rule would: by the pattern as you see it, 111 first, 000 last. The
   picture draws a cell's lower-numbered neighbour on its right, and FEZ's rule calls that one "left" (the pattern is
   left*4 + me*2 + right), so the bit a tile shows is its seen pattern read backwards. */
int cellular_tile_bit(int k) {
  int seen = 7 - k;                                               /* the pattern as you see it, left cell the high bit */
  return ((seen & 1) << 2) | (seen & 2) | (seen >> 2);
}

V3 cellular_tile(const CellularView *c, int k) {
  float x = (k - 3.5f) * (TILE_W + TILE_GAP);
  return v3_add(c->tiles, v3_scale(c->across, x));
}

static float angle_of(const CellularView *c, V3 p) {              /* a point's angle round the axis, as cell_angle counts */
  V3 d = v3_sub(p, c->centre);
  return atan2f(-v3_dot(d, c->across), v3_dot(d, c->toward));
}

static float level_distance(const CellularView *c, V3 p) {        /* from the axis, ignoring height */
  V3 d = v3_sub(p, c->centre);
  float a = v3_dot(d, c->across), t = v3_dot(d, c->toward);
  return sqrtf(a * a + t * t);
}

/* What a hand at p is at: a rule tile first, then a cell of the present row, then the drum. */
static int what_is_at(const CellularView *c, V3 p, int *index) {
  for (int k = 0; k < 8; k++) {
    V3 d = v3_sub(p, cellular_tile(c, k));
    if (fabsf(v3_dot(d, c->across)) < (TILE_W + TILE_GAP) / 2 && fabsf(d.y) < TILE_H / 2 + 0.02f && fabsf(v3_dot(d, c->toward)) < TILE_DEPTH) {
      *index = k;
      return CA_AT_TILE;
    }
  }
  int best = -1;
  float best_d = CELL_REACH;
  for (int b = 0; b < CELLS; b++) {
    float d = v3_len(v3_sub(p, cellular_place(c, b, 0)));
    if (d < best_d) { best_d = d; best = b; }
  }
  if (best >= 0) { *index = best; return CA_AT_CELL; }
  float h = p.y - c->centre.y;
  if (level_distance(c, p) < c->radius + DRUM_MARGIN && h > -c->row_h && h < CELLULAR_ROWS * c->row_h) { *index = 0; return CA_AT_DRUM; }
  return CA_AT_NOTHING;
}

static float wrap_angle(float a) {                                 /* into -pi..pi */
  while (a > (float)FEZ_PI) a -= 2 * (float)FEZ_PI;
  while (a < -(float)FEZ_PI) a += 2 * (float)FEZ_PI;
  return a;
}

void cellular_update(CellularView *c, FezSynth *s, const XrHand hands[2], double now_ms) {
  /* 1) births at the watched cell since the last look: each generation the synth ran (it keeps the last FEZ_RING rows),
        a dead watched cell coming alive. The synth fires the pulser itself; this only lights the column. */
  int tap = s->ca.tap;
  if (c->seen && s->ca.gen != c->gen) {
    unsigned k = c->gen, end = s->ca.gen;
    int prev = c->row;
    if (end - k > FEZ_RING - 1) { k = end - (FEZ_RING - 1); prev = s->ca.hist[(k - 1) % FEZ_RING]; }   /* older rows are gone */
    for (; k != end; k++) {
      int r = s->ca.hist[k % FEZ_RING];
      if (!((prev >> tap) & 1) && ((r >> tap) & 1) && s->ca.trig < 4) c->flash_until = now_ms + FLASH_MS;
      prev = r;
    }
  }

  /* 2) the hands: what each is at, and a grip squeezed there acts on it */
  for (int h = 0; h < 2; h++) {
    const XrHand *hand = &hands[h];
    int was = c->squeezing[h];
    c->squeezing[h] = hand->valid && (was ? hand->squeeze > GRAB_OFF : hand->squeeze > GRAB_ON);
    c->at[h] = hand->valid ? what_is_at(c, hand->pos, &c->at_index[h]) : CA_AT_NOTHING;
    if (c->squeezing[h] && !was) {
      if (c->at[h] == CA_AT_TILE)
        fez_reg_write(s, REG_CARULE, s->ca.rule ^ (1 << cellular_tile_bit(c->at_index[h])));
      else if (c->at[h] == CA_AT_CELL)
        fez_reg_write(s, REG_CAROW, s->ca.row ^ (1 << c->at_index[h]));
      else if (c->at[h] == CA_AT_DRUM && c->grab < 0) {
        c->grab = h;
        c->grab_angle = angle_of(c, hand->pos);
        c->turned_by = 0;
        c->tap_from = tap;
        c->turned = 0;
        c->grab_ms = now_ms;
      }
    }
    if (c->grab == h && !c->squeezing[h]) {                       /* let go: a quick squeeze that did not turn it steps */
      if (!c->turned && now_ms - c->grab_ms < TAP_MS) fez_reg_write(s, REG_CASTEP, 1);
      c->grab = -1;
    }
  }

  /* 3) turning: the drum follows the hand round the axis (near the axis the angle means little, so it waits), and the cell
        nearest to facing you becomes the watched one. Turning the drum's surface to your right brings the cells on the
        left round to the front. */
  if (c->grab >= 0) {
    V3 p = hands[c->grab].pos;
    if (level_distance(c, p) > 0.03f) {
      float a = angle_of(c, p);
      c->turned_by += -wrap_angle(a - c->grab_angle) / STEP_ANGLE;
      c->grab_angle = a;
    }
    if (fabsf(c->turned_by) > 0.5f) c->turned = 1;
    int want = ((c->tap_from + (int)floorf(c->turned_by + 0.5f)) % CELLS + CELLS) % CELLS;
    if (want != s->ca.tap) fez_reg_write(s, REG_CATAP, want);
  }

  /* 4) what was seen, for next time and for drawing */
  c->gen = s->ca.gen;
  c->row = s->ca.row;
  c->seen = 1;
  c->rule = s->ca.rule; c->tap = s->ca.tap; c->trig = s->ca.trig;
  c->alive = fez_reg_read(s, REG_CACOUNT);
}

/* ---------------------------------------------------------------- drawing */

static Colour scaled(Colour k, float f) { Colour r = { k.r * f, k.g * f, k.b * f, 1 }; return r; }

static int hand_at(const CellularView *c, int what, int index) {
  for (int h = 0; h < 2; h++) if (c->at[h] == what && c->at_index[h] == index && c->grab < 0) return 1;
  return 0;
}

void cellular_draw(const CellularView *c, Scene *sc, const uint16_t *hist, int n, double now_ms) {
  float half_w = c->radius * STEP_ANGLE * 0.4f, half_h = c->row_h * 0.4f;   /* a cell's face, with a gap round it */
  V3 up = v3(0, 1, 0);
  /* 1) the cells: the present row in gold, older rows cyan, dimmer with age; cells on the far side darker, so the drum
        reads as round */
  for (int age = 0; age < CELLULAR_ROWS && age < n; age++) {
    int bits = hist[n - 1 - age];
    Colour ink = age == 0 ? scene_ink(COL_AMB, 1) : scene_ink(COL_CYN, 1 - 0.8f * age / CELLULAR_ROWS);
    for (int b = 0; b < CELLS; b++) {
      if (!((bits >> b) & 1)) continue;
      float a = c->grab >= 0 ? cell_angle(c, b) : (b - c->tap) * STEP_ANGLE;
      V3 tangent = v3_add(v3_scale(c->toward, -sinf(a)), v3_scale(c->across, -cosf(a)));
      float facing = 0.35f + 0.65f * (cosf(a) + 1) / 2;
      scene_quad(sc, cellular_place(c, b, age), v3_scale(tangent, half_w), v3_scale(up, half_h), scaled(ink, facing));
    }
  }
  /* 2) the watched column: a strip just inside the drum behind its cells, magenta for a moment at each birth */
  float ta = c->grab >= 0 ? cell_angle(c, c->tap) : 0;
  V3 strip = round_axis(c, ta, c->radius - 0.004f, (CELLULAR_ROWS - 1) * c->row_h / 2);
  V3 tangent = v3_add(v3_scale(c->toward, -sinf(ta)), v3_scale(c->across, -cosf(ta)));
  Colour column = now_ms < c->flash_until ? scene_ink(COL_MAG, 1) : scene_ink(COL_SEL, 0.5f);
  scene_quad(sc, strip, v3_scale(tangent, half_w * 1.1f), v3_scale(up, CELLULAR_ROWS * c->row_h / 2), column);
  /* 3) the drum's rims, top and bottom: gold while held, brighter while a hand can take hold */
  int over = c->grab < 0 && (c->at[0] == CA_AT_DRUM || c->at[1] == CA_AT_DRUM);
  Colour rim = c->grab >= 0 ? scene_ink(COL_AMB, 1) : scene_ink(COL_LINE, over ? 0.9f : 0.35f);
  for (int i = 0; i < 32; i++) {
    float a0 = i * 2 * (float)FEZ_PI / 32, a1 = (i + 1) * 2 * (float)FEZ_PI / 32;
    for (int top = 0; top < 2; top++) {
      float y = top ? (CELLULAR_ROWS - 0.5f) * c->row_h : -0.5f * c->row_h;
      scene_segment(sc, round_axis(c, a0, c->radius, y), round_axis(c, a1, c->radius, y), 0.002f, rim);
    }
  }
  /* 4) a present cell a hand is at: a frame behind it */
  for (int b = 0; b < CELLS; b++)
    if (hand_at(c, CA_AT_CELL, b)) {
      float a = (b - c->tap) * STEP_ANGLE;
      V3 tg = v3_add(v3_scale(c->toward, -sinf(a)), v3_scale(c->across, -cosf(a)));
      scene_quad(sc, round_axis(c, a, c->radius - 0.002f, 0), v3_scale(tg, half_w * 1.3f), v3_scale(up, half_h * 1.6f), scene_ink(COL_SEL, 1));
    }
  /* 5) the rule tiles: three neighbours as they look on the drum, and beneath, what they make (gold: alive) */
  float cw = TILE_W / 3;
  for (int k = 0; k < 8; k++) {
    V3 t = cellular_tile(c, k);
    int bit = cellular_tile_bit(k), seen = 7 - k, makes = (c->rule >> bit) & 1;
    V3 back = v3_sub(t, v3_scale(c->toward, 0.002f));
    scene_quad(sc, back, v3_scale(c->across, TILE_W / 2), v3_scale(up, TILE_H / 2), scene_ink(hand_at(c, CA_AT_TILE, k) ? COL_SEL : COL_PNL, 1));
    for (int j = 0; j < 3; j++) {
      int alive = (seen >> (2 - j)) & 1;
      V3 p = v3_add(v3_add(t, v3_scale(c->across, (j - 1) * cw)), v3(0, TILE_H / 4, 0));
      scene_quad(sc, p, v3_scale(c->across, cw * 0.4f), v3_scale(up, cw * 0.4f), alive ? scene_ink(COL_CYN, 1) : scene_ink(COL_LINE, 0.5f));
    }
    V3 m = v3_add(t, v3(0, -TILE_H / 4, 0));
    scene_quad(sc, m, v3_scale(c->across, cw * 0.4f), v3_scale(up, cw * 0.4f), makes ? scene_ink(COL_AMB, 1) : scene_ink(COL_LINE, 0.5f));
  }
  /* 6) the plate under the tiles */
  uint32_t *px = scene_label(sc, v3_add(c->tiles, v3(0, -TILE_H / 2 - 0.035f, 0)), c->across, 0.20f);
  if (!px) return;
  Canvas cv = { px, SCENE_LABEL_W, SCENE_LABEL_H, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H };
  char buf[32];
  uint32_t name = gfx_colour(COL_CYN), value = gfx_colour(COL_FG), held = gfx_colour(c->grab >= 0 ? COL_AMB : COL_FG);
  gfx_fill(&cv, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H, gfx_colour(COL_BG));
  gfx_frame(&cv, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H, gfx_colour(COL_LINE));
  gfx_text(&cv, 8, 5, "RULE", 3, name);    snprintf(buf, sizeof buf, "%3d", c->rule);  gfx_text(&cv, 8 + 5 * 15, 5, buf, 3, value);
  gfx_text(&cv, 8 + 10 * 15, 5, "TAP", 3, name); snprintf(buf, sizeof buf, "%2d", c->tap); gfx_text(&cv, 8 + 14 * 15, 5, buf, 3, held);
  gfx_text(&cv, 8, 34, "LIVE", 3, name);   snprintf(buf, sizeof buf, "%3d", c->alive); gfx_text(&cv, 8 + 5 * 15, 34, buf, 3, value);
  gfx_text(&cv, 8 + 10 * 15, 34, "TRIG", 3, name);
  if (c->trig < 4) snprintf(buf, sizeof buf, "P%d", c->trig); else snprintf(buf, sizeof buf, "-");
  gfx_text(&cv, 8 + 15 * 15, 34, buf, 3, value);
}
