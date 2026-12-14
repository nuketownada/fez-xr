/* The glide (src/glide.c) against a real FEZ synth, no headset needed. `make test` builds and runs it (and FEZ's own tests). */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "glide.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static FezSynth s;
static int reg(int addr) { return fez_reg_read(&s, addr); }

int main(void) {
  Glide g;
  fez_init(&s, 1);
  fez_load_blank(&s);
  glide_init(&g);
  int root = reg(REG_STKROOT);
  /* 1) with no snap, any pitch exactly, and the level is the gate */
  glide_play(&g, &s, 3.5, 0.5, 0);
  CHECK(reg(REG_PITCH) == root + 3 * 256 + 128 && abs(reg(REG_LPG) - 16384) <= 1 && s.kb_n == 0, "glide: any pitch, LPG from the level, no note");
  glide_play(&g, &s, -2, 2, 0);
  CHECK(reg(REG_PITCH) == root - 512 && reg(REG_LPG) == 32767, "below the root too, and the level stops at full");
  /* 2) snap pulls toward the scale's degrees (a blank patch: major, so degrees 0 2 4 5 7 9 11 12 ...) */
  CHECK(fez_scale_degree(reg(REG_STKSCALE), 1) == 512, "the test assumes the second degree is two semitones up");
  glide_play(&g, &s, 0.4, 1, 1);
  CHECK(abs(reg(REG_PITCH) - root) < 8, "full snap: near a degree the pitch sits on it");
  glide_play(&g, &s, 1.0, 1, 1);
  CHECK(reg(REG_PITCH) == root + 256, "half way between two degrees it is half way, at any snap");
  glide_play(&g, &s, 0.4, 1, 0.5);
  int half = reg(REG_PITCH);
  CHECK(half > root && half < root + (int)lround(0.4 * 256), "some snap: part of the way to the degree");
  /* 3) a slide never jumps: sweep two octaves in small steps at full snap */
  int last = -1, biggest = 0;
  for (int i = 0; i <= 2400; i++) {
    glide_play(&g, &s, i / 100.0, 1, 1);
    if (last >= 0 && abs(reg(REG_PITCH) - last) > biggest) biggest = abs(reg(REG_PITCH) - last);
    last = reg(REG_PITCH);
  }
  CHECK(biggest < 64, "full snap still slides: no step of a hundredth of a semitone moves it a quarter semitone");
  CHECK(last == root + 24 * 256, "and two octaves up lands on the octave");
  /* 4) far outside any sensible range: still a real pitch (clamped), never garbage. Each snap makes a different curve
        (0.5 an even power, 0.3 a fractional one), and each went wrong differently before the guard in pull(). */
  static const double SNAPS[] = { 0, 0.3, 0.5, 1 };
  int ok = 1;
  for (int i = 0; i < 4; i++) {
    glide_play(&g, &s, 1000, 1, SNAPS[i]);  if (reg(REG_PITCH) != 32767) ok = 0;
    glide_play(&g, &s, 300, 1, SNAPS[i]);   if (reg(REG_PITCH) != 32767) ok = 0;
    glide_play(&g, &s, -1000, 1, SNAPS[i]); if (reg(REG_PITCH) != 0) ok = 0;
  }
  CHECK(ok, "a glide far outside the range is clamped to the top or the bottom, at any pull");
  /* 5) release shuts the gate it opened, and only that */
  glide_release(&g, &s);
  CHECK(reg(REG_LPG) == 0 && !g.on, "release shuts the gate");
  fez_reg_write(&s, REG_LPG, 7000);
  glide_release(&g, &s);
  CHECK(reg(REG_LPG) == 7000, "a second release leaves LPG alone");
  /* 6) a scale past the first eight, as the stick plays it: 0x13 is the blues (0 3 5 6 7 10). Before FEZ 0.10.1 a scale
        above 7 counted as 7, and the glide kept that rule after FEZ dropped it, so it pulled toward the wrong notes. */
  fez_reg_write(&s, REG_STKSCALE, 0x13);
  CHECK(fez_scale_degree(reg(REG_STKSCALE), 1) == 768, "the test assumes the blues' second degree is three semitones up");
  glide_play(&g, &s, 2.9, 1, 1);
  CHECK(abs(reg(REG_PITCH) - (root + 768)) < 8, "full snap in the blues: near its minor third the pitch sits on it");

  if (fails) { printf("%d glide test(s) failed\n", fails); return 1; }
  printf("glide tests ok\n");
  return 0;
}
