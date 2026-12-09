/* FEZ by voice (src/talk.c) against a real FEZ desk: the buttons, what is sent to the helper, its answers, yes, no, saying
   more, and taking a yes back. The test is the helper: it reads the message and hands over the answers.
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

/* The helper's side: what was asked or dropped, and answering it. */
static int asked_id, asked_blk, asked_patch, asked_changes, asked_history, asked_sound, dropped_id;
static char patch[PATCH_TEXT_BUF], pending[PATCH_TEXT_BUF], history[TALK_HISTORY * TALK_ENTRY];
/* Everything on its way to the helper: drops, then a request. 1 if there was a whole request, and nothing after it. */
static int read_ask(void) {
  char *at = (char *)t.out, *end;
  int got = 0;
  while (at < (char *)t.out + t.nout && (end = memchr(at, '\n', 96)) != NULL) {
    if (sscanf(at, "drop %d", &dropped_id) == 1) { at = end + 1; continue; }
    if (sscanf(at, "ask %d %d %d %d %d %d", &asked_id, &asked_blk, &asked_patch, &asked_changes, &asked_history, &asked_sound) != 6) return 0;
    snprintf(patch, sizeof patch, "%.*s", asked_patch, end + 1);
    snprintf(pending, sizeof pending, "%.*s", asked_changes, end + 1 + asked_patch);
    snprintf(history, sizeof history, "%.*s", asked_history, end + 1 + asked_patch + asked_changes);
    at = end + 1 + asked_patch + asked_changes + asked_history + asked_sound;
    got = 1;
  }
  int whole = got && at == (char *)t.out + t.nout;
  t.sent = t.nout;                       /* (the pipe took it) */
  return whole;
}
static void answer(const char *kind, int id, const char *a, const char *b) {
  static char m[PATCH_TEXT_BUF];
  int n = b ? snprintf(m, sizeof m, "%s %d %d %d\n%s%s", kind, id, (int)strlen(a), (int)strlen(b), a, b)
            : snprintf(m, sizeof m, "%s %d %d\n%s", kind, id, (int)strlen(a), a);
  for (int i = 0; i < n; i += 7) talk_receive(&t, m + i, n - i < 7 ? n - i : 7);   /* in pieces, as a pipe may give it */
  frame();                               /* changes go on show at the next update, which has the synth */
}
/* Hold the button, ask, and get these changes back. */
static void get(const char *summary, const char *changes) {
  hold_b(1000); wait_ms(250); read_ask();
  answer("changes", asked_id, summary, changes);
}

#define OLD   "C4 PITCH !\n1 GATE !\n"
#define LOWER "\\ lower\nC3 PITCH !\n1 GATE !"
#define NEW   "reg CUTOFF 7000\npulser 0 on 1 rate 552\nblock 3\n> \\ lower\n> C3 PITCH !\n> 1 GATE !\n"
#define COUNTER "S0 @ 1 + 16 MOD S0 !"
#define SRC(b) s.vm.blocks[b].src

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
  hold_b(100);
  CHECK(t.state == TALK_IDLE, "a tap with nothing done yet: nothing to take back");
  wait_ms(500);

  /* 2) held: listen, and a moment after it is let go, ask, with the patch and the sound */
  hold_b(2000);
  CHECK(t.listening && t.nout == 0, "let go: still listening, for the end of the word");
  wait_ms(250);
  CHECK(read_ask() && t.state == TALK_WAIT && !t.listening, "then it asks");
  CHECK(asked_blk == 3 && !asked_changes, "with the chosen block's number, and no changes, since none are on show");
  CHECK(asked_sound > 2.3 * TALK_BYTES_SEC && asked_sound < 2.6 * TALK_BYTES_SEC, "with the sound, and the quarter second before");
  static FezSynth copy;
  PatchInfo info;
  fez_init(&copy, 1);
  CHECK(patchfile_read(&copy, patch, &info, NULL, 0) == 0, "with the whole patch, as a file FEZ can read");
  CHECK(!strcmp(copy.vm.blocks[5].src, COUNTER) && fez_reg_read(&copy, REG_CUTOFF) == 9000, "its blocks and registers in it");

  /* 3) the answer: on show, and nothing in the synth changed until yes */
  answer("heard", asked_id, "an octave lower", NULL);
  CHECK(!strcmp(t.heard, "an octave lower") && t.state == TALK_WAIT, "the words first");
  answer("changes", asked_id, "Plays C3.", NEW);
  CHECK(t.state == TALK_SHOW && t.ch.n == 3 && !strcmp(t.summary, "Plays C3."), "then the changes, on show");
  CHECK(!strcmp(SRC(3), OLD) && !strcmp(d.ed.text[3], OLD) && fez_reg_read(&s, REG_CUTOFF) == 9000 && !s.pulsers[0].on, "and not in the synth or the editor");
  press_a();
  CHECK(t.state == TALK_SHOW && !strcmp(SRC(3), OLD), "the lower button too soon is the pulser's, not a yes");
  wait_ms(TALK_GUARD_MS);
  CHECK(talk_uses_a(&t), "after a moment it is for yes");
  left->primary = 1; frame();
  CHECK(!strcmp(SRC(3), LOWER) && !strcmp(d.ed.text[3], LOWER) && s.vm.blocks[3].c.ok, "yes: the code is in the synth and the editor");
  CHECK(fez_reg_read(&s, REG_CUTOFF) == 7000 && s.pulsers[0].on && fez_reg_read(&s, REG_PRATE0) == 552, "and the settings with it");
  frame();
  CHECK(t.state == TALK_IDLE && talk_uses_a(&t), "the same press, still held, is not the pulser's");
  left->primary = 0; frame();
  CHECK(!talk_uses_a(&t), "let go, the button is the pulser's again");
  CHECK(d.ed.nundo == 1 && !strcmp(d.ed.undo[0].text, OLD), "the editor's Ctrl+Z has the old code");
  CHECK(!asked_history, "the first request has no history");
  CHECK(t.nhistory == 1 && strstr(t.history[0], "\"an octave lower\"") && strstr(t.history[0], "Plays C3.")
        && strstr(t.history[0], "said yes") && strstr(t.history[0], "reg CUTOFF 9000") && strstr(t.history[0], "> C4 PITCH !"),
        "a yes is remembered: the words, the sentence, and what would take it back (the old code)");

  /* 4) taking it back, all of it: a tap offers that, and yes does it. And that can be taken back too. */
  hold_b(100);
  CHECK(t.state == TALK_SHOW && fez_reg_read(&s, REG_CUTOFF) == 7000, "a tap: offers to put it back, and has not yet");
  wait_ms(600); press_a();
  CHECK(!strcmp(d.ed.text[3], "C4 PITCH !\n1 GATE !\n") || !strcmp(d.ed.text[3], "C4 PITCH !\n1 GATE !"), "yes: the code is back");
  CHECK(fez_reg_read(&s, REG_CUTOFF) == 9000 && !s.pulsers[0].on, "and the settings");
  hold_b(100); wait_ms(600); press_a();
  CHECK(!strcmp(SRC(3), LOWER) && s.pulsers[0].on, "and back again");
  CHECK(t.nhistory == 3 && strstr(t.history[1], "took back") && strstr(t.history[2], "took back"), "a putting back is remembered as one");

  /* 5) no, and saying more */
  get("Opens it.", "reg CUTOFF 20000\n");
  wait_ms(600);
  hold_b(1000); wait_ms(250);
  CHECK(read_ask() && !strcmp(pending, "reg CUTOFF 20000\n") && strstr(patch, "reg CUTOFF 7000"), "held with changes on show: asks about those, for the patch without them");
  answer("changes", asked_id, "Opens it less.", "reg CUTOFF 15000\n");
  CHECK(t.state == TALK_SHOW && t.ch.n == 1 && t.ch.c[0].value == 15000 && t.ch.c[0].was == 7000, "the newer ones, against the synth");
  CHECK(strstr(history, "said yes") && strstr(history, "took back") && strstr(history, "said what to change in it"),
        "the history goes with the request, saying more about the changes on show among it");
  hold_b(100);
  CHECK(t.state == TALK_IDLE && fez_reg_read(&s, REG_CUTOFF) == 7000, "a tap: no, and nothing changed");
  CHECK(strstr(t.history[t.nhistory - 1], "said no") && strstr(t.history[t.nhistory - 1], "reg CUTOFF 15000"), "a no is remembered, with what was turned down");
  for (int i = 0; i < TALK_HISTORY; i++) { get("Opens it.", "reg CUTOFF 20000\n"); wait_ms(600); hold_b(100); }
  CHECK(t.nhistory == TALK_HISTORY && strstr(t.history[0], "Opens it."), "only the last few are remembered");

  /* 6) new parts in other blocks: all go in at once, and the board goes to the first of them */
  get("Two parts.", "reg BP7 1\nblock 7\n> 1 S1 !\nblock 9\n> 2 S2 !\nremove block 5\n");
  wait_ms(600); press_a();
  CHECK(!strcmp(SRC(7), "1 S1 !") && !strcmp(SRC(9), "2 S2 !") && !SRC(5)[0] && !d.ed.text[5][0], "several blocks, and one emptied");
  CHECK(d.ed.blk == 5 && !strcmp(SRC(3), LOWER), "the first changed one is chosen, and the one that was is as it was");
  while (d.ed.blk != 3) tab_editor_text(&d, ']');

  /* 7) what was moved by hand meanwhile stays moved */
  get("Folds.", "reg FOLD 5000\n");
  fez_reg_write(&s, REG_CUTOFF, 1234);
  wait_ms(600); press_a();
  CHECK(fez_reg_read(&s, REG_FOLD) == 5000 && fez_reg_read(&s, REG_CUTOFF) == 1234, "only what was named changes");

  /* 8) answers that do not fit: given up, about a changed patch, or wrong */
  hold_b(1000); wait_ms(250); read_ask();
  int nh = t.nhistory;
  hold_b(100);
  CHECK(t.state == TALK_IDLE && !strcmp(t.note, "DROPPED") && t.nout > t.sent, "a tap while it is worked on: dropped");
  read_ask();
  CHECK(dropped_id == asked_id, "and the helper is told, so it need not finish");
  answer("changes", asked_id, "Late.", NEW);
  CHECK(t.state == TALK_IDLE && t.nhistory == nh, "its answer is dropped, and it is not in the history");
  hold_b(1000); wait_ms(250); read_ask();
  hold_b(1000); wait_ms(250);
  CHECK(read_ask() && dropped_id == asked_id - 1, "asked again before the answer came: the first is dropped");
  answer("changes", asked_id - 1, "Old.", NEW);
  CHECK(t.state == TALK_WAIT, "an answer to an earlier request is dropped");
  answer("changes", asked_id, "Wrong.", "reg CUTOFF 1\nblock 3\n> 1 FOO !\n");
  CHECK(t.state == TALK_IDLE && strstr(t.note, "FOO") && fez_reg_read(&s, REG_CUTOFF) == 1234, "changes FEZ does not take are never on show");
  hold_b(1000); wait_ms(250); read_ask();
  answer("error", asked_id, "I did not hear any words.", NULL);
  CHECK(t.state == TALK_IDLE && !strcmp(t.note, "I did not hear any words."), "an error is told");
  get("Plays C3.", NEW);
  snprintf(d.ed.text[3], BLOCK_SRC_MAX, "typed meanwhile");
  frame();
  CHECK(t.state == TALK_IDLE && strstr(t.note, "ASK AGAIN"), "its block was typed in: the changes no longer fit");
  snprintf(d.ed.text[3], BLOCK_SRC_MAX, "%s", SRC(3));
  get("Opens it.", "reg CUTOFF 20000\n");
  fez_load_patch(&s, 1); desk_reload_editor(&d);
  snprintf(d.loaded_name, sizeof d.loaded_name, "Another");
  frame();
  CHECK(t.state == TALK_IDLE, "another patch loaded: the changes were for the old one, and go");
  hold_b(1000); wait_ms(250); read_ask();
  CHECK(!asked_history && t.nhistory == 0, "and so does the history");
  hold_b(100);
  hold_b(100);
  CHECK(t.state == TALK_IDLE, "and what was done to the old one is not taken back in the new one");
  hold_b(1000); wait_ms(250); read_ask();
  talk_receive(&t, "what is this\n", 13);
  CHECK(t.state == TALK_IDLE && t.nin == 0, "nonsense from the helper: not waiting for ever");

  /* 9) words that start with a number ("16th notes ...", as Whisper writes it): not one of the message's own numbers */
  hold_b(1000); wait_ms(250); read_ask();
  answer("heard", asked_id, "16th notes at 138 BPM", NULL);
  CHECK(t.state == TALK_WAIT && !strcmp(t.heard, "16th notes at 138 BPM"), "words that start with a number are heard");
  answer("changes", asked_id, "16 steps.", NEW);
  CHECK(t.state == TALK_SHOW && !strcmp(t.summary, "16 steps."), "and the changes after them come");
  hold_b(100);
  hold_b(1000); wait_ms(250); read_ask();
  answer("error", asked_id, "429 from the API", NULL);
  CHECK(t.state == TALK_IDLE && !strcmp(t.note, "429 from the API"), "an error that starts with a number is told");

  /* 10) half a minute is all it takes */
  hold_b(33000); wait_ms(250);
  CHECK(read_ask() && asked_sound == TALK_MAX_SOUND, "held too long: the first half minute");

  SDL_DestroyAudioStream(mic);
  if (fails) { printf("%d talk test(s) failed\n", fails); return 1; }
  printf("talk tests ok\n");
  return 0;
}
