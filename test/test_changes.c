/* Changes to a patch as text (src/changes.c) against a real synth: each kind of line, refusing a wrong one whole, and taking
   them back. `make test` runs it. */
#include <stdio.h>
#include <string.h>
#include "changes.h"
#include "patchfile.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static FezSynth s;
static Changes ch;
static char err[200], undo[65536], before[65536], after[65536];
static const PatchInfo INFO = { "x", "", "" };

static int put_in(const char *text) {
  if (!changes_read(&ch, &s, text, err, sizeof err)) return 0;
  changes_undo(&ch, &s, undo, sizeof undo);
  changes_apply(&ch, &s);
  return 1;
}
/* These are refused, the reason has `why` in it, and nothing has changed. */
static void refused(const char *text, const char *why) {
  patchfile_write(&s, &INFO, before, sizeof before);
  int ok = put_in(text);
  patchfile_write(&s, &INFO, after, sizeof after);
  if (ok || !strstr(err, why) || strcmp(before, after)) { printf("FAIL: refused whole: %s (%s)\n", text, err); fails++; }
}

int main(void) {
  char words[80];
  fez_init(&s, 1);
  fez_load_blank(&s);
  fez_reg_write(&s, REG_CUTOFF, 11000);
  unsigned fault = 0;
  fez_set_route(&s, REG_LFO, REG_CUTOFF, 4000, &fault);
  vm_set_block(&s.vm, 2, "C3 PITCH !\n1 GATE !");

  /* 1) every kind of line at once */
  CHECK(put_in("pulser 0 on 1 rate 552\nreg BP0 1\n\n# a comment\nreg cutoff 7000\nreg SQ0 G4\nreg S3 -5\nroute LZX FOLD 9000\n"
               "remove route LFO CUTOFF\nremove block 2\nblock 0\n> \\ a kick\n> C1 PITCH !  1 GATE !\nlevel 9000\nca 90 10836 0 4\n"), err);
  CHECK(s.pulsers[0].on && fez_reg_read(&s, REG_PRATE0) == 552 && fez_reg_read(&s, REG_BP0) == 1, "a pulser on, at its rate, and wired");
  CHECK(fez_reg_read(&s, REG_CUTOFF) == 7000 && fez_reg_read(&s, REG_S0 + 3) == -5, "registers, in any case, and signed");
  CHECK(fez_reg_read(&s, REG_SQ0) == 67 * 256, "a value can be a note");
  CHECK(s.nroutes == 1 && s.routes[0].dst == REG_FOLD && s.routes[0].w == 9000, "a route in, and one out");
  CHECK(!strcmp(s.vm.blocks[0].src, "\\ a kick\nC1 PITCH !  1 GATE !") && s.vm.blocks[0].c.ok, "a block's source");
  CHECK(!s.vm.blocks[2].src[0] && changes_block(&ch, 2) && !changes_block(&ch, 1), "a block emptied");
  CHECK(s.master_level == 9000 && fez_reg_read(&s, REG_CARULE) == 90, "the level, and the automaton");
  fez_tick(&s, 5);
  CHECK(s.vm.blocks[0].runs == 1, "a pulser turned on fires at once");
  changes_words(&ch, 2, words, sizeof words);
  CHECK(!strcmp(words, "CUTOFF 11000 > 7000"), "in words");
  changes_words(&ch, 1, words, sizeof words);
  CHECK(!strcmp(words, "B0 RUN BY P0"), "and a mask of pulsers by their names");

  /* 2) taken back: the patch is as it was */
  CHECK(put_in(undo), err);
  patchfile_write(&s, &INFO, after, sizeof after);
  CHECK(strstr(after, "pulser 0 on 0 rate 120") && strstr(after, "route LFO CUTOFF 4000") && strstr(after, "block 2\n> C3 PITCH !\n> 1 GATE !")
        && strstr(after, "reg CUTOFF 11000") && !strstr(after, "block 0") && !strstr(after, "FOLD 9000") && !strstr(after, "SQ0"), "the undo puts it all back");

  /* 3) playing on: what was in motion is not reset */
  for (int i = 0; i < 100; i++) fez_tick(&s, 5);
  unsigned long ticks = s.tick_count; double phase = s.lfo_phase;
  CHECK(put_in("reg FOLD 5000\n") && s.tick_count == ticks && s.lfo_phase == phase, "the rest plays on");
  CHECK(put_in("remove reg CUTOFF\n"), err);
  static int16_t def[NUM_REGS];
  fez_default_registers(def);
  CHECK(fez_reg_read(&s, REG_CUTOFF) == def[REG_CUTOFF], "a register removed is at its default");
  CHECK(put_in("reg GATE 1\n") && !undo[0] && fez_reg_read(&s, REG_GATE) == 1, "what only happens, happens, and has no undo");
  CHECK(put_in("reg FOLD 1\nreg FOLD 2\n") && ch.n == 1 && fez_reg_read(&s, REG_FOLD) == 2, "said twice: the last one");

  /* 4) one wrong line refuses them all */
  refused("reg FOLD 99\nreg FOO 3\n", "FOO");
  refused("reg FOLD 99\nreg LZX 3\n", "read only");
  refused("reg FOLD 99\nreg FOLD CUTOFF\n", "not a value");
  refused("reg FOLD\n", "not a value");
  refused("reg FOLD 99\nroute ENV GATE 5\n", "not a destination");
  refused("reg FOLD 99\nremove route ENV FOLD\n", "no route");
  refused("reg FOLD 99\nblock 1\n> 1 FOO !\n", "FOO");
  refused("block 1\nreg FOLD 99\n", "no source");
  refused("block 16\n> 1 DROP\n", "0 to 15");
  refused("reg FOLD 99\npulser 0 rate 5\n", "pulser 0 on 1 rate 120");
  refused("pulser 0 on 1 rate 5000\n", "10 to 600");
  refused("remove pulser 0\n", "only a reg");
  refused("make it nice\n", "not a line");
  static char many[4096];
  int n = 0, src = 1;
  for (int i = 0; i < MAX_ROUTES; i++) n += snprintf(many + n, sizeof many - (size_t)n, "route %s FOLD 5\n", SRC_TABLE[src++].name);
  refused(many, "room for 16");

  if (fails) { printf("%d changes test(s) failed\n", fails); return 1; }
  printf("changes tests ok\n");
  return 0;
}
