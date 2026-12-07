/* Writing blocks by voice (src/talk.c) against a real FEZ desk: the buttons, what is sent to the helper, its answers, yes,
   no, saying more, and taking a yes back. The test is the helper: it reads the message and hands over the answers.
   `make test` runs it. */
#include <stdio.h>
#include <string.h>
#include "talk.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static FezSynth s;
static Desk d;
static Talk t;
static SDL_AudioStream *mic;
static XrHand hands[2];
static XrHand *left = &hands[HAND_LEFT];
static double now = 1000;
static Sint16 heard = 1000;              /* what the microphone hears: a steady value, so the test can tell sound apart */

/* 10 ms */
static void frame(void) {
  Sint16 buf[TALK_RATE / 100];
  for (int i = 0; i < TALK_RATE / 100; i++) buf[i] = heard;
  SDL_PutAudioStreamData(mic, buf, sizeof buf);
  now += 10;
  talk_update(&t, &d, hands, now);
  talk_io(&t);
}
static void wait_ms(int ms) { for (int i = 0; i < ms; i += 10) frame(); }
static void hold_b(int ms) { left->secondary = 1; wait_ms(ms); left->secondary = 0; frame(); }
static void press_a(void) { left->primary = 1; frame(); left->primary = 0; frame(); }

/* The helper's side: what was asked, and answering it. */
static int asked_id, asked_blk, asked_text, asked_patch, asked_sound;
static char asked[BLOCK_SRC_MAX], patch[PATCH_TEXT_BUF];
static int read_ask(void) {
  char *line = (char *)t.out, *end = memchr(t.out, '\n', 64);
  if (!end || sscanf(line, "ask %d %d %d %d %d", &asked_id, &asked_blk, &asked_text, &asked_patch, &asked_sound) != 5) return 0;
  snprintf(asked, sizeof asked, "%.*s", asked_text, end + 1);
  snprintf(patch, sizeof patch, "%.*s", asked_patch, end + 1 + asked_text);
  int whole = t.nout == (int)(end + 1 - line) + asked_text + asked_patch + asked_sound;
  t.sent = t.nout;                       /* (the pipe took it) */
  return whole;
}
static void answer(const char *kind, int id, const char *a, const char *b) {
  char m[3000];
  int n = b ? snprintf(m, sizeof m, "%s %d %d %d\n%s%s", kind, id, (int)strlen(a), (int)strlen(b), a, b)
            : snprintf(m, sizeof m, "%s %d %d\n%s", kind, id, (int)strlen(a), a);
  for (int i = 0; i < n; i += 7) talk_receive(&t, m + i, n - i < 7 ? n - i : 7);   /* in pieces, as a pipe may give it */
}

#define OLD  "C4 PITCH !\n1 GATE !\n"
#define NEW  "\\ lower\nC3 PITCH !\n1 GATE !\n"
#define COUNTER "S0 @ 1 + 16 MOD S0 !"
#define NEWER "\\ lower still\nC2 PITCH !\n1 GATE !\n"

int main(void) {
  fez_init(&s, 1);
  fez_load_blank(&s);
  desk_init(&d, &s);
  vm_set_block(&s.vm, 3, OLD);
  vm_set_block(&s.vm, 5, COUNTER);
  fez_reg_write(&s, REG_CUTOFF, 9000);
  desk_reload_editor(&d);
  while (d.ed.blk != 3) tab_editor_text(&d, ']');
  SDL_AudioSpec spec = { SDL_AUDIO_S16, 1, TALK_RATE };
  mic = SDL_CreateAudioStream(&spec, &spec);
  CHECK(talk_init(&t, NULL, mic) == 0, "ready");

  /* 1) nothing is kept until the button is held, but for the last quarter second */
  wait_ms(3000);
  CHECK(t.nsound == 0 && SDL_GetAudioStreamAvailable(mic) <= TALK_BYTES_SEC / 4, "only the last quarter second waits");
  press_a();
  CHECK(!talk_uses_a(&t) && t.state == TALK_IDLE, "with nothing on show the lower button is the pulser's");

  /* 2) held: listen, and a moment after it is let go, ask, with the block and the sound */
  hold_b(2000);
  CHECK(t.listening && t.nout == 0, "let go: still listening, for the end of the word");
  wait_ms(250);
  CHECK(read_ask() && t.state == TALK_WAIT && !t.listening, "then it asks");
  CHECK(asked_blk == 3 && !strcmp(asked, OLD), "about the editor's block, with its text");
  CHECK(asked_sound > 2.3 * TALK_BYTES_SEC && asked_sound < 2.6 * TALK_BYTES_SEC, "with the sound, and the quarter second before");
  static FezSynth copy;
  PatchInfo info;
  fez_init(&copy, 1);
  CHECK(patchfile_read(&copy, patch, &info, NULL, 0) == 0, "with the whole patch, as a file FEZ can read");
  CHECK(!strcmp(copy.vm.blocks[5].src, COUNTER) && fez_reg_read(&copy, REG_CUTOFF) == 9000, "the other blocks and the registers in it");

  /* 3) the answer: on show, and nothing in the synth changed until yes */
  answer("heard", asked_id, "an octave lower", NULL);
  CHECK(!strcmp(t.heard, "an octave lower") && t.state == TALK_WAIT, "the words first");
  answer("block", asked_id, "Plays C3.", NEW);
  CHECK(t.state == TALK_SHOW && !strcmp(t.fresh, NEW) && !strcmp(t.summary, "Plays C3."), "then the block, on show");
  CHECK(!strcmp(s.vm.blocks[3].src, OLD) && !strcmp(d.ed.text[3], OLD), "and not in the synth or the editor");
  frame();
  press_a();
  CHECK(t.state == TALK_SHOW && !strcmp(s.vm.blocks[3].src, OLD), "the lower button too soon is the pulser's, not a yes");
  wait_ms(TALK_GUARD_MS);
  CHECK(talk_uses_a(&t), "after a moment it is for yes");
  left->primary = 1; frame();
  CHECK(!strcmp(s.vm.blocks[3].src, NEW) && !strcmp(d.ed.text[3], NEW) && s.vm.blocks[3].c.ok, "yes: in the synth and the editor");
  frame();
  CHECK(t.state == TALK_IDLE && talk_uses_a(&t), "the same press, still held, is not the pulser's");
  left->primary = 0; frame();
  CHECK(!talk_uses_a(&t), "let go, the button is the pulser's again");
  CHECK(d.ed.nundo == 1 && !strcmp(d.ed.undo[0].text, OLD), "the editor's Ctrl+Z has the old one");

  /* 4) taking it back: a tap offers the old block, and yes puts it in */
  hold_b(100);
  CHECK(t.state == TALK_SHOW && !strcmp(t.fresh, OLD), "a tap: the block before, on show");
  wait_ms(600); press_a();
  CHECK(!strcmp(s.vm.blocks[3].src, OLD), "yes: back");

  /* 5) no, and saying more */
  hold_b(1000); wait_ms(250); read_ask();
  answer("block", asked_id, "Plays C3.", NEW);
  wait_ms(600);
  hold_b(1000); wait_ms(250);
  CHECK(read_ask() && !strcmp(asked, NEW) && asked_blk == 3, "held with a block on show: asks about that one");
  answer("block", asked_id, "Plays C2.", NEWER);
  CHECK(t.state == TALK_SHOW && !strcmp(t.fresh, NEWER) && !strcmp(t.base, OLD), "the newer one, against the block in the synth");
  hold_b(100);
  CHECK(t.state == TALK_IDLE && !strcmp(s.vm.blocks[3].src, OLD), "a tap: no, and nothing changed");

  /* 6) answers that do not fit: given up, about a changed block, or wrong */
  hold_b(1000); wait_ms(250); read_ask();
  hold_b(100);
  answer("block", asked_id, "Late.", NEW);
  CHECK(t.state == TALK_IDLE, "given up with a tap: its answer is dropped");
  hold_b(1000); wait_ms(250); read_ask();
  answer("block", asked_id - 1, "Old.", NEW);
  CHECK(t.state == TALK_WAIT, "an answer to an earlier request is dropped");
  answer("block", asked_id, "Wrong.", "1 FOO !\n");
  CHECK(t.state == TALK_IDLE && t.note[0], "a block FEZ does not take is never on show");
  hold_b(1000); wait_ms(250); read_ask();
  answer("error", asked_id, "I did not hear any words.", NULL);
  CHECK(t.state == TALK_IDLE && !strcmp(t.note, "I did not hear any words."), "an error is told");
  hold_b(1000); wait_ms(250); read_ask();
  answer("block", asked_id, "Plays C3.", NEW);
  fez_load_patch(&s, 1); desk_reload_editor(&d);
  frame();
  CHECK(t.state == TALK_IDLE, "another patch loaded: the new block was for the old one, and goes");
  hold_b(1000); wait_ms(250); read_ask();
  talk_receive(&t, "what is this\n", 13);
  CHECK(t.state == TALK_IDLE && t.nin == 0, "nonsense from the helper: not waiting for ever");

  /* 7) words that start with a number ("16th notes ...", as Whisper writes it): not one of the message's own numbers */
  hold_b(1000); wait_ms(250); read_ask();
  answer("heard", asked_id, "16th notes at 138 BPM", NULL);
  CHECK(t.state == TALK_WAIT && !strcmp(t.heard, "16th notes at 138 BPM"), "words that start with a number are heard");
  answer("block", asked_id, "16 steps.", NEW);
  CHECK(t.state == TALK_SHOW && !strcmp(t.summary, "16 steps.") && !strcmp(t.fresh, NEW), "and the block after them comes");
  hold_b(100);
  hold_b(1000); wait_ms(250); read_ask();
  answer("error", asked_id, "429 from the API", NULL);
  CHECK(t.state == TALK_IDLE && !strcmp(t.note, "429 from the API"), "an error that starts with a number is told");

  /* 8) half a minute is all it takes */
  hold_b(33000); wait_ms(250);
  CHECK(read_ask() && asked_sound == TALK_MAX_SOUND, "held too long: the first half minute");

  SDL_DestroyAudioStream(mic);
  if (fails) { printf("%d talk test(s) failed\n", fails); return 1; }
  printf("talk tests ok\n");
  return 0;
}
