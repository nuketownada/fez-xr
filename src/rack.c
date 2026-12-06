/* The patch rack: see rack.h. Distances are in metres, in the local space (the origin where the head began, y up, -z
   ahead). The faceplate is laid out in pixels, as a picture drawn with FEZ's gfx.c, and each jack's place in the room
   comes from its place on the picture (face_point), so the two always agree. */
#include "rack.h"
#include "tables.h"              /* SRC_TABLE, PARAM_TABLE: the matrix's sources and parameters, by name */
#include "regview.h"             /* REG_GROUPS: FEZ's register groups, which are the modules */
#include "palette.h"
#include "gfx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- the faceplate's layout, in pixels of its picture (SCENE_FACE_W x SCENE_FACE_H) */
#define COL_PX     116           /* a column of jacks: room for a seven-letter name under each, with a gap */
#define ROW_PX     120           /* a row of jacks */
#define PAD_PX     8             /* inside a module's edge */
#define GAP_PX     8             /* between modules */
#define TOP_PX     130           /* the first row's jacks, below the module's title */
#define HOLE_PX    18            /* a jack's radius */
#define TEXT_SCALE 3             /* FEZ's 5 x 8 font, three times over: names about 13 mm high */
#define PX_METRES  0.00054f      /* a pixel of the picture in the room: the faceplate is about 1.17 m by 0.31 m */

/* ---- the hands */
#define JACK_REACH 0.04f         /* a hand this near a jack can take hold there */
#define PULL       0.08f         /* a plug pulled this far from its jack comes out */
#define DETENT     (2 * (float)FEZ_PI / 180)   /* the weight stays at 0 for this much turn past it, either way ... */
#define PER_RADIAN (16384 / ((float)FEZ_PI / 2))   /* ... and beyond that a quarter turn is half the weight's range */
#define STEP       4096          /* a small tick in the hand every eighth of the range */

static const XrBuzz BUZZ_REACH  = { 0.15f, 8 };    /* a hand comes to a jack it can take hold of */
static const XrBuzz BUZZ_STEP   = { 0.20f, 6 };    /* a weight passes a step */
static const XrBuzz BUZZ_ZERO   = { 0.60f, 20 };   /* a weight comes to 0 */
static const XrBuzz BUZZ_PLUG   = { 0.50f, 15 };   /* a plug goes in */
static const XrBuzz BUZZ_PULL   = { 0.35f, 12 };   /* a plug comes out */
static const XrBuzz BUZZ_REFUSE = { 0.90f, 80 };   /* a plug will not go in: it would wire one pair twice, or the matrix is full */

/* The modules, left to right: sources, then our MULT and MIXes, then the destinations. A FEZ module is named by its
   register group, as REG_GROUPS (and SRC_TABLE's group column) spell it. */
enum { MOD_FEZ, MOD_MULT, MOD_MIX };
static const struct { int kind; const char *group; } RACK[] = {
  { MOD_FEZ, "LORENZ" }, { MOD_FEZ, "LFO, ENVELOPE, NOISE" }, { MOD_FEZ, "POTS" },
  { MOD_MULT, "MULT" }, { MOD_MIX, "MIX 1" }, { MOD_MIX, "MIX 2" },
  { MOD_FEZ, "VOICE" }, { MOD_FEZ, "MIXER" } };
#define RACK_COUNT ((int)(sizeof RACK / sizeof RACK[0]))
#define MULT_OUTS 4
#define MIX_INS   4

/* The faceplate's picture: here, not in Rack, because it is big (5 MB) and there is one rack. */
static uint32_t face_px[SCENE_FACE_W * SCENE_FACE_H];
static int face_drawn;

/* ---------------------------------------------------------------- layout */

static V3 face_point(const Rack *r, float px, float py) {        /* a point of the picture, in the room */
  float x = (px - SCENE_FACE_W / 2.0f) * r->metres_per_px, y = (SCENE_FACE_H / 2.0f - py) * r->metres_per_px;
  return v3_add(r->centre, v3_add(v3_scale(r->right, x), v3_scale(r->up, y)));
}

static int group_of(int addr) {                                  /* the register group an address is in (see regview.h) */
  int g = -1;
  for (int k = 0; k < REG_GROUP_COUNT; k++)
    if (REG_GROUPS[k].first <= addr && (g < 0 || REG_GROUPS[k].first > REG_GROUPS[g].first)) g = k;
  return g;
}

static void add_jack(Rack *r, int kind, int reg, int unit, const char *name, int col, int row, int module_px) {
  if (r->njacks >= RACK_MAX_JACKS) return;
  Jack *j = &r->jack[r->njacks++];
  j->kind = kind; j->reg = reg; j->unit = unit; j->name = name;
  j->px = module_px + PAD_PX + col * COL_PX + COL_PX / 2;
  j->py = TOP_PX + row * ROW_PX;
  j->pos = face_point(r, (float)j->px, (float)j->py);
}

void rack_init(Rack *r) {
  memset(r, 0, sizeof *r);
  /* 1) where it is: under the panel, at about waist height, tilted back 45 degrees so it faces where the head began. It
        stands behind the theremin's antenna (which is at x 0.40, z -0.40). */
  float tilt = (float)FEZ_PI / 4;
  r->centre = v3(0, -0.62f, -0.65f);
  r->right = v3(1, 0, 0);
  r->up = v3(0, cosf(tilt), -sinf(tilt));                         /* up the slope, leaning away from you */
  r->normal = v3(0, sinf(tilt), cosf(tilt));                      /* out of the face, toward you and up */
  r->metres_per_px = PX_METRES;

  /* 2) the modules and their jacks, left to right. A FEZ module's jacks are its group's sources (outputs) and then its
        parameters (inputs), filling each column top to bottom; a MULT's input sits over its four outputs, a MIX's
        output under its four inputs. */
  int px = GAP_PX, mults = 0, mixes = 0;
  for (int m = 0; m < RACK_COUNT && r->nmodules < RACK_MAX_MODULES; m++) {
    int cols;
    if (RACK[m].kind == MOD_MULT) {
      add_jack(r, JACK_MULT_IN, 0, mults, "IN", 0, 0, px);
      static const char *OUT[MULT_OUTS] = { "OUT 1", "OUT 2", "OUT 3", "OUT 4" };
      for (int k = 0; k < MULT_OUTS; k++) add_jack(r, JACK_MULT_OUT, 0, mults, OUT[k], 1, k, px);
      mults++;
      cols = 2;
    } else if (RACK[m].kind == MOD_MIX) {
      static const char *IN[MIX_INS] = { "IN 1", "IN 2", "IN 3", "IN 4" };
      for (int k = 0; k < MIX_INS; k++) add_jack(r, JACK_MIX_IN, 0, mixes, IN[k], 0, k, px);
      add_jack(r, JACK_MIX_OUT, 0, mixes, "OUT", 1, RACK_ROWS - 1, px);
      mixes++;
      cols = 2;
    } else {
      int n = 0;
      for (int i = 1; i < SRC_COUNT; i++)                          /* row 0 of SRC_TABLE is "none" */
        if (!strcmp(SRC_TABLE[i].group, RACK[m].group)) { add_jack(r, JACK_SOURCE, i, 0, SRC_TABLE[i].name, n / RACK_ROWS, n % RACK_ROWS, px); n++; }
      for (int i = 0; i < PARAM_COUNT; i++) {
        int a = PARAM_TABLE[i].addr, g = group_of(a);
        if (a != REG_GATE && g >= 0 && !strcmp(REG_GROUPS[g].name, RACK[m].group)) { add_jack(r, JACK_DEST, a, 0, PARAM_TABLE[i].name, n / RACK_ROWS, n % RACK_ROWS, px); n++; }
      }
      cols = n ? (n + RACK_ROWS - 1) / RACK_ROWS : 1;
    }
    Module *mod = &r->module[r->nmodules++];
    mod->title = RACK[m].group; mod->px = px; mod->pw = cols * COL_PX + 2 * PAD_PX;
    px += mod->pw + GAP_PX;
  }
  for (int i = 0; i < RACK_MAX_CABLES; i++) r->cable[i].jack[0] = r->cable[i].jack[1] = -1;
  for (int h = 0; h < 2; h++) { r->hold[h].cable = -1; r->twist[h].cable = -1; r->hover[h] = -1; }
  r->nseen = -1;
}

int rack_source_jack(const Rack *r, int src) {
  for (int j = 0; j < r->njacks; j++) if (r->jack[j].kind == JACK_SOURCE && r->jack[j].reg == src) return j;
  return -1;
}
int rack_dest_jack(const Rack *r, int addr) {
  for (int j = 0; j < r->njacks; j++) if (r->jack[j].kind == JACK_DEST && r->jack[j].reg == addr) return j;
  return -1;
}
int rack_unit_jack(const Rack *r, int kind, int unit, int k) {
  for (int j = 0; j < r->njacks; j++) if (r->jack[j].kind == kind && r->jack[j].unit == unit && k-- == 0) return j;
  return -1;
}

static int is_output(int kind) { return kind <= JACK_MIX_OUT; }

/* ---------------------------------------------------------------- cables, and the routes they make */

static int cable_at(const Rack *r, int j) {                       /* the cable in a jack, or -1 */
  for (int c = 0; c < RACK_MAX_CABLES; c++)
    if (r->cable[c].used && (r->cable[c].jack[END_OUT] == j || r->cable[c].jack[END_IN] == j)) return c;
  return -1;
}

static int new_cable(Rack *r, int out, int in, int w) {
  for (int c = 0; c < RACK_MAX_CABLES; c++)
    if (!r->cable[c].used) { Cable k = { 1, { out, in }, w }; r->cable[c] = k; return c; }
  return -1;
}

static void remove_cable(Rack *r, int c) {
  r->cable[c].used = 0;
  r->cable[c].jack[END_OUT] = r->cable[c].jack[END_IN] = -1;
  for (int h = 0; h < 2; h++) {
    if (r->hold[h].cable == c) r->hold[h].cable = -1;
    if (r->twist[h].cable == c) r->twist[h].cable = -1;
  }
}

/* Can a cable join an output of this kind to an input of that kind? A MULT takes only a source, so a source reaches
   every MULT output unchanged; a MIX takes a source or a MULT's output, and goes only to a destination. So there is no
   loop, and there is one weight on every way from a source to a destination. */
static int can_join(int out_kind, int in_kind) {
  if (in_kind == JACK_MULT_IN) return out_kind == JACK_SOURCE;
  if (in_kind == JACK_MIX_IN) return out_kind == JACK_SOURCE || out_kind == JACK_MULT_OUT;
  return in_kind == JACK_DEST;
}

/* The source that reaches an output jack: its own, or for a MULT's output the source plugged into that MULT. 0 if none. */
static int source_of(const Rack *r, int out) {
  if (out < 0) return 0;
  const Jack *j = &r->jack[out];
  if (j->kind == JACK_SOURCE) return j->reg;
  if (j->kind != JACK_MULT_OUT) return 0;
  int c = cable_at(r, rack_unit_jack(r, JACK_MULT_IN, j->unit, 0));
  return c >= 0 && r->cable[c].jack[END_OUT] >= 0 ? source_of(r, r->cable[c].jack[END_OUT]) : 0;
}

/* Does this cable's plug hold a weight? Yes where it goes into a destination (straight from a source or a MULT) or into
   a MIX; a MIX's own output and a cable into a MULT carry what comes in unchanged. */
static int carries_weight(const Rack *r, int c) {
  int in = r->cable[c].jack[END_IN], out = r->cable[c].jack[END_OUT];
  if (in < 0) return 0;
  if (r->jack[in].kind == JACK_MIX_IN) return 1;
  return r->jack[in].kind == JACK_DEST && (out < 0 || r->jack[out].kind != JACK_MIX_OUT);
}

int rack_routes(const Rack *r, RackRoute *out) {
  int n = 0;
  for (int c = 0; c < RACK_MAX_CABLES; c++) {
    const Cable *k = &r->cable[c];
    if (!k->used || k->jack[END_IN] < 0 || k->jack[END_OUT] < 0 || r->jack[k->jack[END_IN]].kind != JACK_DEST) continue;
    int dst = r->jack[k->jack[END_IN]].reg;
    const Jack *from = &r->jack[k->jack[END_OUT]];
    if (from->kind == JACK_MIX_OUT) {                              /* a MIX: one route for each of its inputs with a source */
      for (int i = 0; i < MIX_INS; i++) {
        int c2 = cable_at(r, rack_unit_jack(r, JACK_MIX_IN, from->unit, i)), src = c2 >= 0 ? source_of(r, r->cable[c2].jack[END_OUT]) : 0;
        if (src) { RackRoute rt = { src, dst, r->cable[c2].w, c2 }; out[n++] = rt; }
      }
    } else {
      int src = source_of(r, k->jack[END_OUT]);
      if (src) { RackRoute rt = { src, dst, k->w, c }; out[n++] = rt; }
    }
  }
  return n;
}

static int find_pair(const RackRoute *list, int n, int src, int dst) {
  for (int i = 0; i < n; i++) if (list[i].src == src && list[i].dst == dst) return i;
  return -1;
}

static int fez_route(const FezSynth *s, int src, int dst) {      /* where FEZ has a pair, or -1 */
  for (int i = 0; i < s->nroutes; i++) if (s->routes[i].src == src && s->routes[i].dst == dst) return i;
  return -1;
}

/* Would the cables' routes now (after) be fine for FEZ, coming from those before? No pair twice (FEZ keeps one weight
   for a pair), and room in the matrix for the new ones once the ones that went are taken out. */
static int fits(const FezSynth *s, const RackRoute *before, int nb, const RackRoute *after, int na) {
  int total = s->nroutes;
  for (int i = 0; i < na; i++) {
    if (find_pair(after, i, after[i].src, after[i].dst) >= 0) return 0;
    if (fez_route(s, after[i].src, after[i].dst) < 0) total++;
  }
  for (int i = 0; i < nb; i++)
    if (find_pair(after, na, before[i].src, before[i].dst) < 0 && fez_route(s, before[i].src, before[i].dst) >= 0) total--;
  return total <= MAX_ROUTES;
}

static void look(Rack *r, const FezSynth *s) {                    /* keep FEZ's routes as they are now */
  r->nseen = s->nroutes;
  for (int i = 0; i < s->nroutes; i++) { RackRoute rt = { s->routes[i].src, s->routes[i].dst, s->routes[i].w, -1 }; r->seen[i] = rt; }
}

/* Write a change of cables to FEZ: routes that went are taken out, new ones and new weights set. FEZ's other routes (the
   ones the rack does not show) are left alone. */
static void write_routes(Rack *r, FezSynth *s, const RackRoute *before, int nb, const RackRoute *after, int na) {
  for (int i = 0; i < nb; i++)
    if (find_pair(after, na, before[i].src, before[i].dst) < 0) {
      int k = fez_route(s, before[i].src, before[i].dst);
      if (k >= 0) fez_remove_route(s, k);
    }
  for (int i = 0; i < na; i++) {
    int k = fez_route(s, after[i].src, after[i].dst);
    if (k < 0 || s->routes[k].w != after[i].w) { unsigned fault = 0; fez_set_route(s, SRC_TABLE[after[i].src].addr, after[i].dst, after[i].w, &fault); }
  }
  look(r, s);
}

/* ---------------------------------------------------------------- following FEZ when its routes change some other way */

static int fez_changed(const Rack *r, const FezSynth *s) {
  if (r->nseen != s->nroutes) return 1;
  for (int i = 0; i < s->nroutes; i++)
    if (r->seen[i].src != s->routes[i].src || r->seen[i].dst != s->routes[i].dst || r->seen[i].w != s->routes[i].w) return 1;
  return 0;
}

static int unit_free(const Rack *r, int out_kind, int in_kind, int unit) {   /* no cable in any jack of this MULT or MIX */
  for (int j = 0; j < r->njacks; j++)
    if ((r->jack[j].kind == out_kind || r->jack[j].kind == in_kind) && r->jack[j].unit == unit && cable_at(r, j) >= 0) return 0;
  return 1;
}

static int free_unit(const Rack *r, int out_kind, int in_kind) {
  for (int u = 0; rack_unit_jack(r, out_kind, u, 0) >= 0; u++) if (unit_free(r, out_kind, in_kind, u)) return u;
  return -1;
}

static int free_jack_of(const Rack *r, int kind, int unit) {     /* a free jack of this kind on that MULT or MIX */
  for (int k = 0; ; k++) {
    int j = rack_unit_jack(r, kind, unit, k);
    if (j < 0) return -1;
    if (cable_at(r, j) < 0) return j;
  }
}

static int free_cables(const Rack *r) {
  int n = 0;
  for (int c = 0; c < RACK_MAX_CABLES; c++) n += !r->cable[c].used;
  return n;
}

/* Give one of FEZ's routes a cable. Returns 0 if the rack cannot show it. */
static int show(Rack *r, int src, int dst, int w) {
  int sj = rack_source_jack(r, src), dj = rack_dest_jack(r, dst);
  if (sj < 0 || dj < 0) return 0;
  /* 1) where the source comes from: its own jack if free; a MULT it already feeds; or a free MULT put in its way */
  int feed = -1, new_mult = -1, c0 = cable_at(r, sj);
  if (c0 < 0) feed = sj;
  else if (r->cable[c0].jack[END_IN] >= 0 && r->jack[r->cable[c0].jack[END_IN]].kind == JACK_MULT_IN)
    feed = free_jack_of(r, JACK_MULT_OUT, r->jack[r->cable[c0].jack[END_IN]].unit);
  else if ((new_mult = free_unit(r, JACK_MULT_OUT, JACK_MULT_IN)) >= 0) feed = rack_unit_jack(r, JACK_MULT_OUT, new_mult, 1);
  /* 2) where it goes in: the destination's jack if free; a free input of the MIX already feeding it; or a free MIX put in
        the way, with the cable that was there moved to its first input (keeping its weight) */
  int target = -1, new_mix = -1, c1 = cable_at(r, dj);
  if (c1 < 0) target = dj;
  else if (r->cable[c1].jack[END_OUT] >= 0 && r->jack[r->cable[c1].jack[END_OUT]].kind == JACK_MIX_OUT)
    target = free_jack_of(r, JACK_MIX_IN, r->jack[r->cable[c1].jack[END_OUT]].unit);
  else if ((new_mix = free_unit(r, JACK_MIX_OUT, JACK_MIX_IN)) >= 0) target = rack_unit_jack(r, JACK_MIX_IN, new_mix, 1);
  if (feed < 0 || target < 0 || free_cables(r) < 1 + (new_mult >= 0) + (new_mix >= 0)) return 0;
  /* 3) make it so */
  if (new_mult >= 0) {
    r->cable[c0].jack[END_OUT] = rack_unit_jack(r, JACK_MULT_OUT, new_mult, 0);
    new_cable(r, sj, rack_unit_jack(r, JACK_MULT_IN, new_mult, 0), 0);
  }
  if (new_mix >= 0) {
    r->cable[c1].jack[END_IN] = rack_unit_jack(r, JACK_MIX_IN, new_mix, 0);
    new_cable(r, rack_unit_jack(r, JACK_MIX_OUT, new_mix, 0), dj, 0);
  }
  new_cable(r, feed, target, w);
  return 1;
}

/* After a route's cable came out: a MIX left with no inputs loses its output cable, and a MULT left with no outputs its
   input cable, so a patch loaded over another leaves no wiring that leads nowhere. */
static int unit_has_cable(const Rack *r, int kind, int unit) {
  for (int k = 0; ; k++) {
    int j = rack_unit_jack(r, kind, unit, k);
    if (j < 0) return 0;
    if (cable_at(r, j) >= 0) return 1;
  }
}
static void tidy(Rack *r, int out, int in) {
  if (in >= 0 && r->jack[in].kind == JACK_MIX_IN && !unit_has_cable(r, JACK_MIX_IN, r->jack[in].unit)) {
    int c = cable_at(r, rack_unit_jack(r, JACK_MIX_OUT, r->jack[in].unit, 0));
    if (c >= 0) remove_cable(r, c);
  }
  if (out >= 0 && r->jack[out].kind == JACK_MULT_OUT && !unit_has_cable(r, JACK_MULT_OUT, r->jack[out].unit)) {
    int c = cable_at(r, rack_unit_jack(r, JACK_MULT_IN, r->jack[out].unit, 0));
    if (c >= 0) remove_cable(r, c);
  }
}

static void follow_fez(Rack *r, const FezSynth *s) {
  RackRoute d[RACK_MAX_CABLES];
  int nd = rack_routes(r, d);
  /* 1) a cable whose route FEZ no longer has comes out (and any MIX or MULT it leaves empty is unplugged); a weight FEZ
        changed is shown */
  for (int i = 0; i < nd; i++) {
    int k = fez_route(s, d[i].src, d[i].dst);
    if (k >= 0) { r->cable[d[i].cable].w = s->routes[k].w; continue; }
    int out = r->cable[d[i].cable].jack[END_OUT], in = r->cable[d[i].cable].jack[END_IN];
    remove_cable(r, d[i].cable);
    tidy(r, out, in);
  }
  /* 2) FEZ's routes with no cable yet get one, if they can */
  nd = rack_routes(r, d);
  r->unshown = 0;
  for (int k = 0; k < s->nroutes; k++)
    if (find_pair(d, nd, s->routes[k].src, s->routes[k].dst) < 0) {
      if (show(r, s->routes[k].src, s->routes[k].dst, s->routes[k].w)) nd = rack_routes(r, d);
      else r->unshown++;
    }
  /* 3) a hand holding a plug that moved (into a MULT or MIX put in the way) keeps hold of the cable, at its new jack */
  for (int h = 0; h < 2; h++)
    if (r->hold[h].cable >= 0 && r->hold[h].jack >= 0) r->hold[h].jack = r->cable[r->hold[h].cable].jack[r->hold[h].end];
}

/* ---------------------------------------------------------------- the hands */

static void buzz(Rack *r, int h, XrBuzz b) { if (b.amplitude > r->buzz[h].amplitude) r->buzz[h] = b; }

/* How far a hand turned between two looks about the way the controller points: the wrist's twist, in radians, clockwise
   as you look along the controller (as a key turns in a lock). Only that part of the turn counts, so swinging the arm
   about does not move the weight, and it reads the same however the hand comes at the rack.
   The turn between the two looks is to x from^-1 (a quaternion: the room's axis it turns about, scaled by the sine of half
   the angle, and the cosine of half the angle); its part about the pointing axis is twice the angle of (that axis's share,
   the cosine). The grip pose points along its -Z (OpenXR's convention: along the controller's handle, forward). */
static float twist_step(Quat from, Quat to) {
  Quat d = q_mul(to, q_conj(from));
  if (d.w < 0) { d.x = -d.x; d.y = -d.y; d.z = -d.z; d.w = -d.w; }   /* the same turn, the short way round */
  V3 ahead = quat_rotate(to, v3(0, 0, -1));
  return 2 * atan2f(v3_dot(v3(d.x, d.y, d.z), ahead), d.w);
}

/* The detent: a weight is held at 0 for DETENT of turn either side. "raw" counts the turn with that width added back,
   so turning back the way you came always undoes what you did. */
static float raw_of(int w) { return w > 0 ? w + DETENT * PER_RADIAN : w < 0 ? w - DETENT * PER_RADIAN : 0; }
static int weight_of(float raw) {
  float d = DETENT * PER_RADIAN, w = raw > d ? raw - d : raw < -d ? raw + d : 0;
  return w > 32767 ? 32767 : w < -32768 ? -32768 : (int)lroundf(w);
}

/* Can the end a hand carries go into jack j? It must be free, the right way round (an out end into an output), and
   joinable to what the cable's other end is in. */
static int fits_jack(const Rack *r, int c, int end, int j) {
  if (cable_at(r, j) >= 0 || is_output(r->jack[j].kind) != (end == END_OUT)) return 0;
  int other = r->cable[c].jack[1 - end];
  if (other < 0) return 1;
  return end == END_OUT ? can_join(r->jack[j].kind, r->jack[other].kind) : can_join(r->jack[other].kind, r->jack[j].kind);
}

/* The jack a hand at p could act on: the nearest within reach, and for a hand carrying a plug, one it fits. */
static int jack_near(const Rack *r, int h, V3 p) {
  const RackHold *k = &r->hold[h];
  int carrying = k->cable >= 0 && k->jack < 0, best = -1;
  float best_d = JACK_REACH;
  for (int j = 0; j < r->njacks; j++) {
    float d = v3_len(v3_sub(p, r->jack[j].pos));
    if (d >= best_d || (carrying && !fits_jack(r, k->cable, k->end, j))) continue;
    best_d = d; best = j;
  }
  return best;
}

/* A change of cables: `apply` has been done; write it to FEZ if it fits, or undo it and say no. 1 if it stood. */
static int commit(Rack *r, FezSynth *s, const RackRoute *before, int nb) {
  RackRoute after[RACK_MAX_CABLES];
  int na = rack_routes(r, after);
  if (!fits(s, before, nb, after, na)) return 0;
  write_routes(r, s, before, nb, after, na);
  return 1;
}

static void take_hold(Rack *r, int h, int j) {
  RackHold *k = &r->hold[h];
  int c = cable_at(r, j);
  if (c >= 0) {                                                   /* a plug: hold it where it is */
    int end = r->cable[c].jack[END_OUT] == j ? END_OUT : END_IN;
    if (r->hold[1 - h].cable == c && r->hold[1 - h].end == end) return;   /* the other hand has this plug */
    k->cable = c; k->end = end; k->jack = j;
  } else {                                                        /* a free jack: a new cable out of it, its other end in the hand */
    int out_end = is_output(r->jack[j].kind) ? END_OUT : END_IN;
    c = out_end == END_OUT ? new_cable(r, j, -1, 0) : new_cable(r, -1, j, 0);
    if (c < 0) return;
    k->cable = c; k->end = 1 - out_end; k->jack = -1;
  }
}

static void let_go(Rack *r, FezSynth *s, int h) {
  RackHold *k = &r->hold[h];
  int c = k->cable;
  k->cable = -1;
  if (k->jack >= 0) return;                                       /* still in its jack: just let go of it */
  int j = r->hover[h];                                            /* (only a jack the plug fits is ever hovered while carrying) */
  if (j >= 0) {
    RackRoute before[RACK_MAX_CABLES];
    int nb = rack_routes(r, before);
    r->cable[c].jack[k->end] = j;
    if (commit(r, s, before, nb)) { buzz(r, h, BUZZ_PLUG); return; }
    r->cable[c].jack[k->end] = -1;
    buzz(r, h, BUZZ_REFUSE);
  }
  remove_cable(r, c);                                             /* (one end was loose, so it made no route: FEZ is unchanged) */
}

static void pull_out(Rack *r, FezSynth *s, int h) {
  RackHold *k = &r->hold[h];
  RackRoute before[RACK_MAX_CABLES];
  int nb = rack_routes(r, before);
  r->cable[k->cable].jack[k->end] = -1;
  k->jack = -1;
  commit(r, s, before, nb);                                       /* (taking routes away always fits) */
  buzz(r, h, BUZZ_PULL);
}

/* The trigger pulled at a plug that holds a weight: from now until it is let go, the wrist's turn is that weight. */
static void start_twist(Rack *r, int h, int j, const XrHand *hand) {
  int c = cable_at(r, j);
  if (c < 0 || r->cable[c].jack[END_IN] != j || !carries_weight(r, c) || r->twist[1 - h].cable == c) return;
  RackTwist *t = &r->twist[h];
  t->cable = c;
  t->last = hand->rot;
  t->raw = raw_of(r->cable[c].w);
}

static void twist(Rack *r, FezSynth *s, int h, const XrHand *hand) {
  RackTwist *k = &r->twist[h];
  k->raw += twist_step(k->last, hand->rot) * PER_RADIAN;         /* turned since the last look */
  k->last = hand->rot;
  float limit = 32768 + DETENT * PER_RADIAN;                       /* past the ends, turning further does nothing */
  if (k->raw > limit) k->raw = limit;
  if (k->raw < -limit) k->raw = -limit;
  Cable *cb = &r->cable[k->cable];
  int was = cb->w, now = weight_of(k->raw);
  if (now == was) return;
  RackRoute before[RACK_MAX_CABLES];
  int nb = rack_routes(r, before);
  cb->w = now;
  commit(r, s, before, nb);                                       /* (the same pairs, a new weight: always fits) */
  int to_zero = now == 0 && was != 0;
  int across = (now > 0 && was < 0) || (now < 0 && was > 0);      /* (a fast turn can jump the detent in one frame) */
  if (to_zero || across) buzz(r, h, BUZZ_ZERO);
  else if (floorf(now / (float)STEP) != floorf(was / (float)STEP)) buzz(r, h, BUZZ_STEP);
}

int rack_uses_trigger(const Rack *r, int h) { return r->twist[h].cable >= 0; }

/* ---------------------------------------------------------------- each frame */

static float clamp1(float v) { return v > 1 ? 1 : v < -1 ? -1 : v; }

void rack_update(Rack *r, FezSynth *s, const XrHand hands[2], double now_ms) {
  (void)now_ms;
  r->buzz[0].amplitude = r->buzz[1].amplitude = 0;
  /* 1) FEZ's routes changed some other way (or this is the first look): follow them */
  if (fez_changed(r, s)) { follow_fez(r, s); look(r, s); }

  /* 2) the hands: what each could act on; the grip takes hold of a plug or makes a cable, and lets go; the trigger
        pulled at a plug that holds a weight starts turning it, and letting go of the trigger stops */
  for (int h = 0; h < 2; h++) {
    const XrHand *hand = &hands[h];
    int was = r->squeezing[h], was_pulling = r->pulling[h];
    r->squeezing[h] = hand->valid && (was ? hand->squeeze > XR_PRESS_OFF : hand->squeeze > XR_PRESS_ON);
    r->pulling[h] = hand->valid && (was_pulling ? hand->trigger > XR_PRESS_OFF : hand->trigger > XR_PRESS_ON);
    r->hand_at[h] = hand->pos;
    int near = hand->valid ? jack_near(r, h, hand->pos) : -1;
    int busy = (r->hold[h].cable >= 0 && r->hold[h].jack >= 0) || r->twist[h].cable >= 0;   /* (no new pulses meanwhile) */
    if (near >= 0 && near != r->hover[h] && !busy) buzz(r, h, BUZZ_REACH);
    r->hover[h] = near;
    if (r->squeezing[h] && !was && near >= 0 && r->hold[h].cable < 0) take_hold(r, h, near);
    if (!r->squeezing[h] && r->hold[h].cable >= 0) let_go(r, s, h);
    if (r->pulling[h] && !was_pulling && near >= 0) start_twist(r, h, near, hand);
    if (!r->pulling[h]) r->twist[h].cable = -1;
  }

  /* 3) a plug held in its jack and pulled away comes out; a weight being turned follows the wrist (while its plug still
        holds one: the other hand may have pulled it out) */
  for (int h = 0; h < 2; h++) {
    RackHold *k = &r->hold[h];
    if (k->cable >= 0 && k->jack >= 0 && v3_len(v3_sub(hands[h].pos, r->jack[k->jack].pos)) > PULL) pull_out(r, s, h);
    RackTwist *t = &r->twist[h];
    if (t->cable >= 0 && !carries_weight(r, t->cable)) t->cable = -1;
    if (t->cable >= 0) twist(r, s, h, &hands[h]);
  }

  /* 4) what each cable carries, for drawing: the source (times the weight where its plug holds one), or a MIX's sum */
  for (int c = 0; c < RACK_MAX_CABLES; c++) {
    const Cable *k = &r->cable[c];
    r->value[c] = 0;
    if (!k->used || k->jack[END_OUT] < 0) continue;
    const Jack *from = &r->jack[k->jack[END_OUT]];
    if (from->kind == JACK_MIX_OUT) {
      float sum = 0;
      for (int i = 0; i < MIX_INS; i++) {
        int c2 = cable_at(r, rack_unit_jack(r, JACK_MIX_IN, from->unit, i)), src = c2 >= 0 ? source_of(r, r->cable[c2].jack[END_OUT]) : 0;
        if (src) sum += fez_matrix_source(s, src) / 32768.0f * r->cable[c2].w / 32768.0f;
      }
      r->value[c] = clamp1(sum);
    } else {
      int src = source_of(r, k->jack[END_OUT]);
      float v = src ? fez_matrix_source(s, src) / 32768.0f : 0;
      r->value[c] = carries_weight(r, c) ? v * k->w / 32768.0f : v;
    }
  }
  r->nroutes = s->nroutes;
}

/* ---------------------------------------------------------------- drawing */

static void disc(Canvas *c, int cx, int cy, int radius, uint32_t colour) {   /* a filled circle, a row at a time */
  for (int y = -radius; y <= radius; y++) {
    int half = (int)sqrtf((float)(radius * radius - y * y));
    gfx_fill(c, cx - half, cy + y, 2 * half + 1, 1, colour);
  }
}

static void text_centred(Canvas *c, int cx, int y, const char *s, int scale, uint32_t colour) {
  gfx_text(c, cx - (int)strlen(s) * GFX_CELL_W * scale / 2, y, s, scale, colour);
}

/* The faceplate, once: rails top and bottom, each module's panel with its name (one line for each part of a name with
   commas, as LFO, ENVELOPE, NOISE), and each jack: a hole, its name under it, outputs on a dark backing. */
static void draw_face(const Rack *r) {
  Canvas c = { face_px, SCENE_FACE_W, SCENE_FACE_H, 0, 0, SCENE_FACE_W, SCENE_FACE_H };
  gfx_fill(&c, 0, 0, SCENE_FACE_W, SCENE_FACE_H, gfx_colour(COL_BG));
  gfx_fill(&c, 0, 0, SCENE_FACE_W, 6, gfx_colour(COL_PNL));
  gfx_fill(&c, 0, SCENE_FACE_H - 6, SCENE_FACE_W, 6, gfx_colour(COL_PNL));
  int line_h = GFX_CELL_H * TEXT_SCALE;
  for (int m = 0; m < r->nmodules; m++) {
    const Module *mod = &r->module[m];
    gfx_frame(&c, mod->px, 10, mod->pw, SCENE_FACE_H - 20, gfx_colour(COL_LINE));
    char part[32];
    const char *t = mod->title;
    for (int line = 0; *t && line < 3; line++) {                   /* "LFO, ENVELOPE, NOISE": one part a line */
      const char *comma = strchr(t, ',');
      size_t n = comma ? (size_t)(comma - t) : strlen(t);
      if (n >= sizeof part) n = sizeof part - 1;
      memcpy(part, t, n); part[n] = 0;
      text_centred(&c, mod->px + mod->pw / 2, 18 + line * line_h, part, TEXT_SCALE, gfx_colour(COL_AMB));
      t = comma ? comma + 2 : t + n;
    }
  }
  for (int j = 0; j < r->njacks; j++) {
    const Jack *k = &r->jack[j];
    int out = is_output(k->kind);
    if (out) gfx_fill(&c, k->px - COL_PX / 2 + 4, k->py - HOLE_PX - 8, COL_PX - 8, ROW_PX - 14, gfx_colour(COL_PNL));
    disc(&c, k->px, k->py, HOLE_PX, gfx_colour(COL_LINE));
    disc(&c, k->px, k->py, HOLE_PX - 6, gfx_colour(COL_BG));
    text_centred(&c, k->px, k->py + HOLE_PX + 10, k->name, TEXT_SCALE, gfx_colour(out ? COL_CYN : COL_FG));
  }
}

/* A circle (or part of one) round a jack, in the face's plane: from 12 o'clock, `turn` of a full circle, clockwise if
   positive, as you face the rack. */
static void ring(const Rack *r, Scene *sc, V3 at, float radius, float turn, Colour col) {
  int pieces = (int)ceilf(fabsf(turn) * 40);
  V3 prev = v3_add(at, v3_scale(r->up, radius));
  for (int i = 1; i <= pieces; i++) {
    float a = 2 * (float)FEZ_PI * turn * i / pieces;
    V3 p = v3_add(at, v3_add(v3_scale(r->right, sinf(a) * radius), v3_scale(r->up, cosf(a) * radius)));
    scene_segment(sc, prev, p, 0.003f, col);
    prev = p;
  }
}

static V3 end_at(const Rack *r, int c, int end) {                 /* where a cable's end is drawn: its plug's top, or the hand */
  int j = r->cable[c].jack[end];
  if (j >= 0) return v3_add(r->jack[j].pos, v3_scale(r->normal, 0.02f));
  for (int h = 0; h < 2; h++) if (r->hold[h].cable == c && r->hold[h].end == end) return r->hand_at[h];
  int other = r->cable[c].jack[1 - end];                         /* (a loose end no hand holds: never left so, but drawn safely) */
  return other >= 0 ? v3_add(r->jack[other].pos, v3_scale(r->normal, 0.02f)) : r->centre;
}

void rack_draw(const Rack *r, Scene *sc) {
  /* 1) the faceplate (drawn into its picture once; it does not change) */
  if (!face_drawn) { draw_face(r); face_drawn = 1; }
  float half_w = SCENE_FACE_W / 2.0f * r->metres_per_px, half_h = SCENE_FACE_H / 2.0f * r->metres_per_px;
  scene_face(sc, face_px, 0, r->centre, v3_scale(r->right, half_w), v3_scale(r->up, half_h));

  /* 2) a jack a hand could act on: a gold ring round it */
  for (int h = 0; h < 2; h++)
    if (r->hover[h] >= 0) ring(r, sc, v3_add(r->jack[r->hover[h]].pos, v3_scale(r->normal, 0.002f)), HOLE_PX * r->metres_per_px * 1.3f, 1, scene_ink(COL_AMB, 1));

  /* 3) each cable: its plugs, a ring for a weight, and the cable itself, sagging down the face and out from it */
  for (int c = 0; c < RACK_MAX_CABLES; c++) {
    const Cable *k = &r->cable[c];
    if (!k->used) continue;
    int held = r->hold[0].cable == c || r->hold[1].cable == c || r->twist[0].cable == c || r->twist[1].cable == c;
    for (int end = 0; end < 2; end++) {
      if (k->jack[end] < 0) continue;
      V3 p = v3_add(r->jack[k->jack[end]].pos, v3_scale(r->normal, 0.01f));
      scene_box(sc, p, v3(0.006f, 0.006f, 0.006f), held ? scene_ink(COL_AMB, 1) : scene_ink(COL_FG, 0.5f));
    }
    if (carries_weight(r, c)) {                                    /* the weight: dim track, then the arc, as FEZ's weight bars */
      V3 at = v3_add(r->jack[k->jack[END_IN]].pos, v3_scale(r->normal, 0.003f));
      float radius = 0.014f;
      ring(r, sc, at, radius, 1, scene_ink(COL_SEL, 1));
      if (k->w) ring(r, sc, v3_add(at, v3_scale(r->normal, 0.001f)), radius, k->w / 32768.0f, scene_ink(k->w > 0 ? COL_MAG : COL_RED, 1));
    }
    V3 a = end_at(r, c, END_OUT), b = end_at(r, c, END_IN);
    float len = v3_len(v3_sub(b, a));
    /* a curve through a control point below the middle and out from the face (a quadratic Bezier): the cable's sag */
    V3 ctrl = v3_add(v3_scale(v3_add(a, b), 0.5f), v3_add(v3_scale(r->normal, 0.03f + 0.2f * len), v3_scale(r->up, -0.15f * len)));
    float v = r->value[c];
    Colour col = scene_ink(v >= 0 ? COL_GRN : COL_RED, 0.25f + 0.75f * fabsf(v));
    V3 prev = a;
    for (int i = 1; i <= 12; i++) {
      float t = i / 12.0f, u = 1 - t;
      V3 p = v3_add(v3_add(v3_scale(a, u * u), v3_scale(ctrl, 2 * u * t)), v3_scale(b, t * t));
      scene_segment(sc, prev, p, 0.005f, col);
      prev = p;
    }
  }

  /* 4) the plate over the rack's right end: routes in use, as the MATRIX page counts them, and any not shown here */
  V3 at = v3_add(face_point(r, SCENE_FACE_W - 200, 0), v3(0, 0.05f, 0));
  uint32_t *px = scene_label(sc, at, r->right, 0.22f);
  if (!px) return;
  Canvas c = { px, SCENE_LABEL_W, SCENE_LABEL_H, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H };
  char line[32];
  gfx_fill(&c, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H, gfx_colour(COL_BG));
  gfx_frame(&c, 0, 0, SCENE_LABEL_W, SCENE_LABEL_H, gfx_colour(COL_LINE));
  snprintf(line, sizeof line, "%d OF %d ROUTES", r->nroutes, MAX_ROUTES);
  gfx_text(&c, 8, 5, line, 3, gfx_colour(r->nroutes >= MAX_ROUTES ? COL_AMB : COL_FG));
  if (r->unshown) { snprintf(line, sizeof line, "%d NOT SHOWN", r->unshown); gfx_text(&c, 8, 34, line, 3, gfx_colour(COL_DIM)); }
}
