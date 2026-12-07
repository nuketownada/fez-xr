/* Recording speech while FEZ plays: see speech.h. */
#include <string.h>
#include "speech.h"
#include "tables.h"
#include "gfx.h"
#include "palette.h"

#define FRAME_BYTES (2 * (int)sizeof(float))      /* a stereo frame in the streams */

/* The sets, in the order they are done. A patch is one of FEZ's own examples, by name; NULL is the blank patch, silent. */
static const struct { const char *name, *patch, *what; } SETS[] = {
  { "quiet",  NULL,         "NOTHING PLAYING" },
  { "rhythm", "Acid Line",  "ACID LINE, AS LOUD AS A PERFORMANCE" },
  { "drone",  "Grainkrell", "GRAINKRELL, AS LOUD AS A PERFORMANCE" },
};
#define NSETS ((int)(sizeof SETS / sizeof SETS[0]))

static const XrBuzz BUZZ_START = { 0.5f, 20 };    /* speak now */
static const XrBuzz BUZZ_STOP  = { 0.3f, 10 };    /* got it */

/* ---------------------------------------------------------------- starting */

static int read_lines(Speech *sp, const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) { SDL_Log("record: cannot read the lines in %s", path); return -1; }
  char row[256];
  while (sp->nlines < SPEECH_MAX_LINES && fgets(row, sizeof row, f)) {
    SpeechLine *l = &sp->line[sp->nlines];
    if (sscanf(row, "%31[^|]|%159[^\n]", l->name, l->words) == 2) sp->nlines++;
  }
  fclose(f);
  if (!sp->nlines) { SDL_Log("record: no lines (name|words) in %s", path); return -1; }
  return 0;
}

int speech_init(Speech *sp, const char *sets, const char *lines_path, const char *dir, SDL_AudioStream *mic) {
  memset(sp, 0, sizeof *sp);
  sp->mic = mic;
  sp->was_a = sp->was_b = 1;                                       /* (a button already down at the start is not a press) */
  snprintf(sp->dir, sizeof sp->dir, "%s", dir);
  sp->last_set = NSETS - 1;
  if (strcmp(sets, "all") != 0) {
    int i = 0;
    while (i < NSETS && strcmp(sets, SETS[i].name) != 0) i++;
    if (i == NSETS) { SDL_Log("record: no set called %s (all, quiet, rhythm or drone)", sets); return -1; }
    sp->set = sp->last_set = i;
  }
  if (read_lines(sp, lines_path) != 0) return -1;
  SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, FEZ_SAMPLE_RATE };
  sp->fez = SDL_CreateAudioStream(&spec, &spec);                   /* no device: only a queue two threads may share */
  if (!sp->fez) { SDL_Log("record: %s", SDL_GetError()); return -1; }
  return 0;
}

/* The set's patch, playing, with nothing recorded yet. */
static void set_up(Speech *sp, FezSynth *s) {
  sp->state = SPEECH_SETUP;
  sp->at = 0;
  sp->clipped = 0;
  fez_load_blank(s);
  const char *patch = SETS[sp->set].patch;
  for (int i = 0; patch && i < PATCH_COUNT; i++) if (!strcmp(PATCH_TABLE[i].name, patch)) fez_load_patch(s, i);
}

void speech_begin(Speech *sp, FezSynth *s) { set_up(sp, s); }

/* ---------------------------------------------------------------- the files */

static void close_files(Speech *sp) {
  if (sp->recording) speech_write(sp);                             /* what is still waiting */
  sp->recording = 0;
  if (sp->mic_wav.f && wavrec_stop(&sp->mic_wav) != 0) sp->failed = 1;
  if (sp->fez_wav.f && wavrec_stop(&sp->fez_wav) != 0) sp->failed = 1;
  if (sp->list && fclose(sp->list) != 0) sp->failed = 1;
  sp->list = NULL;
}

/* Open the set's files, empty both queues, and from now on keep everything. 0 on success. */
static int open_files(Speech *sp) {
  char dir[600], path[640];
  snprintf(dir, sizeof dir, "%s/%s", sp->dir, SETS[sp->set].name);
  SDL_CreateDirectory(dir);                                        /* (makes the directories above it too) */
  snprintf(path, sizeof path, "%s/mic.wav", dir);
  int bad = wavrec_start(&sp->mic_wav, path, FEZ_SAMPLE_RATE);
  snprintf(path, sizeof path, "%s/fez.wav", dir);
  bad |= wavrec_start(&sp->fez_wav, path, FEZ_SAMPLE_RATE);
  snprintf(path, sizeof path, "%s/lines.tsv", dir);
  sp->list = fopen(path, "w");
  if (bad || !sp->list) { SDL_Log("record: cannot write in %s", dir); close_files(sp); sp->failed = 1; return -1; }
  fprintf(sp->list, "name\tmic_start\tmic_end\tfez_start\tfez_end\twords\n");
  SDL_ClearAudioStream(sp->mic);
  SDL_ClearAudioStream(sp->fez);
  sp->recording = 1;
  return 0;
}

/* Where "now" is in a file: the frames already written, and those waiting to be. */
static long place(const WavRec *w, SDL_AudioStream *queue) {
  int waiting = SDL_GetAudioStreamAvailable(queue);
  return (long)w->frames + (waiting > 0 ? waiting / FRAME_BYTES : 0);
}

void speech_fez(Speech *sp, const float *lr, int frames) {
  if (sp->recording) SDL_PutAudioStreamData(sp->fez, lr, frames * FRAME_BYTES);
}

/* Empty one queue, into its file while recording. Returns the loudest sample. */
static float drain(Speech *sp, SDL_AudioStream *queue, WavRec *w) {
  float buf[2 * 1024], peak = 0;
  int got;
  while ((got = SDL_GetAudioStreamData(queue, buf, sizeof buf)) > 0) {
    for (int i = 0; i < got / (int)sizeof(float); i++) { float a = SDL_fabsf(buf[i]); if (a > peak) peak = a; }
    if (sp->recording && wavrec_write(w, buf, got / FRAME_BYTES) != 0) sp->failed = 1;
  }
  return peak;
}

void speech_write(Speech *sp) {
  float peak = drain(sp, sp->mic, &sp->mic_wav);                   /* (before a set too: the meter shows the microphone works) */
  if (sp->recording) drain(sp, sp->fez, &sp->fez_wav);
  sp->mic_peak = peak > sp->mic_peak * 0.95f ? peak : sp->mic_peak * 0.95f;
  if (peak >= 0.99f) sp->clipped = 1;
}

/* ---------------------------------------------------------------- the buttons */

void speech_update(Speech *sp, FezSynth *s, const XrHand hands[2], double now_ms) {
  const XrHand *r = &hands[HAND_RIGHT];
  int a = r->primary && !sp->was_a, b = r->secondary && !sp->was_b;
  sp->was_a = r->primary; sp->was_b = r->secondary;
  sp->now = now_ms;
  sp->buzz.amplitude = 0;
  switch (sp->state) {
    case SPEECH_SETUP:
      if (a && open_files(sp) == 0) { sp->state = SPEECH_ROOM; sp->room_until = now_ms + SPEECH_ROOM_MS; }
      break;
    case SPEECH_ROOM:
      if (now_ms >= sp->room_until) { sp->state = SPEECH_READY; sp->buzz = BUZZ_STOP; }
      break;
    case SPEECH_READY:
      if (b && sp->at > 0) sp->at--;
      else if (a && sp->at < sp->nlines) {
        sp->mic_from = place(&sp->mic_wav, sp->mic);
        sp->fez_from = place(&sp->fez_wav, sp->fez);
        sp->state = SPEECH_SPEAK;
        sp->buzz = BUZZ_START;
      } else if (a) {                                              /* every line is read: the next set, or the end */
        close_files(sp);
        if (sp->set < sp->last_set) { sp->set++; set_up(sp, s); }
        else { sp->state = SPEECH_DONE; fez_load_blank(s); }
      }
      break;
    case SPEECH_SPEAK:
      if (b) sp->state = SPEECH_READY;                             /* a stumble: no row, the same line again */
      else if (a) {
        const SpeechLine *l = &sp->line[sp->at++];
        fprintf(sp->list, "%s\t%ld\t%ld\t%ld\t%ld\t%s\n", l->name, sp->mic_from, place(&sp->mic_wav, sp->mic),
                sp->fez_from, place(&sp->fez_wav, sp->fez), l->words);
        if (fflush(sp->list) != 0) sp->failed = 1;
        sp->state = SPEECH_READY;
        sp->buzz = BUZZ_STOP;
      }
      break;
    default: break;
  }
}

void speech_free(Speech *sp) {
  close_files(sp);
  if (sp->fez) SDL_DestroyAudioStream(sp->fez);
  sp->fez = NULL;
}

/* ---------------------------------------------------------------- the panel */

/* Text in rows no wider than `width` pixels, broken at spaces. */
static void wrapped(Canvas *c, int x, int y, int width, const char *s, int scale, uint32_t colour) {
  int most = width / (GFX_CELL_W * scale);                         /* characters in a row */
  while (*s) {
    int n = (int)strlen(s);
    if (n > most) { n = most; while (n > 0 && s[n] != ' ') n--; if (n == 0) n = most; }
    char row[128];
    snprintf(row, sizeof row, "%.*s", n, s);
    gfx_text(c, x, y, row, scale, colour);
    y += GFX_CELL_H * scale;
    s += n;
    while (*s == ' ') s++;
  }
}

void speech_draw(const Speech *sp, uint32_t *pixels, int w, int h) {
  Canvas c = { pixels, w, h, 0, 0, w, h };
  char top[96], big[600] = "";
  const char *keys = "";
  int ink = COL_FG;
  gfx_fill(&c, 0, 0, w, h, gfx_colour(COL_BG));
  snprintf(top, sizeof top, "%s: %s", SETS[sp->set].name, SETS[sp->set].what);
  switch (sp->state) {
    case SPEECH_SETUP:
      snprintf(big, sizeof big, "%s", SETS[sp->set].patch ? "Set the speakers as loud as you would play. Then A, and say nothing for ten seconds."
                                                          : "Nothing plays in this set. Press A, and say nothing for ten seconds.");
      keys = "A  START THE SET";
      break;
    case SPEECH_ROOM:
      snprintf(big, sizeof big, "Say nothing: listening to the room. %d", (int)((sp->room_until - sp->now) / 1000) + 1);
      ink = COL_AMB;
      break;
    case SPEECH_READY:
      if (sp->at < sp->nlines) { snprintf(big, sizeof big, "%s", sp->line[sp->at].words); keys = "A  SPEAK     B  BACK A LINE"; }
      else { snprintf(big, sizeof big, "That was the last line."); keys = "A  END THE SET     B  BACK A LINE"; }
      break;
    case SPEECH_SPEAK:
      snprintf(big, sizeof big, "%s", sp->line[sp->at].words);
      keys = "SPEAK NOW     A  DONE     B  START AGAIN";
      ink = COL_GRN;
      break;
    default:
      snprintf(big, sizeof big, "All done, thank you. The recordings are in %s", sp->dir);
      keys = "CLOSE THE WINDOW TO LEAVE";
      break;
  }
  gfx_text(&c, 40, 30, top, 3, gfx_colour(COL_CYN));
  if (sp->state == SPEECH_READY || sp->state == SPEECH_SPEAK) {
    char count[32];
    snprintf(count, sizeof count, "%d OF %d", sp->at < sp->nlines ? sp->at + 1 : sp->nlines, sp->nlines);
    gfx_text(&c, 40, 75, count, 3, gfx_colour(COL_DIM));
  }
  wrapped(&c, 40, 130, w - 80, big, 6, gfx_colour(ink));
  gfx_text(&c, 40, h - 130, keys, 4, gfx_colour(COL_AMB));

  /* the microphone's level, and whether it is being kept (it is, between the lines too) */
  int y = h - 60, bar = w - 400;
  gfx_text(&c, 40, y, "MIC", 3, gfx_colour(COL_DIM));
  gfx_frame(&c, 100, y, bar, 24, gfx_colour(COL_LINE));
  gfx_fill(&c, 102, y + 2, (int)((bar - 4) * (sp->mic_peak > 1 ? 1 : sp->mic_peak)), 20, gfx_colour(sp->clipped ? COL_RED : COL_GRN));
  const char *note = sp->failed ? "CANNOT WRITE!" : sp->clipped ? "MIC TOO LOUD" : sp->recording ? "RECORDING" : "NOT RECORDING";
  gfx_text(&c, 100 + bar + 20, y, note, 3, gfx_colour(sp->failed || sp->clipped || sp->recording ? COL_RED : COL_DIM));
}
