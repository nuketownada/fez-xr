/* fez-play: put changes into a FEZ patch, play it, and say what happens.

   This is how what a model writes is tried before anyone hears it (see blocks/README.md). The changes are read by the code
   that reads them in the headset (src/changes.c), and go into the patch on a quiet synth, which then plays for a while. The
   answer is one line of JSON on stdout, for patchwriter.py:

     {"ok":false,"error":"line 2: there is no register FOO that a patch can set"}
     {"ok":true,"changed":[0,3],"faults":[[3,"! needs 2, stack had 1"]],
      "pulsers":[[1,552],[0,120],[0,120],[0,120]],"routes":[["ENV","PITCH",8000]],"level":16384,
      "start":{"CUTOFF":12000, ...},
      "steps":[{"ms":5,"pulsers":1,"gates":1,"regs":{"PITCH":6144}}, ...],
      "heard":[[5,{"MDLVL":14000}], ...],
      "patch":"FEZ PATCH 5\nname ..."}

   "changed" has the blocks that were changed, and "faults" what went wrong in any of them, in FEZ's words. "start" is every
   register a person can see, with the changes in and nothing played yet. There is a step for each tick in which a pulser
   fired or a note was played: when, which pulsers (a bit each), how many notes (the gate fired, by whatever it was: a block,
   the sequencer), and the registers that are not what they were at the step before, as they are when the tick is over: so if
   two blocks write PITCH in one tick, it is the one that is heard. "heard" is the registers that routes go to as the voice
   has them, the register with what the routes add (FEZ's fez_modulated_now), since a gate or a swell made with a route moves
   nothing else: at every tick when one of them is different, not only at the steps, as it can move between them. "routes", "pulsers" and "patch" (the whole patch, as FEZ
   saves one) are as they are at the end.

   A changed block that no pulser ran in that time is run 64 times at the end, only to see whether it faults.

   Usage:  fez-play [--seconds N] [--changes FILE] PATCH         (default 16 seconds; no changes: plays the patch as it is)
           fez-play [--seconds N] [--changes FILE] --example N   (FEZ's own example patch N, 1 to PATCH_COUNT, numbered as
                                                                   FEZ's tools/dump numbers them, in place of a file)

   The random seed is fixed, so the same changes to the same patch always give the same answer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "changes.h"
#include "patchfile.h"
#include "regview.h"
#include "tables.h"

#define TEXT_MAX 65536                   /* room for a whole patch file, as FEZ's desktop has (PATCH_TEXT_BUF) */
#define TICK_MS  5                       /* FEZ's control tick */
#define IDLE_RUNS 64

static FezSynth synth;                   /* (large: kept out of main's stack) */
static Changes changes;
static char patch[TEXT_MAX], text[TEXT_MAX];

/* Read a whole file into a string. */
static int read_text(const char *path, char *out) {
  FILE *f = fopen(path, "r");
  if (!f) { fprintf(stderr, "fez-play: cannot read %s\n", path); return 0; }
  size_t n = fread(out, 1, TEXT_MAX - 1, f);
  out[n] = '\0';
  fclose(f);
  return 1;
}

/* Print a string as JSON: in quotes, with quotes, backslashes and control characters escaped. */
static void json_string(const char *s) {
  putchar('"');
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') printf("\\%c", *s);
    else if ((unsigned char)*s < 32) printf("\\u%04x", *s);
    else putchar(*s);
  }
  putchar('"');
}

/* Print the registers that are not as `last` has them (or all of them), and bring `last` up to date. */
static void json_regs(const RegEntry *list, int n, int *last, int all) {
  int any = 0;
  putchar('{');
  for (int i = 0; i < n; i++) {
    int v = fez_reg_read(&synth, list[i].addr);
    if (!all && v == last[i]) continue;
    last[i] = v;
    printf("%s\"%s\":%d", any ? "," : "", list[i].name, v);
    any = 1;
  }
  putchar('}');
}

/* Into `out`, the registers routes go to, as they are heard (what is written plus what the routes add), that are not as
   `last` has them, as [ms,{...}] after a comma if `comma`: nothing at all if none is different. Returns 1 if it wrote. */
static int heard_now(FILE *out, const RegEntry *list, int n, int *last, int ms, int comma) {
  int any = 0;
  for (int i = 0; i < n; i++) {
    int routed = 0;
    for (int r = 0; r < synth.nroutes; r++) routed |= synth.routes[r].dst == list[i].addr;
    if (!routed) continue;
    int v = fez_modulated_now(&synth, list[i].addr);
    if (v == last[i]) continue;
    last[i] = v;
    if (!any) fprintf(out, "%s[%d,{", comma ? "," : "", ms);
    else fputc(',', out);
    fprintf(out, "\"%s\":%d", list[i].name, v);
    any = 1;
  }
  if (any) fputs("}]", out);
  return any;
}

/* The registers worth reporting: not those that only move by themselves all the time, which would fill every step. */
static int reported(RegEntry *out) {
  static RegEntry all[NUM_REGS];
  int n = regview_list(all, NUM_REGS), k = 0;
  for (int i = 0; i < n; i++) {
    int a = all[i].addr;
    if (a == REG_LFO || a == REG_ENV || a == REG_NOISE || a == REG_BWPOS || (a >= REG_LZX && a <= REG_LZZ) || all[i].wo) continue;
    out[k++] = all[i];
  }
  return k;
}

int main(int argc, char **argv) {
  double seconds = 16;
  const char *changes_path = NULL, *path = NULL;
  int example = 0;                                     /* --example N: FEZ's own example patch N (1..PATCH_COUNT); 0 none */
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atof(argv[++i]);
    else if (!strcmp(argv[i], "--changes") && i + 1 < argc) changes_path = argv[++i];
    else if (!strcmp(argv[i], "--example") && i + 1 < argc) example = atoi(argv[++i]);
    else path = argv[i];
  }
  if (!path == !example) { fprintf(stderr, "usage: fez-play [--seconds N] [--changes FILE] PATCH | --example N\n"); return 2; }
  if (example && (example < 1 || example > PATCH_COUNT)) { fprintf(stderr, "fez-play: the examples are 1 to %d\n", PATCH_COUNT); return 2; }
  if ((path && !read_text(path, patch)) || (changes_path && !read_text(changes_path, text))) return 2;

  /* 1) the patch, on a quiet synth with a fixed seed: a file, or one of FEZ's examples as FEZ loads it */
  PatchInfo info;
  char err[200];
  fez_init(&synth, 12345);
  if (example) {
    const PatchDef *def = &PATCH_TABLE[example - 1];
    fez_load_patch(&synth, example - 1);
    memset(&info, 0, sizeof info);
    snprintf(info.name, sizeof info.name, "%s", def->name);
    snprintf(info.desc, sizeof info.desc, "%s", def->desc ? def->desc : "");
    snprintf(info.listen, sizeof info.listen, "%s", def->listen ? def->listen : "");
  } else {
    int skipped = patchfile_read(&synth, patch, &info, err, sizeof err);
    if (skipped) fprintf(stderr, "fez-play: the patch: %s\n", skipped < 0 ? "not a FEZ patch file" : err);
    if (skipped < 0) return 2;                         /* (a line or two FEZ cannot read is no reason to stop) */
  }

  /* 2) the changes */
  if (!changes_read(&changes, &synth, text, err, sizeof err)) {
    printf("{\"ok\":false,\"error\":"); json_string(err); printf("}\n");
    return 0;
  }
  changes_apply(&changes, &synth);

  /* 3) play it, with a step for each tick in which something happened. What is heard is kept aside in a file of its
        own, and printed after the steps. */
  FILE *heard = tmpfile();
  if (!heard) { fprintf(stderr, "fez-play: no temporary file\n"); return 2; }
  int any_heard = 0;
  static RegEntry list[NUM_REGS];
  static int last[NUM_REGS], last_heard[NUM_REGS];
  int n = reported(list), any = 0;
  for (int i = 0; i < n; i++) last_heard[i] = -1;          /* (no value: the first step has every routed one) */
  printf("{\"ok\":true,\"start\":");
  json_regs(list, n, last, 1);
  printf(",\"steps\":[");
  for (int ms = TICK_MS; ms <= seconds * 1000; ms += TICK_MS) {
    fez_tick(&synth, TICK_MS);
    any_heard |= heard_now(heard, list, n, last_heard, ms, any_heard);
    int fired = 0, gates = 0;
    GateEvent gate; BufEvent buf;
    for (int i = 0; i < NUM_PULSERS; i++) fired |= (synth.pulsers[i].last_fire == synth.tick_count) << i;
    while (fez_pop_gate_event(&synth, &gate)) gates++;   /* (there is no sound here to take these, so they are ours to count) */
    while (fez_pop_buf_event(&synth, &buf)) { }
    if (!fired && !gates) continue;
    printf("%s{\"ms\":%d,\"pulsers\":%d,\"gates\":%d,\"regs\":", any ? "," : "", ms, fired, gates);
    json_regs(list, n, last, 0);
    putchar('}');
    any = 1;
  }

  printf("],\"heard\":[");
  rewind(heard);
  for (int ch; (ch = fgetc(heard)) != EOF; ) putchar(ch);
  fclose(heard);

  /* 4) how it all is at the end */
  printf("],\"pulsers\":[");
  for (int i = 0; i < NUM_PULSERS; i++) printf("%s[%d,%d]", i ? "," : "", synth.pulsers[i].on ? 1 : 0, fez_reg_read(&synth, REG_PRATE0 + i));
  printf("],\"level\":%d,\"routes\":[", synth.master_level);
  for (int i = 0; i < synth.nroutes; i++) {
    const char *dst = "?";
    for (int k = 0; k < NAME_COUNT; k++) if (NAME_TABLE[k].addr == synth.routes[i].dst) dst = NAME_TABLE[k].name;
    printf("%s[\"%s\",\"%s\",%d]", i ? "," : "", SRC_TABLE[synth.routes[i].src].name, dst, synth.routes[i].w);
  }
  patchfile_write(&synth, &info, patch, sizeof patch);
  printf("],\"patch\":"); json_string(patch);

  /* 5) the changed blocks, and their faults (after the rest, since running the idle ones here is not part of the playing) */
  printf(",\"changed\":[");
  any = 0;
  for (int b = 0; b < NUM_BLOCKS; b++) if (changes_block(&changes, b)) { printf("%s%d", any ? "," : "", b); any = 1; }
  printf("],\"faults\":[");
  any = 0;
  for (int b = 0; b < NUM_BLOCKS; b++) {
    if (!changes_block(&changes, b)) continue;
    char fault[160] = "";
    if (synth.vm.blocks[b].runs == 0) for (int i = 0; i < IDLE_RUNS; i++) { vm_run_block(&synth.vm, b); fez_tick(&synth, TICK_MS); }
    vm_fault_text(&synth.vm.blocks[b], fault, sizeof fault);
    if (!fault[0]) continue;
    printf("%s[%d,", any ? "," : "", b); json_string(fault); putchar(']');
    any = 1;
  }
  printf("]}\n");
  return 0;
}
