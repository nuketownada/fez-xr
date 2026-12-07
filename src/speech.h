/* Recording speech in the headset while FEZ plays (fez-xr --record): the material for testing speech recognition on a
   loud stage (blocks/README.md). FEZ plays a patch through the speakers, the player reads lines off the panel, and two
   sounds are kept: what the microphone heard, and exactly what FEZ played. With the second, an echo canceller can take
   FEZ out of the first.

   It goes through sets, each with its own patch: quiet (nothing playing), rhythm, and drone. In each set:
     1) SETUP   the patch plays, nothing is recorded: time to set the speakers. The right A button starts the set.
     2) ROOM    recording starts. Ten seconds with nobody talking, for a canceller to learn how FEZ sounds in this room.
     3) READY   a line to read. A: start speaking. B: back a line, to do it again.
     4) SPEAK   A: done, on to the next line. B: a stumble, start this line again.
     5) after the last line, A ends the set.

   The recording runs from 2) to 5) without a break, between the lines too, since a canceller goes on learning while
   nobody talks. So each set is two long files and a list of where the lines are:
     mic.wav, fez.wav   both stereo, 48 kHz, 24 bit, started together
     lines.tsv          a row for each reading: the line's name, where it starts and ends in mic.wav and in fez.wav (in
                        frames), and its words. A line done again has two rows, and the last one counts.
   The two sounds come from two devices with their own clocks, which may drift apart a little over a set; that is why a row
   says where it is in each file.

   Three places call this: the audio callback gives it what FEZ plays (speech_fez), the frame loop runs the buttons with
   the synth locked (speech_update), and then writes to the disk without the lock (speech_write), as a disk can stall. */
#ifndef FEZXR_SPEECH_H
#define FEZXR_SPEECH_H

#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include "fez.h"
#include "wavrec.h"
#include "xr.h"

#define SPEECH_MAX_LINES 64
#define SPEECH_ROOM_MS   10000    /* how long nobody talks at the start of a set */

enum { SPEECH_SETUP, SPEECH_ROOM, SPEECH_READY, SPEECH_SPEAK, SPEECH_DONE };

typedef struct { char name[32]; char words[160]; } SpeechLine;

typedef struct {
  int state;                      /* SPEECH_SETUP ... */
  int set, last_set;              /* the set under way (a row of SETS in speech.c), and the last one to do */
  SpeechLine line[SPEECH_MAX_LINES]; int nlines;
  int at;                         /* the line to read; nlines: all read, A ends the set */
  char dir[512];                  /* where the sets go, a directory each */
  SDL_AudioStream *mic;           /* what the microphone hears, stereo floats at FEZ's rate: the device fills it */
  SDL_AudioStream *fez;           /* what FEZ played, waiting to be written: the audio callback fills it */
  int recording;                  /* the files are open, and speech_fez keeps what it is given */
  WavRec mic_wav, fez_wav;
  FILE *list;                     /* lines.tsv */
  long mic_from, fez_from;        /* where the line being read starts in each file, frames */
  double room_until;              /* when the ten seconds are over */
  double now;                     /* the time at the last update, for drawing */
  int was_a, was_b;               /* the buttons at the last look: only a fresh press counts */
  float mic_peak;                 /* the microphone's level, falling slowly, for the meter */
  int clipped;                    /* the microphone has been too loud for its range in this set */
  int failed;                     /* a file could not be written: the panel says so */
  XrBuzz buzz;                    /* this frame's pulse for the right hand */
} Speech;

/* Get ready: read the lines (name|words, one to a row) and find the sets ("all", or one by name). `mic` is an open stream
   giving stereo floats at FEZ_SAMPLE_RATE, which stays the caller's. 0 on success; otherwise -1, and the reason is logged. */
int  speech_init(Speech *sp, const char *sets, const char *lines_path, const char *dir, SDL_AudioStream *mic);
/* With the synth locked: load the first set's patch. */
void speech_begin(Speech *sp, FezSynth *s);
/* In the audio callback, with the synth locked: `frames` of what is about to be played. */
void speech_fez(Speech *sp, const float *lr, int frames);
/* Each frame, with the synth locked: the right hand's A and B buttons. */
void speech_update(Speech *sp, FezSynth *s, const XrHand hands[2], double now_ms);
/* Each frame, without the lock: write what has come in to the disk. */
void speech_write(Speech *sp);
/* Fill a w x h picture (the panel's) with what to do now. */
void speech_draw(const Speech *sp, uint32_t *pixels, int w, int h);
/* Close the files (a set left half way keeps what it has). After the sound has stopped, or with the synth locked. */
void speech_free(Speech *sp);

#endif
