/* Changes to a patch, as text: the lines of a FEZ patch file (patchfile.h) that are to be different, and no others. This is
   what the model answers with when the player asks for something by voice (talk.h), and it can change the whole of FEZ:

     reg CUTOFF 7000              a register, by name. The value is a number or anything a block could say: C3, .5, 0x92
     pulser 0 on 1 rate 552       a pulser: on (0 or 1), and its rate in pulses a minute
     route LZX FOLD 9000          a route of the matrix: the source, the destination and the weight. A pair already wired changes its weight
     ca 30 5 3 4    lz 8000 15291 4    the automaton's and the Lorenz attractor's settings, as a patch file has them
     level 16384                  the master volume
     block 3                      the whole source of a block, each line after "> "
     > C3 PITCH !
     remove route LZX FOLD        take a route out
     remove block 3               empty a block
     remove reg CUTOFF            put a register back to its default

   "remove" is ours: a patch file has no such line, since it lists only what is there. What no line names stays as it is.

   FEZ's own reader (patchfile_read) loads a whole patch, and begins by resetting the machine: the echoes stop and every
   counter starts again. These are put in while it plays. All of the text is read and checked first, and one wrong line
   refuses it all, so that a patch is never left half changed. */
#ifndef FEZXR_CHANGES_H
#define FEZXR_CHANGES_H

#include "fez.h"

#define CHANGES_MAX 128                  /* lines, not counting the blocks' source */

enum { CHANGE_REG, CHANGE_PULSER, CHANGE_ROUTE, CHANGE_LEVEL, CHANGE_BLOCK };

typedef struct {
  int kind;                              /* CHANGE_REG ... */
  int which;                             /* the register's address, the pulser, the block, or the route's source (its row in SRC_TABLE) */
  int dst;                               /* a route's destination, an address */
  int remove;                            /* a "remove" line (a register's is already turned into its default) */
  int on, value;                         /* what it is to be: a pulser's switch and rate; a value; a weight */
  int had, was_on, was;                  /* what it was when the text was read. had: the route was there at all */
} Change;

typedef struct {
  int n;
  Change c[CHANGES_MAX];
  char src[NUM_BLOCKS][BLOCK_SRC_MAX];   /* the new source of each block with a CHANGE_BLOCK ("" if it is to be emptied) */
} Changes;

/* Read the text for this synth, changing nothing. Returns 1, or 0 with what is wrong, in a sentence, in err. */
int  changes_read(Changes *ch, FezSynth *s, const char *text, char *err, int cap);
/* Put them in. The caller holds the synth's lock, so they all happen between two ticks. */
void changes_apply(const Changes *ch, FezSynth *s);
/* The changes that would put back what these are about to change, as text. Call it before changes_apply. It cannot undo what
   only happens (GATE, CASTEP), nor what a new block writes once it runs. Returns 1, or 0 if cap is too small. */
int  changes_undo(const Changes *ch, FezSynth *s, char *out, int cap);
/* Does it change this block? */
int  changes_block(const Changes *ch, int block);
/* Change i in a few words for the player: "CUTOFF 12000 > 7000". */
void changes_words(const Changes *ch, int i, char *out, int cap);

#endif
