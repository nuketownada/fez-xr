/* fez-block: check a block of FEZ code with FEZ itself, and say what it does when it runs.

   This is the test harness for writing blocks by voice (see blocks/README.md). A model writes a block; before anyone
   hears it, this program asks FEZ's own compiler whether it is a block at all, then runs it on a quiet synth to see
   what it does. The answer is one line of JSON on stdout, for blockwriter.py to read:

     {"ok":false,"error":"unknown word","token":"FOO","pos":12}       it did not compile (pos: byte offset of the token)
     {"ok":true,"slots":14,"runs":64,"fault":"","halted_at":-1,
      "writes":{"PITCH":{"count":64,"min":13824,"max":19968,"values":[...]}, ...},
      "gates":64,"routes":[["ENV","FMAMT",12000]],
      "trace":[{"PITCH":15360,"GATE":1}, ...]}

   "writes" lists every register the block wrote over its runs (each ! INC DEC, even of the value already there), how
   many times, the lowest and highest values, and up to 32 of the different values. "gates" counts the runs in which it
   played a note: wrote GATE, or clocked the step sequencer and it did. "fault" is FEZ's own one-line explanation of the first thing that went wrong, if anything
   did, and "halted_at" the run on which a fault stopped the block (-1 if none did). "trace" is the first TRACE_RUNS runs
   one by one: each register the run wrote, with the last value it wrote there, so a test can follow a sequence (a
   counter, a pattern) or see two registers move together.

   Usage:  fez-block [--runs N] [--patch FILE] [--block N] FILE      (FILE "-" reads the block from stdin)

   --patch is the patch the block is for, a FEZ patch file (patchfile.h), and --block the block's number in it. The patch
   is loaded, the new block takes its place there, and the rest of the patch plays on round it: between two runs of the
   block passes the time there would be between two pulses of its pulser, and the other blocks run in that time as theirs
   fire. So a block that reads a counter another block keeps sees it count. Only the new block's own writes are reported.
   With no patch it is FEZ's blank one, and 5 ms (one control tick) passes between runs; so too if no pulser that is on runs
   the block. The random seed is fixed, so the same block in the same patch always gives the same answer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fez.h"
#include "tables.h"
#include "patchfile.h"

#define MAX_VALUES 32
#define TRACE_RUNS 32
#define PATCH_MAX 65536                  /* room for a whole patch file, as FEZ's desktop has (PATCH_TEXT_BUF) */
#define TICK_MS 5                        /* FEZ's control tick */

typedef struct { int count, min, max, nvalues, values[MAX_VALUES]; } Writes;

static FezSynth synth;                   /* (large: kept out of main's stack) */
static Writes writes[NUM_REGS];
static int wrote_gate;                   /* the run under way wrote GATE */
static int run_now;                      /* which run is under way */
static int tested;                       /* the number of the block under test */
/* trace[r][addr]: the last value run r wrote to addr; wrote[r][addr]: whether it wrote there at all */
static int trace[TRACE_RUNS][NUM_REGS];
static unsigned char wrote[TRACE_RUNS][NUM_REGS];

/* A register's name from its address, as FEZ spells it ("" if it has none). */
static const char *reg_name(int addr) {
  for (int i = 0; i < NAME_COUNT; i++) if (NAME_TABLE[i].addr == addr) return NAME_TABLE[i].name;
  return "";
}

/* Note that the run under way wrote `value` to a register. */
static void note_write(int addr, int value) {
  if (addr < 0 || addr >= NUM_REGS) return;
  Writes *w = &writes[addr];
  if (w->count == 0 || value < w->min) w->min = value;
  if (w->count == 0 || value > w->max) w->max = value;
  w->count++;
  int seen = 0;
  for (int i = 0; i < w->nvalues; i++) seen |= w->values[i] == value;
  if (!seen && w->nvalues < MAX_VALUES) w->values[w->nvalues++] = value;
  if (addr == REG_GATE) wrote_gate = 1;
  if (run_now >= 0 && run_now < TRACE_RUNS) { trace[run_now][addr] = value; wrote[run_now][addr] = 1; }
}

/* Every write a block makes comes through here: note it if it is the tested block's, then let FEZ do it. The VM writes through its host's
   callbacks (VmHost in vm.h), so swapping this one in sees every write without changing FEZ.
   One write can play a note without the block touching PITCH or GATE: SQCLK clocks the step sequencer, which sets the
   pitch and fires the gate itself (as SQDRV says: bit 0 the pitch, bit 1 the gate). That is a note as much as any
   other, so it is noted as those writes. sq_count goes up when the sequencer moves. */
static void logging_write(void *ctx, int addr, int value, int block, unsigned *fault) {
  FezSynth *s = ctx;
  if (block != tested) { fez_write(s, addr, value, block, fault); return; }   /* the rest of the patch */
  int steps = s->sq_count;
  note_write(addr, value);
  fez_write(s, addr, value, block, fault);
  if (s->sq_count != steps) {
    if (s->mem[REG_SQDRV] & 1) note_write(REG_PITCH, s->mem[REG_PITCH]);
    if (s->mem[REG_SQDRV] & 2) note_write(REG_GATE, 1);
  }
}

/* Read a whole file (or stdin) into a string, at most cap - 1 bytes. */
static int read_text(const char *path, char *out, size_t cap) {
  FILE *f = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");
  if (!f) { fprintf(stderr, "fez-block: cannot read %s\n", path); return 0; }
  size_t n = fread(out, 1, cap - 1, f);
  out[n] = 0;
  if (f != stdin) fclose(f);
  return 1;
}

/* The milliseconds between two runs of a block: the time between pulses of the fastest pulser that is on and runs it. */
static double ms_between_runs(FezSynth *s, int block) {
  double ms = 0;
  for (int i = 0; i < NUM_PULSERS; i++) {
    if (!s->pulsers[i].on || !((fez_reg_read(s, REG_BP0 + block) >> i) & 1)) continue;
    double period = 60000.0 / fez_reg_read(s, REG_PRATE0 + i);
    if (ms == 0 || period < ms) ms = period;
  }
  return ms > TICK_MS ? ms : TICK_MS;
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

int main(int argc, char **argv) {
  int runs = 64;
  const char *patch_path = NULL, *path = NULL;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--runs") == 0 && i + 1 < argc) runs = atoi(argv[++i]);
    else if (strcmp(argv[i], "--patch") == 0 && i + 1 < argc) patch_path = argv[++i];
    else if (strcmp(argv[i], "--block") == 0 && i + 1 < argc) tested = atoi(argv[++i]);
    else path = argv[i];
  }
  if (!path || tested < 0 || tested >= NUM_BLOCKS) {
    fprintf(stderr, "usage: fez-block [--runs N] [--patch FILE] [--block 0..15] FILE   (FILE - for stdin)\n");
    return 2;
  }
  static char src[BLOCK_SRC_MAX], patch[PATCH_MAX];
  if (!read_text(path, src, sizeof src) || (patch_path && !read_text(patch_path, patch, sizeof patch))) return 2;

  /* 1) compile it, as the editor does when a block is applied */
  static Compiled c;
  vm_compile(&c, src, BLOCK_SLOTS);
  if (!c.ok) {
    char token[64] = "";
    if (c.err_pos >= 0) sscanf(src + c.err_pos, "%63s", token);
    printf("{\"ok\":false,\"error\":"); json_string(c.err);
    printf(",\"token\":"); json_string(token);
    printf(",\"pos\":%d}\n", c.err_pos);
    return 0;
  }

  /* 2) a quiet synth with the patch in it, a fixed seed, every write noted */
  fez_init(&synth, 12345);
  fez_load_blank(&synth);
  if (patch_path) {
    PatchInfo info;
    char err[160];
    int skipped = patchfile_read(&synth, patch, &info, err, sizeof err);
    if (skipped) fprintf(stderr, "fez-block: the patch: %s\n", skipped < 0 ? "not a FEZ patch file" : err);
    if (skipped < 0) return 2;                         /* (a line or two FEZ cannot read is no reason to stop) */
  }
  synth.vm.host.write = logging_write;

  /* 3) put the block in its place and run it, letting the rest of the patch play in between. The block is run from here, so
        its pulsers are taken off it, or it would run twice. */
  vm_set_block(&synth.vm, tested, src);
  double wait_ms = ms_between_runs(&synth, tested);
  fez_reg_write(&synth, REG_BP0 + tested, 0);
  int gates = 0, halted_at = -1;
  for (int r = 0; r < runs; r++) {
    wrote_gate = 0;
    run_now = r;
    vm_run_block(&synth.vm, tested);
    gates += wrote_gate;
    if (synth.vm.blocks[tested].halted && halted_at < 0) halted_at = r;
    for (double ms = 0; ms < wait_ms; ms += TICK_MS) fez_tick(&synth, TICK_MS);
  }

  /* 4) say what happened */
  char fault[160] = "";
  vm_fault_text(&synth.vm.blocks[tested], fault, sizeof fault);
  printf("{\"ok\":true,\"slots\":%d,\"runs\":%d,\"fault\":", c.count, runs);
  json_string(fault);
  printf(",\"halted_at\":%d,\"gates\":%d,\"writes\":{", halted_at, gates);
  int first = 1;
  for (int a = 0; a < NUM_REGS; a++) {
    const Writes *w = &writes[a];
    if (!w->count) continue;
    printf("%s", first ? "" : ","); first = 0;
    json_string(reg_name(a)[0] ? reg_name(a) : "?");
    printf(":{\"addr\":%d,\"count\":%d,\"min\":%d,\"max\":%d,\"values\":[", a, w->count, w->min, w->max);
    for (int i = 0; i < w->nvalues; i++) printf("%s%d", i ? "," : "", w->values[i]);
    printf("]}");
  }
  printf("},\"routes\":[");
  for (int i = 0; i < synth.nroutes; i++) {
    printf("%s[", i ? "," : "");
    json_string(SRC_TABLE[synth.routes[i].src].name); putchar(',');
    json_string(reg_name(synth.routes[i].dst));
    printf(",%d]", synth.routes[i].w);
  }
  printf("],\"trace\":[");
  for (int r = 0; r < runs && r < TRACE_RUNS; r++) {
    printf("%s{", r ? "," : "");
    int any = 0;
    for (int a = 0; a < NUM_REGS; a++) {
      if (!wrote[r][a]) continue;
      printf("%s", any ? "," : ""); any = 1;
      json_string(reg_name(a)[0] ? reg_name(a) : "?");
      printf(":%d", trace[r][a]);
    }
    printf("}");
  }
  printf("]}\n");
  return 0;
}
