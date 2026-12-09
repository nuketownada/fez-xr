/* FEZ by voice (fez-xr --talk): hold a button, say what you want to hear, see what would change in the patch, and say yes or
   no. Nothing changes until you say yes.

   Anything a patch holds can change, all at once: registers, routes, pulsers, and the code in any of the blocks (changes.h).
   It is all on the left hand, so the right goes on playing:
     upper button (B, Touch's Y), held    listen, until it is let go; with changes on show, say what to change in them
     upper button, a tap                  no: drop the changes, or drop the request while it is still being worked on (for one
                                          asked by mistake). With nothing on show or coming: offer to put back what the last yes
                                          changed
     lower button (A, Touch's X)          yes: the changes on show go in, while it plays
   The upper button no longer fires pulser 3, and the lower one fires pulser 2 except when it says yes. Changes that have
   only just come up do not take the lower button for TALK_GUARD_MS, so a pulser you were about to fire is not a yes to
   something you have not read.

   What became of the last few requests goes with each one (the history): what was said, what it did, and whether the player
   said yes or no, with the changes a no turned away and the lines that would take a yes back. So "no, from the notes it had"
   can be understood: the patch alone shows only what is, not what was before or what was offered. Loading another patch
   starts the history again.

   The block chosen on the block board (board.h) goes with the request, for "this" and "it". After a yes that changed other
   blocks and not that one, the first of them is chosen, so that the board shows what came.

   Hearing the words and writing the changes are done by another program, the helper (blocks/helper.py), so that this one
   needs no speech recognition, network or key. The two talk over pipes. Each message is a line with numbers in it, then
   as many bytes as the line says:
     to the helper     ask ID BLOCK P C H M BLOCK is the chosen one. Then P bytes of the whole patch, as FEZ saves one
                                            (patchfile.h), C of the changes on show, if it is about those, H of the history,
                                            and M of sound (16 kHz, one channel, 16 bit)
                       drop ID              the player has given that one up: the helper need not finish it
     from the helper   heard ID N           then the words
                       changes ID N M       then what they do, in a sentence (N), and the changes (M), as text
                       error ID N           then what went wrong, for the player to read (ID 0: not about one request)
   The patch goes with every request so that the player need not explain it: which registers the blocks use and what for,
   what is routed where, how fast the pulsers go and what each register is now.
   ID counts up with each request, so an answer to one that was given up is known and dropped.

   The microphone is open all the while, so that the first word is not lost while it starts, but only the last quarter
   second is kept, unless the button is held. */
#ifndef FEZXR_TALK_H
#define FEZXR_TALK_H

#include <SDL3/SDL.h>
#include <stdint.h>
#include "desk.h"
#include "userpatch.h"                 /* PATCH_TEXT_BUF: room for a whole patch */
#include "xr.h"
#include "changes.h"

#define TALK_RATE      16000            /* the sound the helper takes: Whisper's rate */
#define TALK_BYTES_SEC (TALK_RATE * 2)  /* 16 bit, one channel */
#define TALK_MAX_SOUND (30 * TALK_BYTES_SEC)
#define TALK_TAP_MS    300              /* let go sooner than this, it was a tap */
#define TALK_TAIL_MS   200              /* go on listening this long after the button is let go: the end of the last word */
#define TALK_GUARD_MS  500
#define TALK_TEXT      600              /* the longest sentence kept */
#define TALK_HISTORY   6                /* requests remembered in the history ... */
#define TALK_ENTRY     4096             /* ... and the most of each (a long block of code in one is cut short) */

enum { TALK_IDLE, TALK_WAIT, TALK_SHOW };   /* nothing going on; the helper is at work; changes are on show */

typedef struct {
  int state;                            /* TALK_IDLE ... */
  int listening;                        /* the button is held (or was, until a moment ago) */
  int tail;                             /* ... it has been let go: listen until `tail_until`, then ask */
  double down_at, tail_until;
  double since;                         /* when the state began */
  double now;                           /* the time at the last update, for drawing */
  char patch[PATCH_NAME_MAX];           /* the name of the patch asked about ... */
  char base[NUM_BLOCKS][BLOCK_SRC_MAX]; /* ... and its blocks as they were: if one that would change is something else now, the answer no longer fits */
  char fresh[PATCH_TEXT_BUF];           /* the changes on show, as text ... */
  Changes ch;                           /* ... and read */
  int arrived;                          /* `fresh` has only just come, and is not read yet: that needs the synth (talk_update) */
  char heard[TALK_TEXT], summary[TALK_TEXT];
  char note[TALK_TEXT]; double note_until;   /* something to tell the player for a few seconds */
  char undo[PATCH_TEXT_BUF];            /* the changes that take back the last yes ("": there are none) ... */
  Changes done;                         /* ... and that yes: it can be taken back only while the blocks are as it left them */
  char history[TALK_HISTORY][TALK_ENTRY]; int nhistory;   /* what became of the last requests, oldest first */
  int back;                             /* the changes on show are those, offered by a tap */
  int was_a, was_b;
  int a_taken;                          /* the lower button said yes and is still down: it is not a pulser's press */
  SDL_AudioStream *mic;                 /* 16 kHz, one channel, 16 bit: the device fills it */
  unsigned char sound[TALK_MAX_SOUND]; int nsound;
  float level;                          /* the microphone's level while listening, for the meter */
  SDL_Process *helper;                  /* NULL in the tests, which read `out` and call talk_receive themselves */
  int id;                               /* the last request's number */
  unsigned char out[128 + 2 * PATCH_TEXT_BUF + TALK_HISTORY * TALK_ENTRY + TALK_MAX_SOUND]; int nout, sent;   /* messages on their way to the helper */
  char in[PATCH_TEXT_BUF + 1024]; int nin;               /* what has come from it and is not a whole message yet */
  XrBuzz buzz;                          /* this frame's pulse for the left hand */
} Talk;

/* `mic` gives TALK_RATE, one channel, 16 bit, and stays the caller's. `helper` is the program to run (NULL: none, for the
   tests). 0 on success; otherwise -1, and the reason is logged. */
int  talk_init(Talk *t, const char *helper, SDL_AudioStream *mic);
/* Each frame, with the synth locked: the left hand's buttons. */
void talk_update(Talk *t, Desk *d, const XrHand hands[2], double now_ms);
/* The lower button belongs to this, not to its pulser. (The upper one always does.) */
int  talk_uses_a(const Talk *t);
/* Each frame, without the lock: the microphone and the pipes. */
void talk_io(Talk *t);
/* Bytes from the helper. */
void talk_receive(Talk *t, const char *bytes, int n);
/* Draw over a w x h picture, the block board's code: a strip along the bottom, and the changes on show above it. Nothing when nothing is going on. */
void talk_draw(const Talk *t, uint32_t *pixels, int w, int h);
void talk_free(Talk *t);

#endif
