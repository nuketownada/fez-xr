/* Writing blocks by voice: see talk.h. */
#include <stdio.h>
#include <string.h>
#include "talk.h"
#include "palette.h"
#include "text.h"

#define PREROLL (TALK_BYTES_SEC / 4)              /* sound kept from before the button went down */
#define NOTE_MS 6000

static const XrBuzz BUZZ_LISTEN = { 0.5f, 20 };   /* speak now */
static const XrBuzz BUZZ_SHOW   = { 0.6f, 40 };   /* a block has come */
static const XrBuzz BUZZ_YES    = { 0.5f, 15 };
static const XrBuzz BUZZ_WRONG  = { 0.9f, 80 };

int talk_init(Talk *t, const char *helper, SDL_AudioStream *mic) {
  memset(t, 0, sizeof *t);
  t->mic = mic;
  t->was_a = t->was_b = 1;                                         /* (a button already down at the start is not a press) */
  if (!helper) return 0;
  const char *args[] = { helper, NULL };
  t->helper = SDL_CreateProcess(args, true);
  if (!t->helper) { SDL_Log("talk: cannot run %s: %s", helper, SDL_GetError()); return -1; }
  return 0;
}

void talk_free(Talk *t) {
  if (t->helper) { SDL_KillProcess(t->helper, true); SDL_DestroyProcess(t->helper); }
  t->helper = NULL;
}

static void go(Talk *t, int state) { t->state = state; t->since = t->now; }

static void say(Talk *t, const char *text) {
  snprintf(t->note, sizeof t->note, "%s", text);
  t->note_until = t->now + NOTE_MS;
}

/* ---------------------------------------------------------------- asking, and the answer */

/* The whole patch as it plays now, as FEZ would save it. Returns its length (0 if it does not fit: then the block goes alone). */
static int patch_text(const Desk *d, char *out, size_t cap) {
  PatchInfo info = d->pat.info;
  snprintf(info.name, sizeof info.name, "%s", d->loaded_name);
  int n = patchfile_write(d->synth, &info, out, cap);
  return n < 0 ? 0 : n;
}

/* Send the sound, with the block it is about (the one on show if there is one, "... but slower", or the editor's) and the patch. */
static void ask(Talk *t, Desk *d) {
  if (t->sent < t->nout) { say(t, "STILL SENDING THE LAST ONE"); t->buzz = BUZZ_WRONG; return; }
  const char *text = t->fresh;
  if (t->state != TALK_SHOW) {
    t->blk = d->ed.blk;
    snprintf(t->base, sizeof t->base, "%s", d->ed.text[t->blk]);
    text = t->base;
  }
  static char patch[PATCH_TEXT_BUF];                               /* (large: kept off the stack) */
  int n = (int)strlen(text), np = patch_text(d, patch, sizeof patch);
  t->nout = snprintf((char *)t->out, 64, "ask %d %d %d %d %d\n", ++t->id, t->blk, n, np, t->nsound);
  memcpy(t->out + t->nout, text, (size_t)n); t->nout += n;
  memcpy(t->out + t->nout, patch, (size_t)np); t->nout += np;
  memcpy(t->out + t->nout, t->sound, (size_t)t->nsound); t->nout += t->nsound;
  t->sent = 0;
  t->heard[0] = t->note[0] = '\0';
  go(t, TALK_WAIT);
}

/* A new block: FEZ compiles it once more, here, so that whatever the helper did, only a block FEZ takes is ever on show. */
static void show(Talk *t, const char *summary, const char *text) {
  static Compiled c;
  vm_compile(&c, text, BLOCK_SLOTS);
  if (!c.ok) { go(t, TALK_IDLE); say(t, "THE NEW BLOCK DOES NOT COMPILE"); t->buzz = BUZZ_WRONG; return; }
  snprintf(t->fresh, sizeof t->fresh, "%s", text);
  snprintf(t->summary, sizeof t->summary, "%s", summary);
  t->buzz = BUZZ_SHOW;
  go(t, TALK_SHOW);
}

/* One whole message from the helper: its kind and number, and the one or two texts after its line. */
static void message(Talk *t, const char *kind, int id, const char *a, int na, const char *b, int nb) {
  char first[TALK_TEXT], second[BLOCK_SRC_MAX];
  snprintf(first, sizeof first, "%.*s", na, a);
  if (!strcmp(kind, "error") && id == 0) { say(t, first); return; }   /* not about a request: the helper itself */
  if (id != t->id || t->state != TALK_WAIT) return;                   /* given up, or asked again since */
  if (!strcmp(kind, "heard")) snprintf(t->heard, sizeof t->heard, "%s", first);
  else if (!strcmp(kind, "error")) { go(t, TALK_IDLE); say(t, first); t->buzz = BUZZ_WRONG; }
  else if (!strcmp(kind, "block")) {
    if (nb >= BLOCK_SRC_MAX) { go(t, TALK_IDLE); say(t, "THE NEW BLOCK IS TOO LONG"); t->buzz = BUZZ_WRONG; return; }
    snprintf(second, sizeof second, "%.*s", nb, b);
    show(t, first, second);
  }
}

void talk_receive(Talk *t, const char *bytes, int n) {
  while (n > 0) {
    int room = (int)sizeof t->in - 1 - t->nin, take = n < room ? n : room;
    memcpy(t->in + t->nin, bytes, (size_t)take);
    t->nin += take; bytes += take; n -= take;
    t->in[t->nin] = '\0';
    char *end;
    while ((end = memchr(t->in, '\n', (size_t)t->nin)) != NULL) {     /* each whole message there is */
      char kind[16];
      int id = 0, na = 0, nb = 0, line = (int)(end - t->in) + 1;
      *end = '\0';                                                   /* the line alone: sscanf would read on past its end, and take a
                                                                        number the text starts with ("16th notes") for one of its own */
      int got = sscanf(t->in, "%15s %d %d %d", kind, &id, &na, &nb);
      *end = '\n';                                                   /* (if the rest is still to come, the line is read again) */
      if (got < 3 || na < 0 || nb < 0 || na > (int)sizeof t->in || nb > (int)sizeof t->in || line + na + nb > (int)sizeof t->in - 1) {
        SDL_Log("talk: the helper sent something else than a message");
        t->nin = 0;
        if (t->state == TALK_WAIT) go(t, TALK_IDLE);
        say(t, "THE HELPER IS NOT MAKING SENSE");
        break;
      }
      if (t->nin < line + na + nb) break;                             /* the rest is still to come */
      message(t, kind, id, t->in + line, na, t->in + line + na, nb);
      t->nin -= line + na + nb;
      memmove(t->in, t->in + line + na + nb, (size_t)t->nin + 1);
    }
  }
}

/* ---------------------------------------------------------------- the buttons */

/* Yes: the new block goes into the editor and the synth, as typing it and pressing Ctrl+Enter would. */
static void accept(Talk *t, Desk *d) {
  Editor *e = &d->ed;
  if (e->blk == t->blk) {                                          /* on the editor's screen: Ctrl+Z there can take it back */
    EdSnap *s = &e->undo[e->nundo < ED_UNDO ? e->nundo++ : ED_UNDO - 1];
    memcpy(s->text, e->text[t->blk], BLOCK_SRC_MAX);
    s->cursor = e->cursor;
    e->cursor = 0; e->anchor = -1; e->top = 0; e->nredo = 0; e->typing = 0; e->cycle = 0;
  }
  snprintf(t->undo_old, sizeof t->undo_old, "%s", t->base);
  snprintf(t->undo_new, sizeof t->undo_new, "%s", t->fresh);
  t->undo_blk = t->blk; t->can_undo = 1;
  snprintf(e->text[t->blk], BLOCK_SRC_MAX, "%s", t->fresh);
  vm_set_block(&d->synth->vm, t->blk, t->fresh);
  char m[64];
  snprintf(m, sizeof m, "APPLIED B%X", t->blk);
  say(t, m);
  t->buzz = BUZZ_YES;
  go(t, TALK_IDLE);
}

/* A tap with nothing on show: offer the block there was before the last yes, if what that put in is still there. */
static void offer_undo(Talk *t, const Desk *d) {
  if (!t->can_undo || strcmp(d->ed.text[t->undo_blk], t->undo_new) != 0) return;
  t->blk = t->undo_blk;
  snprintf(t->base, sizeof t->base, "%s", t->undo_new);
  t->heard[0] = '\0';
  show(t, "The block as it was before.", t->undo_old);
}

void talk_update(Talk *t, Desk *d, const XrHand hands[2], double now_ms) {
  const XrHand *l = &hands[HAND_LEFT];
  int a = l->primary && !t->was_a, b = l->secondary && !t->was_b, b_up = !l->secondary && t->was_b;
  t->was_a = l->primary; t->was_b = l->secondary;
  if (!l->primary) t->a_taken = 0;
  t->now = now_ms;

  /* 1) the block changed under a request or a new block (typed in, another patch loaded): the answer no longer fits */
  if (t->state != TALK_IDLE && strcmp(d->ed.text[t->blk], t->base) != 0) {
    go(t, TALK_IDLE);
    t->listening = t->tail = 0;
    say(t, "THE BLOCK CHANGED MEANWHILE: ASK AGAIN");
    t->buzz = BUZZ_WRONG;
    return;
  }

  /* 2) the upper button: down, listen; up soon, a tap; up later, a little more listening, then ask */
  if (b && !t->listening) { t->listening = 1; t->tail = 0; t->down_at = now_ms; t->nsound = 0; t->level = 0; t->buzz = BUZZ_LISTEN; }
  else if (b_up && t->listening && !t->tail) {
    if (now_ms - t->down_at >= TALK_TAP_MS) { t->tail = 1; t->tail_until = now_ms + TALK_TAIL_MS; }
    else {
      t->listening = 0;
      if (t->state == TALK_IDLE) offer_undo(t, d);
      else go(t, TALK_IDLE);
    }
  }
  if (t->tail && now_ms >= t->tail_until) { t->listening = t->tail = 0; ask(t, d); }

  /* 3) the lower button: yes, to a block that has been on show long enough to be what you mean */
  if (a && talk_uses_a(t)) { t->a_taken = 1; accept(t, d); }
}

int talk_uses_a(const Talk *t) {
  return t->a_taken || (t->state == TALK_SHOW && !t->listening && t->now - t->since >= TALK_GUARD_MS);
}

/* ---------------------------------------------------------------- the microphone and the pipes */

static void helper_gone(Talk *t) {
  SDL_Log("talk: the helper has stopped");
  talk_free(t);
  t->nout = t->sent = 0;
  if (t->state == TALK_WAIT) go(t, TALK_IDLE);
  say(t, "THE VOICE HELPER HAS STOPPED: SEE THE TERMINAL");
  t->note_until = t->now + 1e12;                                   /* (it will not come back: keep saying so) */
}

void talk_io(Talk *t) {
  t->buzz.amplitude = 0;                                           /* last frame's has been played */
  /* 1) the microphone: into the message while listening, or only its last quarter second */
  int waiting;
  while ((waiting = SDL_GetAudioStreamAvailable(t->mic)) > (t->listening ? 0 : PREROLL)) {
    Sint16 buf[512];
    int want = t->listening ? (int)sizeof buf : waiting - PREROLL;
    int got = SDL_GetAudioStreamData(t->mic, buf, want < (int)sizeof buf ? (want & ~1) : (int)sizeof buf);
    if (got <= 0) break;
    if (!t->listening) continue;
    t->level *= 0.9f;
    for (int i = 0; i < got / 2; i++) { float v = SDL_fabsf(buf[i] / 32768.0f); if (v > t->level) t->level = v; }
    if (got > TALK_MAX_SOUND - t->nsound) got = TALK_MAX_SOUND - t->nsound;   /* half a minute is enough: the rest is dropped */
    memcpy(t->sound + t->nsound, buf, (size_t)got);
    t->nsound += got;
  }
  if (!t->helper) return;

  /* 2) to the helper: as much as the pipe takes now (it never waits) */
  if (t->sent < t->nout) {
    SDL_IOStream *to = SDL_GetProcessInput(t->helper);
    size_t n = SDL_WriteIO(to, t->out + t->sent, (size_t)(t->nout - t->sent));
    t->sent += (int)n;
    if (n == 0 && SDL_GetIOStatus(to) != SDL_IO_STATUS_NOT_READY) { helper_gone(t); return; }
  }

  /* 3) from it */
  char buf[1024];
  SDL_IOStream *from = SDL_GetProcessOutput(t->helper);
  size_t n;
  while ((n = SDL_ReadIO(from, buf, sizeof buf)) > 0) talk_receive(t, buf, (int)n);
  if (SDL_GetIOStatus(from) != SDL_IO_STATUS_NOT_READY) helper_gone(t);
}

/* ---------------------------------------------------------------- the picture */

#define SCALE 2                                   /* small text; a pair of blocks that fits is drawn at 3 */

/* Copy the line s starts with; returns the start of the next one, or NULL after the last. */
static const char *next_line(const char *s, char *line, int cap) {
  int n = (int)strcspn(s, "\n");
  snprintf(line, (size_t)cap, "%.*s", n, s);
  return s[n] && s[n + 1] ? s + n + 1 : NULL;
}

static int has_line(const char *text, const char *line) {
  char other[BLOCK_SRC_MAX];
  for (const char *s = text; s; ) { s = next_line(s, other, sizeof other); if (!strcmp(other, line)) return 1; }
  return 0;
}

/* One block in a column, the lines the other does not have in `ink`. A block too long for the column starts two lines before
   the first of those, so that what changed is what shows, and says if there is more below. */
static void column(Canvas *c, int x, int y, int w, int h, const char *text, const char *other, int ink, int scale) {
  char line[BLOCK_SRC_MAX];
  int row = GFX_CELL_H * scale, rows = h / row, skip = 0, i = 0;
  if (text_wrapped(NULL, 0, 0, w, text, scale, 0) > rows)
    for (const char *s = text; s; i++) { s = next_line(s, line, sizeof line); if (!has_line(other, line)) { skip = i > 2 ? i - 2 : 0; break; } }
  i = 0;
  for (const char *s = text; s; i++) {
    s = next_line(s, line, sizeof line);
    if (i < skip) continue;
    int need = line[0] ? text_wrapped(NULL, 0, 0, w, line, scale, 0) : 1;
    if (need > rows || (need == rows && s)) { gfx_text(c, x, y, "... MORE BELOW", SCALE, gfx_colour(COL_AMB)); return; }
    text_wrapped(c, x, y, w, line, scale, gfx_colour(has_line(other, line) ? COL_FG : ink));
    y += need * row; rows -= need;
  }
}

static void draw_blocks(const Talk *t, Canvas *c) {
  char s[TALK_TEXT + 32];
  int w = c->w, h = c->h, half = w / 2, top = 100, bottom = h - 50;
  gfx_fill(c, 0, 0, w, h, gfx_colour(COL_BG));
  gfx_clip(c, 0, 0, w, top - 10);
  int rows = text_wrapped(c, 16, 10, w - 32, t->summary, 3, gfx_colour(COL_CYN));
  if (t->heard[0]) { snprintf(s, sizeof s, "YOU SAID: %s", t->heard); text_wrapped(c, 16, 14 + rows * GFX_CELL_H * 3, w - 32, s, SCALE, gfx_colour(COL_DIM)); }
  gfx_unclip(c);
  gfx_line(c, half, top, half, bottom - 10, gfx_colour(COL_LINE));
  snprintf(s, sizeof s, "B%X NOW", t->blk);
  gfx_text(c, 16, top, s, SCALE, gfx_colour(COL_AMB));
  gfx_text(c, half + 16, top, "NEW", SCALE, gfx_colour(COL_AMB));
  int cw = half - 32, ch = bottom - top - 36, large = ch / (GFX_CELL_H * 3);
  int scale = text_wrapped(NULL, 0, 0, cw, t->base, 3, 0) <= large && text_wrapped(NULL, 0, 0, cw, t->fresh, 3, 0) <= large ? 3 : SCALE;
  column(c, 16, top + 26, cw, ch, t->base, t->fresh, COL_RED, scale);
  column(c, half + 16, top + 26, cw, ch, t->fresh, t->base, COL_GRN, scale);
}

void talk_draw(const Talk *t, uint32_t *pixels, int w, int h) {
  Canvas c = { pixels, w, h, 0, 0, w, h };
  char s[TALK_TEXT + 64];
  int y = h - 50, ink = COL_AMB;
  if (t->state == TALK_SHOW) draw_blocks(t, &c);
  if (t->listening) { snprintf(s, sizeof s, t->nsound < TALK_MAX_SOUND ? "LISTENING" : "THAT IS ALL I CAN TAKE: LET GO"); ink = COL_GRN; }
  else if (t->state == TALK_WAIT && t->heard[0]) snprintf(s, sizeof s, "WRITING B%X (%d S): %s", t->blk, (int)((t->now - t->since) / 1000), t->heard);
  else if (t->state == TALK_WAIT) snprintf(s, sizeof s, "HEARING WHAT YOU SAID");
  else if (t->state == TALK_SHOW) snprintf(s, sizeof s, "LEFT A/X: YES, PLAY IT      LEFT B/Y: TAP FOR NO, HOLD TO SAY MORE");
  else if (t->now < t->note_until) { snprintf(s, sizeof s, "%s", t->note); ink = COL_CYN; }
  else return;
  gfx_fill(&c, 0, y, w, h - y, gfx_colour(COL_PNL));
  gfx_line(&c, 0, y, w - 1, y, gfx_colour(COL_LINE));
  gfx_clip(&c, 0, y, w, h - y);
  text_wrapped(&c, 16, y + 8, w - 32, s, SCALE, gfx_colour(ink));
  if (t->listening) gfx_fill(&c, 400, y + 12, (int)((w - 440) * (t->level > 1 ? 1 : t->level)), 24, gfx_colour(COL_GRN));
}
