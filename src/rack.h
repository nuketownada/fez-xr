/* The patch rack: FEZ's modulation matrix as patch cables, on a rack of modules in front of you at about waist height.

   FEZ's matrix is a list of up to 16 routes, each "add (weight / 32768) x SOURCE to DESTINATION". Here each module is
   one of FEZ's register groups (LORENZ, VOICE, MIXER ...), named as FEZ names it, with a jack for each of the group's
   matrix sources (outputs, on a dark backing as Eurorack modules mark theirs) and each of its parameters (inputs). The
   jacks come from FEZ's own tables (SRC_TABLE, PARAM_TABLE, REG_GROUPS), so a source or parameter Jon adds gets its
   jack by itself. Between them, three modules of our own, as a real rack would have:

     MULT    one input, four outputs: the same source to up to four places (fan-out)
     MIX     four inputs, one output: up to four sources into one destination (fan-in), each with its own weight

   A jack takes one cable, as a real one does: more than one source into a destination goes through a MIX, and one
   source to more than one place goes through a MULT. Every cable from a source ends up at a destination (a MULT only
   takes a source; a MIX goes only to a destination), so every route has exactly one weight you can take hold of: on the
   plug where it goes into a destination, or into a MIX.

   What the hands do, all with the grip:
     - a hand near a jack feels a small pulse: it can take hold there.
     - grip a free jack: a new cable comes out of it, its other end in your hand. Let go near a free jack it can go into
       and it plugs in; anywhere else, the cable goes away. A new cable's weight is 0, as a new route on FEZ's MATRIX
       page is.
     - grip a plug: you hold it. Pull it away to unplug it, and carry it to another jack.
   And with the trigger:
     - pull the trigger at a plug that holds a weight, and move your hand right for more or left for less (along the
       faceplate), until you let go: 20 cm takes it from 0 to either end, so the whole range is in one sweep of the
       arm and there is no letting go and taking hold again, as there was when it was set by turning the wrist. A
       ring round the plug shows the weight, magenta for more and red for less, as FEZ's weight bars are. Every 4096
       (an eighth of full scale) is a small tick in the hand; 0 is a firmer one, and the weight stays at 0 for 5 mm
       past it, a detent, so 0 is easy to find. Only left and right count: toward the rack, away, up, down and the
       wrist's turn leave it alone. While the rack has a hand's trigger, nothing else hears it (main.c keeps it from
       the theremin).

   The rack never keeps routes of its own: FEZ's list is what plays. Each change of cable or weight is written to FEZ at
   once (fez_set_route, fez_remove_route), and when FEZ's list changes some other way (a patch loaded, the word ROUTE in
   a block, the MATRIX page) the rack follows it: a cable whose route is gone is taken out, a changed weight is shown,
   and a new route is given a cable, through a free MULT or MIX if its jacks are taken. A route the rack cannot show (its
   source or destination has no module here, or no MULT or MIX is free) is counted on the plate as not shown.

   Each cable is lit by what it carries, as FEZ's NOW column is: green for more, red for less, brighter the more. */
#ifndef FEZXR_RACK_H
#define FEZXR_RACK_H

#include "fez.h"
#include "xr.h"
#include "scene.h"

#define RACK_MAX_MODULES 12
#define RACK_MAX_JACKS   96
#define RACK_MAX_CABLES  48
#define RACK_ROWS        4       /* jacks in a column of a module */

/* What a jack is. The first three are outputs (a cable's out end goes in one), the rest inputs. */
enum { JACK_SOURCE, JACK_MULT_OUT, JACK_MIX_OUT, JACK_DEST, JACK_MULT_IN, JACK_MIX_IN };
enum { END_OUT, END_IN };        /* a cable's two ends */

typedef struct {
  int kind;                      /* JACK_SOURCE ... */
  int reg;                       /* JACK_SOURCE: the source's row in SRC_TABLE; JACK_DEST: the parameter's register */
  int unit;                      /* a MULT's or a MIX's jacks: which one (0, 1 ...) */
  const char *name;              /* as FEZ names it (LZX, CUTOFF), or IN 1, OUT ... */
  int px, py;                    /* its middle on the faceplate picture, pixels */
  V3 pos;                        /* ... and in the room */
} Jack;

typedef struct { const char *title; int px, pw; } Module;   /* its name, its left edge and width on the faceplate, pixels */

typedef struct {
  int used;
  int jack[2];                   /* the jacks its ends are in (jack[END_OUT], jack[END_IN]); -1 while that end is in a hand */
  int w;                         /* its weight, -32768..32767: used where the cable carries one (see rack.c, carries_weight) */
} Cable;

typedef struct { int src, dst, w, cable; } RackRoute;   /* a route the cables make: src a row of SRC_TABLE, dst a register,
                                                           and the cable whose plug holds its weight */

typedef struct {
  int cable;                     /* the cable this hand holds, or -1 */
  int end;                       /* which end of it: END_OUT or END_IN */
  int jack;                      /* the jack that end is still in, or -1 once it is pulled out and carried */
} RackHold;

typedef struct {
  int cable;                     /* the cable whose weight this hand's trigger is setting, or -1 */
  V3 last;                       /* where the hand was at the last look */
  float raw;                     /* the weight with the detent's width added back (see rack.c, raw_of) */
} RackSlide;

typedef struct {
  /* where it is: the faceplate's middle, and its directions (unit vectors): along it to the right, up it, out of it toward you */
  V3 centre, right, up, normal;
  float metres_per_px;           /* the faceplate picture's scale in the room */
  Module module[RACK_MAX_MODULES]; int nmodules;
  Jack jack[RACK_MAX_JACKS];     int njacks;
  Cable cable[RACK_MAX_CABLES];
  float value[RACK_MAX_CABLES];  /* what each cable carries at the last look, -1..1 (drawing never reads the synth) */
  RackRoute seen[MAX_ROUTES];    /* FEZ's routes at the last look, to see when they change some other way */
  int nseen;                     /* (-1: never looked) */
  int nroutes, unshown;          /* for the plate: routes in FEZ's matrix, and how many of them have no cable here */
  int squeezing[2];              /* each grip is held (with a gap between taking hold and letting go) */
  int pulling[2];                /* each trigger is held (the same) */
  int hover[2];                  /* the jack each hand could take hold of (or put its plug into), or -1 */
  RackHold hold[2];
  RackSlide slide[2];
  V3 hand_at[2];                 /* where each hand is: a carried end is drawn there */
  XrBuzz buzz[2];                /* this frame's pulse for each hand, for main.c to play (amplitude 0: none) */
} Rack;

void rack_init(Rack *r);
/* Each frame, with the synth locked: follow FEZ's routes if they changed some other way, then let the hands patch. */
void rack_update(Rack *r, FezSynth *s, const XrHand hands[2], double now_ms);
void rack_draw(const Rack *r, Scene *sc);
/* The routes the cables make, into out (room for RACK_MAX_CABLES); returns how many. */
int  rack_routes(const Rack *r, RackRoute *out);
/* A jack by what it is: a source's (its SRC_TABLE row) or a parameter's (its register), or the k-th jack of a kind on MULT
   or MIX number `unit`. -1 if the rack has none. */
int  rack_source_jack(const Rack *r, int src);
int  rack_dest_jack(const Rack *r, int addr);
int  rack_unit_jack(const Rack *r, int kind, int unit, int k);
/* The rack is using this hand's trigger (to set a weight): main.c keeps it from the theremin. */
int  rack_uses_trigger(const Rack *r, int hand);

#endif
