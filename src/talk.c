/* FEZ by voice: see talk.h. */
#include <stdio.h>
#include <string.h>
#include "talk.h"
#include "palette.h"
#include "text.h"

#define PREROLL (TALK_BYTES_SEC / 4)              /* sound kept from before the button went down */
#define NOTE_MS 6000

static const XrBuzz BUZZ_LISTEN = { 0.5f, 20 };   /* speak now */
static const XrBuzz BUZZ_SHOW   = { 0.6f, 40 };   /* changes have come */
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

/* ---------------------------------------------------------------- the history */

/* Remember what became of a request, for the next ones: `what`, in a sentence or two, then the changes it is about (NULL:
   none) in a fenced block, as the model writes them. When TALK_HISTORY are remembered, the oldest is forgotten. */
static void remember(Talk *t, const char *what, const char *changes) {
  if (t->nhistory == TALK_HISTORY) {
    memmove(t->history[0], t->history[1], (TALK_HISTORY - 1) * sizeof t->history[0]);
    t->nhistory--;
  }
  char *e = t->history[t->nhistory++];
  int n = snprintf(e, TALK_ENTRY, "%s\n", what);
  if (!changes || !changes[0] || n >= TALK_ENTRY) return;
  int room = TALK_ENTRY - n - 32, len = (int)strlen(changes);       /* (32: the fences and "(and more)") */
  if (len <= room) snprintf(e + n, (size_t)(TALK_ENTRY - n), "```\n%s```\n", changes);
  else snprintf(e + n, (size_t)(TALK_ENTRY - n), "```\n%.*s\n(and more)\n```\n", room, changes);
}

/* What the player said and what was offered, as the history puts it: the start of an entry. */
static void request_words(const Talk *t, char *out, size_t cap, const char *then) {
  snprintf(out, cap, "They said \"%s\". You offered: %s %s", t->heard[0] ? t->heard : "(not heard)", t->summary, then);
}

/* ---------------------------------------------------------------- asking, and the answer */

/* Add bytes to the messages on their way to the helper. (`out` has room for a drop and a whole request, the most there is
   at once: ask() waits until the last request has gone.) */
static void put(Talk *t, const void *bytes, int n) {
  if (t->sent == t->nout) t->nout = t->sent = 0;                  /* all gone: start at the beginning again */
  memcpy(t->out + t->nout, bytes, (size_t)n);
  t->nout += n;
}

/* Tell the helper that the request being worked on is given up, so that it need not ask the model. Its answer, if one comes,
   is dropped here anyway (its number is old). */
static void drop(Talk *t) {
  char line[32];
  put(t, line, snprintf(line, sizeof line, "drop %d\n", t->id));
}

/* The whole patch as it plays now, as FEZ would save it. Returns its length (0 if it does not fit: then the block goes alone). */
static int patch_text(const Desk *d, char *out, size_t cap) {
  PatchInfo info = d->pat.info;
  snprintf(info.name, sizeof info.name, "%s", d->loaded_name);
  int n = patchfile_write(d->synth, &info, out, cap);
  return n < 0 ? 0 : n;
}

/* Send the sound, with the patch, the history, and the changes on show if it is about those ("... but slower"). */
static void ask(Talk *t, Desk *d) {
  static char patch[PATCH_TEXT_BUF], history[TALK_HISTORY * TALK_ENTRY];   /* (large: kept off the stack) */
  char line[96], s[TALK_TEXT * 2 + 200];
  /* 1) what is still on its way, or is not wanted any more */
  if (t->sent < t->nout) { say(t, "STILL SENDING THE LAST ONE"); t->buzz = BUZZ_WRONG; return; }
  int np = patch_text(d, patch, sizeof patch), nc = t->state == TALK_SHOW ? (int)strlen(t->fresh) : 0;
  if (!np) { say(t, "THIS PATCH IS TOO LONG TO SEND"); t->buzz = BUZZ_WRONG; return; }
  if (t->state == TALK_WAIT) drop(t);                              /* asked again before the answer came: that one is given up */
  if (t->state == TALK_SHOW && !t->back) {                         /* saying what to change in the changes on show */
    request_words(t, s, sizeof s, "They said what to change in it: the next request.");
    remember(t, s, NULL);
  }
  if (strcmp(t->patch, d->loaded_name) != 0) {                    /* another patch: what was done to the last one is no help, */
    t->nhistory = 0;                                               /* and cannot be taken back in this one */
    t->undo[0] = '\0';
  }
  snprintf(t->patch, sizeof t->patch, "%s", d->loaded_name);
  memcpy(t->base, d->ed.text, sizeof t->base);

  /* 2) the history, oldest first, a blank line between */
  int nh = 0;
  history[0] = '\0';
  for (int i = 0; i < t->nhistory; i++) nh += snprintf(history + nh, sizeof history - (size_t)nh, "%s%s", i ? "\n" : "", t->history[i]);

  /* 3) the message */
  put(t, line, snprintf(line, sizeof line, "ask %d %d %d %d %d %d\n", ++t->id, d->ed.blk, np, nc, nh, t->nsound));
  put(t, patch, np);
  put(t, t->fresh, nc);
  put(t, history, nh);
  put(t, t->sound, t->nsound);
  t->arrived = t->back = 0;
  t->heard[0] = t->note[0] = '\0';
  go(t, TALK_WAIT);
}

/* Put the changes in `fresh` on show. They are read here, for the synth as it is now, so that whatever the helper did, only
   changes that FEZ takes are ever on show. */
static void show(Talk *t, Desk *d) {
  char err[200], m[TALK_TEXT];
  t->arrived = 0;
  if (!changes_read(&t->ch, d->synth, t->fresh, err, sizeof err) || !t->ch.n) {
    go(t, TALK_IDLE);
    snprintf(m, sizeof m, "THE CHANGES DO NOT FIT: %s", err[0] ? err : "there are none");
    say(t, m);
    t->buzz = BUZZ_WRONG;
    return;
  }
  t->buzz = BUZZ_SHOW;
  go(t, TALK_SHOW);
}

/* One whole message from the helper: its kind and number, and the one or two texts after its line. */
static void message(Talk *t, const char *kind, int id, const char *a, int na, const char *b, int nb) {
  char first[TALK_TEXT];
  snprintf(first, sizeof first, "%.*s", na, a);
  if (!strcmp(kind, "error") && id == 0) { say(t, first); return; }   /* not about a request: the helper itself */
  if (id != t->id || t->state != TALK_WAIT) return;                   /* given up, or asked again since */
  if (!strcmp(kind, "heard")) snprintf(t->heard, sizeof t->heard, "%s", first);
  else if (!strcmp(kind, "error")) { go(t, TALK_IDLE); say(t, first); t->buzz = BUZZ_WRONG; }
  else if (!strcmp(kind, "changes")) {
    if (nb >= (int)sizeof t->fresh) { go(t, TALK_IDLE); say(t, "THE CHANGES ARE TOO LONG"); t->buzz = BUZZ_WRONG; return; }
    snprintf(t->fresh, sizeof t->fresh, "%.*s", nb, b);
    snprintf(t->summary, sizeof t->summary, "%s", first);
    t->arrived = 1;                                                   /* the rest is for talk_update, which has the synth */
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

/* Is every block these change still as `text` has it? */
static int blocks_as(const Changes *ch, const Desk *d, const char text[NUM_BLOCKS][BLOCK_SRC_MAX]) {
  for (int b = 0; b < NUM_BLOCKS; b++) if (changes_block(ch, b) && strcmp(d->ed.text[b], text[b]) != 0) return 0;
  return 1;
}

/* Yes: the changes go into the synth, and the new code into the editor too, as typing it and pressing Ctrl+Enter would. */
static void accept(Talk *t, Desk *d) {
  Editor *e = &d->ed;
  char err[200];
  if (!changes_read(&t->ch, d->synth, t->fresh, err, sizeof err)) { show(t, d); return; }   /* (a route went meanwhile, say: it tells why) */
  if (changes_block(&t->ch, e->blk)) {                             /* on the editor's screen: Ctrl+Z there can take the code back */
    EdSnap *s = &e->undo[e->nundo < ED_UNDO ? e->nundo++ : ED_UNDO - 1];
    memcpy(s->text, e->text[e->blk], BLOCK_SRC_MAX);
    s->cursor = e->cursor;
    e->cursor = 0; e->anchor = -1; e->top = 0; e->nredo = 0; e->typing = 0; e->cycle = 0;
  }
  if (!changes_undo(&t->ch, d->synth, t->undo, sizeof t->undo)) t->undo[0] = '\0';
  changes_apply(&t->ch, d->synth);
  char s[TALK_TEXT * 2 + 200];
  if (t->back) remember(t, "They took back what the request before this one did: the patch is as it was before it.", NULL);
  else {
    request_words(t, s, sizeof s, t->undo[0] ? "They said yes, so it is in the patch. These changes would take it back:" : "They said yes, so it is in the patch.");
    remember(t, s, t->undo);
  }
  t->done = t->ch;
  int first = -1;
  for (int b = NUM_BLOCKS - 1; b >= 0; b--) {
    if (!changes_block(&t->ch, b)) continue;
    memcpy(e->text[b], t->ch.src[b], BLOCK_SRC_MAX);
    first = b;
  }
  if (first >= 0 && !changes_block(&t->ch, e->blk)) while (e->blk != first) tab_editor_text(d, ']');   /* choose it, as the board does */
  say(t, t->undo[0] ? "DONE. TAP LEFT B/Y TO PUT IT BACK" : "DONE");
  t->buzz = BUZZ_YES;
  go(t, TALK_IDLE);
}

/* A tap with nothing on show: offer to put back what the last yes changed, if the code it put in is still there. */
static void offer_undo(Talk *t, Desk *d) {
  if (!t->undo[0] || strcmp(t->patch, d->loaded_name) != 0 || !blocks_as(&t->done, d, (const char (*)[BLOCK_SRC_MAX])t->done.src)) return;
  memcpy(t->base, d->ed.text, sizeof t->base);
  snprintf(t->fresh, sizeof t->fresh, "%s", t->undo);
  snprintf(t->summary, sizeof t->summary, "Puts it back as it was before.");
  t->heard[0] = '\0';
  t->back = 1;
  show(t, d);
}

void talk_update(Talk *t, Desk *d, const XrHand hands[2], double now_ms) {
  const XrHand *l = &hands[HAND_LEFT];
  int a = l->primary && !t->was_a, b = l->secondary && !t->was_b, b_up = !l->secondary && t->was_b;
  t->was_a = l->primary; t->was_b = l->secondary;
  if (!l->primary) t->a_taken = 0;
  t->now = now_ms;

  /* 1) an answer that has come goes on show, unless its block has changed since it was asked for (typed in, another patch loaded) */
  if (t->state == TALK_WAIT && t->arrived) show(t, d);
  if ((t->state != TALK_IDLE && strcmp(t->patch, d->loaded_name) != 0)
      || (t->state == TALK_SHOW && !blocks_as(&t->ch, d, (const char (*)[BLOCK_SRC_MAX])t->base))) {
    go(t, TALK_IDLE);
    t->listening = t->tail = 0;
    say(t, "THE PATCH CHANGED MEANWHILE: ASK AGAIN");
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
      else if (t->state == TALK_WAIT) {                            /* asked for by mistake: drop it */
        drop(t);
        go(t, TALK_IDLE);
        say(t, "DROPPED");
        t->buzz = BUZZ_YES;
      } else {                                                     /* no */
        char s[TALK_TEXT * 2 + 200];
        request_words(t, s, sizeof s, "They said no, so none of it went in. It was:");
        if (!t->back) remember(t, s, t->fresh);
        go(t, TALK_IDLE);
      }
    }
  }
  if (t->tail && now_ms >= t->tail_until) { t->listening = t->tail = 0; ask(t, d); }

  /* 3) the lower button: yes, to changes that have been on show long enough to be what you mean */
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

#define MOST_ROWS 1024

/* What is on show is a list of rows: the settings that change, then each changed block's code, with the lines that go in red and
   the new ones in green, where they are in the block. */
typedef struct { char text[BLOCK_SRC_MAX]; int ink; } Row;

static void add_row(Row *rows, int *n, const char *text, int len, int ink) {
  Row *r = &rows[*n < MOST_ROWS - 1 ? (*n)++ : MOST_ROWS - 1];
  snprintf(r->text, sizeof r->text, "%.*s", len, text);
  r->ink = ink;
}

/* Is this line (len characters) one of the lines of text? */
static int has_line(const char *text, const char *line, int len) {
  for (const char *s = text; *s; ) {
    int n = (int)strcspn(s, "\n");
    if (n == len && !strncmp(s, line, (size_t)n)) return 1;
    s += n + (s[n] == '\n');
  }
  return 0;
}

/* A block's code, old and new in one list. Both are walked together: a line they share is kept, one that is not further on in
   the new text goes, and the others are new. */
static void code_rows(Row *rows, int *n, const char *old, const char *new) {
  while (*old || *new) {
    int a = (int)strcspn(old, "\n"), b = (int)strcspn(new, "\n");
    if (*old && *new && a == b && !strncmp(old, new, (size_t)a)) {
      add_row(rows, n, new, b, COL_FG);
      old += a + (old[a] == '\n'); new += b + (new[b] == '\n');
    } else if (*old && (!*new || !has_line(new, old, a) || has_line(old, new, b))) {
      add_row(rows, n, old, a, COL_RED);
      old += a + (old[a] == '\n');
    } else {
      add_row(rows, n, new, b, COL_GRN);
      new += b + (new[b] == '\n');
    }
  }
}

static int make_rows(const Talk *t, Row *rows) {
  char s[96];
  int n = 0;
  for (int i = 0; i < t->ch.n; i++) {                              /* the settings */
    if (t->ch.c[i].kind == CHANGE_BLOCK) continue;
    changes_words(&t->ch, i, s, sizeof s);
    add_row(rows, &n, s, (int)strlen(s), t->ch.c[i].remove ? COL_RED : COL_CYN);
  }
  for (int b = 0; b < NUM_BLOCKS; b++) {                           /* the code */
    if (!changes_block(&t->ch, b)) continue;
    snprintf(s, sizeof s, "B%X%s", b, !t->ch.src[b][0] ? " IS EMPTIED" : !t->base[b][0] ? " IS NEW" : "");
    add_row(rows, &n, s, (int)strlen(s), COL_AMB);
    code_rows(rows, &n, t->base[b], t->ch.src[b]);
  }
  return n;
}

/* Leave out the code that stays, but for a line either side of what changes. */
static int only_changes(Row *rows, int n) {
  static unsigned char keep[MOST_ROWS];
  int k = 0;
  for (int i = 0; i < n; i++)
    keep[i] = rows[i].ink != COL_FG || (i > 0 && rows[i - 1].ink != COL_FG && rows[i - 1].ink != COL_AMB) || (i + 1 < n && rows[i + 1].ink != COL_FG && rows[i + 1].ink != COL_AMB);
  for (int i = 0; i < n; i++) if (keep[i]) rows[k++] = rows[i];
  return k;
}

/* The rows in two columns, from the top of the left one to the bottom of the right. Returns how many fitted; with c NULL nothing is drawn. */
static int columns(Canvas *c, int top, int bottom, int w, const Row *rows, int n, int scale) {
  int half = w / 2, x = 16, y = top, high = GFX_CELL_H * scale;
  for (int i = 0; i < n; i++) {
    int need = rows[i].text[0] ? text_wrapped(NULL, 0, 0, half - 32, rows[i].text, scale, 0) * high : high;
    if (y + need > bottom) {
      if (x > half || top + need > bottom) return i;
      x += half; y = top;
    }
    if (c) text_wrapped(c, x, y, half - 32, rows[i].text, scale, gfx_colour(rows[i].ink));
    y += need;
  }
  return n;
}

static void draw_changes(const Talk *t, Canvas *c) {
  static Row rows[MOST_ROWS];
  char s[TALK_TEXT + 32];
  int w = c->w, h = c->h, top = 100, bottom = h - 54, scale = 3;
  gfx_fill(c, 0, 0, w, h, gfx_colour(COL_BG));
  gfx_clip(c, 0, 0, w, top - 10);
  int lines = text_wrapped(NULL, 0, 0, w - 32, t->summary, 3, 0), size = lines > 2 ? 2 : 3;
  lines = text_wrapped(c, 16, 10, w - 32, t->summary, size, gfx_colour(COL_CYN));
  if (t->heard[0]) { snprintf(s, sizeof s, "YOU SAID: %s", t->heard); text_wrapped(c, 16, 14 + lines * GFX_CELL_H * size, w - 32, s, 2, gfx_colour(COL_DIM)); }
  gfx_unclip(c);
  gfx_line(c, w / 2, top, w / 2, bottom, gfx_colour(COL_LINE));

  /* large; or smaller; or smaller without the code that stays; or as much of that as there is room for */
  int n = make_rows(t, rows);
  if (columns(NULL, top, bottom, w, rows, n, scale) < n) scale = 2;
  if (columns(NULL, top, bottom, w, rows, n, scale) < n) n = only_changes(rows, n);
  if (columns(c, top, bottom, w, rows, n, scale) < n) {
    gfx_fill(c, w - 190, bottom - 18, 190, 18, gfx_colour(COL_BG));
    gfx_text(c, w - 180, bottom - 16, "... AND MORE", 2, gfx_colour(COL_AMB));
  }
}

void talk_draw(const Talk *t, uint32_t *pixels, int w, int h) {
  Canvas c = { pixels, w, h, 0, 0, w, h };
  char s[TALK_TEXT + 64];
  int y = h - 50, ink = COL_AMB;
  if (t->state == TALK_SHOW) draw_changes(t, &c);
  if (t->listening) { snprintf(s, sizeof s, t->nsound < TALK_MAX_SOUND ? "LISTENING" : "THAT IS ALL I CAN TAKE: LET GO"); ink = COL_GRN; }
  else if (t->state == TALK_WAIT && t->heard[0]) snprintf(s, sizeof s, "WORKING ON IT (%d S), TAP LEFT B/Y TO DROP IT: %s", (int)((t->now - t->since) / 1000), t->heard);
  else if (t->state == TALK_WAIT) snprintf(s, sizeof s, "HEARING WHAT YOU SAID (TAP LEFT B/Y TO DROP IT)");
  else if (t->state == TALK_SHOW) snprintf(s, sizeof s, "LEFT A/X: YES, DO IT      LEFT B/Y: TAP FOR NO, HOLD TO SAY MORE");
  else if (t->now < t->note_until) { snprintf(s, sizeof s, "%s", t->note); ink = COL_CYN; }
  else return;
  gfx_fill(&c, 0, y, w, h - y, gfx_colour(COL_PNL));
  gfx_line(&c, 0, y, w - 1, y, gfx_colour(COL_LINE));
  gfx_clip(&c, 0, y, w, h - y);
  text_wrapped(&c, 16, y + 8, w - 32, s, 2, gfx_colour(ink));
  if (t->listening) gfx_fill(&c, 400, y + 12, (int)((w - 440) * (t->level > 1 ? 1 : t->level)), 24, gfx_colour(COL_GRN));
}
