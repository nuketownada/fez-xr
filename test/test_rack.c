/* The patch rack's logic (src/rack.c) against a real FEZ synth: the modules come from FEZ's tables, cables made and
   moved by pretend hands become FEZ's routes, the trigger at a plug sets its weight, MULT and MIX, what the rack refuses, the
   pulses in the hands, and the rack following routes FEZ got some other way. No headset or GPU: the drawing is not called.
   `make test` runs it. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "rack.h"
#include "tables.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static FezSynth s;
static Rack r;
static XrHand hands[2];
static XrHand *right = &hands[HAND_RIGHT];
static double now;

static void frame(void) { now += 11; rack_update(&r, &s, hands, now); }
static void squeeze(float v) { right->squeeze = v; frame(); }
static void pull(float v) { right->trigger = v; frame(); }
static void at(int jack) { right->pos = r.jack[jack].pos; frame(); }
static void at_point(V3 p) { right->pos = p; frame(); }

/* The right hand, pointing ahead (-Z), its wrist turned clockwise by `deg` degrees as you look along it: a turn about
   the way it points (which the rack must ignore). */
static void turned(float deg) {
  float a = deg * (float)FEZ_PI / 180 / 2;                        /* about -Z: (0, 0, -1) sin(a/2), cos(a/2) */
  Quat q = { 0, 0, -sinf(a), cosf(a) };
  right->rot = q;
}
/* Move the right hand `m` metres along a direction, 3 mm a frame, as an arm does. */
static void move(V3 dir, float m) {
  V3 from = right->pos;
  int n = (int)(fabsf(m) / 0.003f) + 1;
  for (int i = 1; i <= n; i++) { right->pos = v3_add(from, v3_scale(dir, m * i / n)); frame(); }
}
/* ... to the rack's right (negative: left), the way a weight is set. */
static void slide(float m) { move(r.right, m); }

static int src(const char *name) { return fez_source_index(name); }
static int route_w(int source, int dst) {                           /* FEZ's weight for a pair, or -99999 when it has none */
  for (int i = 0; i < s.nroutes; i++) if (s.routes[i].src == source && s.routes[i].dst == dst) return s.routes[i].w;
  return -99999;
}
static int cables(void) { int n = 0; for (int c = 0; c < RACK_MAX_CABLES; c++) n += r.cable[c].used; return n; }
/* Does every cable route agree with FEZ, and FEZ with the cables (all of FEZ's routes but `unshown` of them)? */
static int agrees(void) {
  RackRoute rt[RACK_MAX_CABLES];
  int n = rack_routes(&r, rt);
  for (int i = 0; i < n; i++) if (route_w(rt[i].src, rt[i].dst) != rt[i].w) return 0;
  return n + r.unshown == s.nroutes;
}
/* Patch with the right hand: take hold at jack a, carry to jack b, let go there. */
static void patch(int a, int b) { at(a); squeeze(1); at(b); squeeze(0); }

int main(void) {
  fez_init(&s, 1);
  fez_load_blank(&s);
  rack_init(&r);
  memset(hands, 0, sizeof hands);
  right->valid = 1; right->rot.w = 1; right->pos = v3(0, 0, 0);
  frame();

  /* 1) the modules: FEZ's groups, their jacks from FEZ's tables, all on the faceplate */
  int lzx = rack_source_jack(&r, src("LZX")), lzy = rack_source_jack(&r, src("LZY")), lfo = rack_source_jack(&r, src("LFO"));
  int cutoff = rack_dest_jack(&r, REG_CUTOFF), fold = rack_dest_jack(&r, REG_FOLD), lzrate = rack_dest_jack(&r, REG_LZRATE);
  CHECK(lzx >= 0 && lzy >= 0 && rack_source_jack(&r, src("LZZ")) >= 0 && lzrate >= 0, "the LORENZ module has LZX, LZY, LZZ out and LZRATE in");
  CHECK(lfo >= 0 && cutoff >= 0 && fold >= 0 && rack_dest_jack(&r, REG_DRIVE) >= 0, "LFO, VOICE and MIXER have their jacks");
  CHECK(rack_dest_jack(&r, REG_GATE) < 0 && rack_source_jack(&r, src("TM")) < 0, "no jack for GATE, and none for a group not in the rack");
  int ok = 1;
  for (int i = 1; i < SRC_COUNT; i++) if (!strcmp(SRC_TABLE[i].group, "POTS") && rack_source_jack(&r, i) < 0) ok = 0;
  CHECK(ok, "every pot has a jack");
  ok = 1;
  for (int m = 0; m < r.nmodules; m++) if (r.module[m].px < 0 || r.module[m].px + r.module[m].pw > SCENE_FACE_W || (m && r.module[m].px < r.module[m - 1].px + r.module[m - 1].pw)) ok = 0;
  CHECK(ok, "the modules fit the faceplate, side by side");
  ok = 1;
  for (int j = 0; j < r.njacks; j++) if (fabsf(v3_dot(v3_sub(r.jack[j].pos, r.centre), r.normal)) > 1e-4f || r.jack[j].py > SCENE_FACE_H - 60) ok = 0;
  CHECK(ok, "every jack is on the face, with room for its name");
  CHECK(v3_dot(v3_sub(r.jack[cutoff].pos, r.jack[lzx].pos), r.right) > 0, "sources to the left, destinations to the right");
  CHECK(s.nroutes == 0 && cables() == 0, "a blank patch: no routes, no cables");

  /* 2) a cable by hand: a pulse coming to a jack; a new cable out of LZX, carried to CUTOFF: a route with weight 0 */
  at(lzx);
  CHECK(r.hover[HAND_RIGHT] == lzx && r.buzz[HAND_RIGHT].amplitude > 0, "a hand at a jack: a pulse, it can take hold");
  frame();
  CHECK(r.buzz[HAND_RIGHT].amplitude == 0, "... and only once");
  squeeze(1);
  CHECK(r.hold[HAND_RIGHT].cable >= 0 && r.hold[HAND_RIGHT].jack < 0, "gripping a free jack: a new cable, its end in the hand");
  CHECK(s.nroutes == 0, "... no route yet");
  at(cutoff);
  CHECK(r.hover[HAND_RIGHT] == cutoff, "the carried end can go into CUTOFF");
  squeeze(0);
  CHECK(route_w(src("LZX"), REG_CUTOFF) == 0 && s.nroutes == 1, "let go at CUTOFF: FEZ has LZX to CUTOFF, weight 0");
  CHECK(r.buzz[HAND_RIGHT].amplitude > 0.4f, "a firm pulse as it plugs in");
  CHECK(agrees(), "the rack and FEZ agree");

  /* 3) setting a weight with the trigger: the detent, then 20 cm is the whole of one side; ticks; a firm pulse at 0 */
  squeeze(1);
  slide(0.045f);
  CHECK(route_w(src("LZX"), REG_CUTOFF) == 0 && !rack_uses_trigger(&r, HAND_RIGHT), "the grip holds a plug, but moving it sideways sets nothing");
  at(cutoff); squeeze(0);
  pull(1);
  CHECK(rack_uses_trigger(&r, HAND_RIGHT), "the trigger at a plug with a weight: the rack has that trigger (not the theremin)");
  slide(0.0015f);
  CHECK(route_w(src("LZX"), REG_CUTOFF) == 0, "a millimetre or two: still 0 (the detent)");
  int ticks = 0;
  for (int mm = 3; mm <= 45; mm += 3) {
    right->pos = v3_add(r.jack[cutoff].pos, v3_scale(r.right, mm / 1000.0f)); frame();
    ticks += r.buzz[HAND_RIGHT].amplitude > 0;
  }
  int w = route_w(src("LZX"), REG_CUTOFF);
  CHECK(w > 6400 && w < 6700, "45 mm to the right: (45 - 5) mm' worth, about 6550");
  CHECK(ticks == 1, "one tick passing 4096");
  move(r.normal, 0.06f); move(r.up, -0.05f);
  for (int d = 3; d <= 90; d += 3) { turned((float)d); frame(); }
  CHECK(route_w(src("LZX"), REG_CUTOFF) == w, "moving toward you, down, and turning the wrist do not move the weight");
  int zero_pulse = 0;
  V3 there = right->pos;
  for (int mm = 3; mm <= 45; mm += 3) {
    right->pos = v3_add(there, v3_scale(r.right, -mm / 1000.0f)); frame();
    if (route_w(src("LZX"), REG_CUTOFF) == 0 && r.buzz[HAND_RIGHT].amplitude > 0.5f) zero_pulse = 1;
  }
  CHECK(route_w(src("LZX"), REG_CUTOFF) == 0 && zero_pulse, "back to where the trigger was pulled: 0 again, with a firm pulse");
  slide(-0.030f);
  w = route_w(src("LZX"), REG_CUTOFF);
  CHECK(w < -3900 && w > -4300, "to the left: a negative weight");
  slide(-0.4f);
  CHECK(route_w(src("LZX"), REG_CUTOFF) == -32768, "far to the left: the end of the range");
  slide(0.02f);
  CHECK(route_w(src("LZX"), REG_CUTOFF) > -32768, "and moving back changes it at once");
  pull(0);
  CHECK(!rack_uses_trigger(&r, HAND_RIGHT), "the trigger let go: the rack lets go of it");
  w = route_w(src("LZX"), REG_CUTOFF);
  slide(0.09f);
  CHECK(route_w(src("LZX"), REG_CUTOFF) == w, "... and moving no longer changes the weight");
  turned(0); at_point(v3(0, 0, 0)); pull(1); at(cutoff); slide(0.045f);
  CHECK(route_w(src("LZX"), REG_CUTOFF) == w && !rack_uses_trigger(&r, HAND_RIGHT), "a trigger pulled elsewhere (the theremin's) and brought to a plug: not taken");
  at(cutoff); pull(0);
  CHECK(agrees(), "the rack and FEZ agree");

  /* 4) pulling the plug: the route goes; let go in the air: the cable goes */
  squeeze(1);
  at_point(v3_add(r.jack[cutoff].pos, v3_scale(r.normal, 0.12f)));
  CHECK(s.nroutes == 0 && r.hold[HAND_RIGHT].jack < 0, "pulled out: FEZ has no route, the plug is in the hand");
  squeeze(0);
  CHECK(cables() == 0, "let go away from a jack: the cable is gone");

  /* 5) MIX: LZX and LFO into CUTOFF; each input its own weight; the output out and back in keeps them */
  int mix_in1 = rack_unit_jack(&r, JACK_MIX_IN, 0, 0), mix_in2 = rack_unit_jack(&r, JACK_MIX_IN, 0, 1), mix_out = rack_unit_jack(&r, JACK_MIX_OUT, 0, 0);
  patch(lzx, mix_in1);
  patch(lfo, mix_in2);
  CHECK(s.nroutes == 0 && cables() == 2, "into a MIX with no output yet: cables, no routes");
  at(mix_in2); pull(1); slide(0.07f); pull(0);
  int lfo_w = route_w(src("LFO"), REG_CUTOFF);
  CHECK(lfo_w == -99999, "still no route: the MIX goes nowhere yet");
  patch(mix_out, cutoff);
  CHECK(route_w(src("LZX"), REG_CUTOFF) == 0 && route_w(src("LFO"), REG_CUTOFF) > 9000, "MIX out to CUTOFF: both routes, LFO with its weight");
  lfo_w = route_w(src("LFO"), REG_CUTOFF);
  at(cutoff); pull(1);
  CHECK(!rack_uses_trigger(&r, HAND_RIGHT), "the trigger at a MIX's output plug (no weight there): not taken");
  pull(0); squeeze(1);
  at_point(v3_add(r.jack[cutoff].pos, v3_scale(r.normal, 0.12f)));
  CHECK(s.nroutes == 0, "the MIX's output pulled: both routes go");
  at(cutoff); squeeze(0);
  CHECK(route_w(src("LFO"), REG_CUTOFF) == lfo_w && s.nroutes == 2, "plugged back: both come back, the weight kept");
  CHECK(agrees(), "the rack and FEZ agree");

  /* 6) MULT: LZY to FOLD and into the MIX; a second LZY into the same MIX would wire LZY to CUTOFF twice: refused */
  int mult_in = rack_unit_jack(&r, JACK_MULT_IN, 0, 0), mult_out1 = rack_unit_jack(&r, JACK_MULT_OUT, 0, 0);
  int mult_out2 = rack_unit_jack(&r, JACK_MULT_OUT, 0, 1), mult_out3 = rack_unit_jack(&r, JACK_MULT_OUT, 0, 2);
  int mix_in3 = rack_unit_jack(&r, JACK_MIX_IN, 0, 2), mix_in4 = rack_unit_jack(&r, JACK_MIX_IN, 0, 3);
  patch(lzy, mult_in);
  patch(mult_out1, fold);
  patch(mult_out2, mix_in3);
  CHECK(route_w(src("LZY"), REG_FOLD) == 0 && route_w(src("LZY"), REG_CUTOFF) == 0 && s.nroutes == 4, "one source through a MULT to two places");
  int before = cables();
  patch(mult_out3, mix_in4);
  CHECK(s.nroutes == 4 && cables() == before, "the same pair twice: the plug will not go in, the cable goes");
  CHECK(r.buzz[HAND_RIGHT].amplitude > 0.8f, "... with a strong pulse");
  int mix2_out = rack_unit_jack(&r, JACK_MIX_OUT, 1, 0);
  at(mix2_out); squeeze(1); at(mix_in4);
  CHECK(r.hover[HAND_RIGHT] < 0, "a MIX's output cannot go into a MIX");
  at(mult_in);
  CHECK(r.hover[HAND_RIGHT] < 0, "... nor into a taken jack");
  squeeze(0);
  CHECK(cables() == before && agrees(), "let go there: no cable, nothing changed");

  /* 7) following FEZ: a weight set on the MATRIX page shows; a patch load takes the cables out, MIX and MULT too */
  unsigned fault = 0;
  fez_set_route(&s, REG_LZY, REG_FOLD, 5000, &fault);
  frame();
  RackRoute rt[RACK_MAX_CABLES];
  int n = rack_routes(&r, rt), shown = 0;
  for (int i = 0; i < n; i++) if (rt[i].src == src("LZY") && rt[i].dst == REG_FOLD) shown = rt[i].w == 5000;
  CHECK(shown, "a weight FEZ changed shows on its plug");
  fez_load_blank(&s);
  frame();
  CHECK(cables() == 0, "a blank patch loaded: every cable out, the MIX's and the MULT's too");

  /* 8) routes FEZ got some other way get cables: straight, then through a MIX, then a MULT; one the rack cannot show */
  fez_set_route(&s, REG_LZX, REG_CUTOFF, 1000, &fault);
  frame();
  CHECK(cables() == 1 && agrees(), "a route: one cable, straight");
  fez_set_route(&s, REG_LFO, REG_CUTOFF, -2000, &fault);
  frame();
  CHECK(cables() == 3 && agrees(), "a second into CUTOFF: a MIX put in the way (the first cable moved to it), both weights kept");
  fez_set_route(&s, REG_LZX, REG_FOLD, 3000, &fault);
  frame();
  CHECK(cables() == 5 && agrees(), "LZX to FOLD as well: a MULT put in the way");
  fez_set_route(&s, REG_TMOUT, REG_CUTOFF, 4000, &fault);
  frame();
  CHECK(r.unshown == 1 && agrees() && route_w(src("TM"), REG_CUTOFF) == 4000, "TM has no module: counted as not shown, and left in FEZ");

  /* 9) a full matrix: a new route by hand is refused */
  fez_load_blank(&s);
  frame();
  int dests[] = { REG_PITCH, REG_FOLD, REG_CUTOFF, REG_ATK, REG_REL, REG_LFORATE, REG_LFOWAVE, REG_FMAMT, REG_CXWAVE, REG_CXBLEND, REG_LPG,
                  REG_MIXCX, REG_MIXMD, REG_MIXNZ, REG_DRIVE, REG_NZTONE };
  for (int i = 0; i < 16; i++) fez_set_route(&s, REG_MP0 + i, dests[i], 100, &fault);
  frame();
  CHECK(s.nroutes == 16 && r.unshown == 0 && agrees(), "sixteen routes from the pots, all shown");
  patch(lzx, lzrate);
  CHECK(s.nroutes == 16 && route_w(src("LZX"), REG_LZRATE) == -99999 && r.buzz[HAND_RIGHT].amplitude > 0.8f, "a seventeenth by hand: refused");

  if (fails) { printf("%d rack test(s) failed\n", fails); return 1; }
  printf("rack tests ok\n");
  return 0;
}
