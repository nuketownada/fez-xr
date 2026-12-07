/* The speech recorder's logic (src/speech.c) against a real FEZ synth: the sets and their patches, the buttons, going back
   over a line, and what is in the files. No headset, microphone or sound: the test feeds both sounds itself, a frame at a
   time, so it knows where everything should be. `make test` runs it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "speech.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

#define PER_FRAME 480                /* sound in a pretend 10 ms frame */
static FezSynth s;
static Speech sp;
static SDL_AudioStream *mic;
static XrHand hands[2];
static double now;
static float fez_peak;

/* 10 ms: FEZ plays (as the audio callback does), the microphone hears a steady 0.25, the buttons are read, the disk written. */
static void frame(void) {
  static float lr[2 * PER_FRAME], heard[2 * PER_FRAME];
  now += 10;
  fez_render_stereo(&s, lr, PER_FRAME);
  for (int i = 0; i < 2 * PER_FRAME; i++) { heard[i] = 0.25f; if (SDL_fabsf(lr[i]) > fez_peak) fez_peak = SDL_fabsf(lr[i]); }
  speech_fez(&sp, lr, PER_FRAME);
  SDL_PutAudioStreamData(mic, heard, sizeof heard);
  speech_update(&sp, &s, hands, now);
  speech_write(&sp);
}
static void wait_ms(int ms) { for (int t = 0; t < ms; t += 10) frame(); }
static void press_a(void) { hands[HAND_RIGHT].primary = 1; frame(); frame(); hands[HAND_RIGHT].primary = 0; frame(); }
static void press_b(void) { hands[HAND_RIGHT].secondary = 1; frame(); frame(); hands[HAND_RIGHT].secondary = 0; frame(); }

/* A file's size in frames of 24 bit stereo, from the header (bytes 40..43) and from the file itself; -1 if they differ. */
static long wav_frames(const char *path) {
  unsigned char h[44];
  FILE *f = fopen(path, "rb");
  if (!f || fread(h, 1, 44, f) != 44) { if (f) fclose(f); return -1; }
  long said = h[40] | h[41] << 8 | h[42] << 16 | (long)h[43] << 24;
  fseek(f, 0, SEEK_END);
  long is = ftell(f) - 44;
  fclose(f);
  return said == is ? said / 6 : -1;
}

int main(void) {
  char dir[] = "/tmp/fez-speech-XXXXXX", lines[64], path[128], row[256];
  if (!mkdtemp(dir)) { printf("FAIL: no temporary directory\n"); return 1; }
  snprintf(lines, sizeof lines, "%s/lines.txt", dir);
  FILE *f = fopen(lines, "w");
  fputs("one|Say one.\ntwo|Say two, please.\n", f);
  fclose(f);
  SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, FEZ_SAMPLE_RATE };
  mic = SDL_CreateAudioStream(&spec, &spec);
  fez_init(&s, 1);

  /* 1) what it is given to do */
  SDL_SetLogPriorities(SDL_LOG_PRIORITY_CRITICAL);                  /* (the refusals are logged: not here) */
  CHECK(speech_init(&sp, "nonsense", lines, dir, mic) != 0, "a set there is none of: refused");
  CHECK(speech_init(&sp, "all", "/nowhere", dir, mic) != 0, "no file of lines: refused");
  CHECK(speech_init(&sp, "all", lines, dir, mic) == 0 && sp.nlines == 2, "two lines read");
  CHECK(!strcmp(sp.line[1].name, "two") && !strcmp(sp.line[1].words, "Say two, please."), "a line's name and words");
  speech_begin(&sp, &s);

  /* 2) the quiet set: silent; nothing kept until A; then ten seconds of room */
  wait_ms(1000);                                                    /* (what the patch before left in the filters dies away) */
  fez_peak = 0;
  wait_ms(1000);
  CHECK(fez_peak < 0.001f, "the quiet set is silent");
  CHECK(sp.state == SPEECH_SETUP && !sp.recording, "nothing is recorded before A");
  press_a();
  CHECK(sp.state == SPEECH_ROOM && sp.recording, "A: recording, the room first");
  press_a();
  CHECK(sp.state == SPEECH_ROOM, "A does nothing while the room is heard");
  wait_ms(SPEECH_ROOM_MS);
  CHECK(sp.state == SPEECH_READY && sp.at == 0, "then the first line");

  /* 3) reading: held A counts once; B drops a stumble; B between lines goes back */
  press_a();
  CHECK(sp.state == SPEECH_SPEAK, "A: speak");
  wait_ms(500);
  press_b();
  CHECK(sp.state == SPEECH_READY && sp.at == 0, "B while speaking: the same line again");
  press_a(); wait_ms(1000); press_a();
  CHECK(sp.state == SPEECH_READY && sp.at == 1, "A again: the next line");
  press_b();
  CHECK(sp.at == 0, "B between lines: back one");
  press_a(); wait_ms(2000); press_a();
  press_a(); wait_ms(1000); press_a();
  CHECK(sp.at == 2 && sp.recording, "every line read: still recording until A ends the set");
  press_a();
  CHECK(sp.set == 1 && sp.state == SPEECH_SETUP && !sp.recording, "A: the next set, its files not begun");

  /* 4) the files: the same length, as everything came in together; a row for each reading, the right length */
  snprintf(path, sizeof path, "%s/quiet/mic.wav", dir);
  long mic_n = wav_frames(path);
  snprintf(path, sizeof path, "%s/quiet/fez.wav", dir);
  long fez_n = wav_frames(path);
  CHECK(mic_n > 14 * FEZ_SAMPLE_RATE && labs(mic_n - fez_n) <= PER_FRAME, "both sounds, from the room to the end, the same length");
  snprintf(path, sizeof path, "%s/quiet/lines.tsv", dir);
  f = fopen(path, "r");
  char name[3][32], words[3][64]; long ms[3], me[3], fs[3], fe[3]; int n = 0;
  if (f && fgets(row, sizeof row, f))
    while (n < 3 && fgets(row, sizeof row, f) && sscanf(row, "%31s %ld %ld %ld %ld %63[^\n]", name[n], &ms[n], &me[n], &fs[n], &fe[n], words[n]) == 6) n++;
  if (f) fclose(f);
  CHECK(n == 3 && !strcmp(name[0], "one") && !strcmp(name[1], "one") && !strcmp(name[2], "two"), "three readings: one, one again, two");
  if (n == 3) {
    CHECK(!strcmp(words[2], "Say two, please."), "a row has the words");
    CHECK(labs(me[1] - ms[1] - 2 * FEZ_SAMPLE_RATE) < 5 * PER_FRAME, "a reading of two seconds is two seconds long");
    CHECK(labs(ms[1] - fs[1]) <= PER_FRAME && labs(me[1] - fe[1]) <= PER_FRAME, "and is at the same place in both files");
    CHECK(ms[0] > 10 * FEZ_SAMPLE_RATE && me[2] <= mic_n, "after the room, before the end");
  }

  /* 5) the loud sets play; leaving half way keeps what there is */
  fez_peak = 0; wait_ms(4000);
  CHECK(fez_peak > 0.05f, "the rhythm set plays");
  press_a(); wait_ms(SPEECH_ROOM_MS);
  press_a(); wait_ms(1000); press_a();
  speech_free(&sp);
  snprintf(path, sizeof path, "%s/rhythm/fez.wav", dir);
  CHECK(wav_frames(path) > 11 * FEZ_SAMPLE_RATE, "left half way: a good file of what there was");

  /* 6) one set alone, to the end */
  CHECK(speech_init(&sp, "drone", lines, dir, mic) == 0, "one set by name");
  speech_begin(&sp, &s);
  fez_peak = 0; wait_ms(4000);
  CHECK(fez_peak > 0.05f, "the drone set plays");
  press_a(); wait_ms(SPEECH_ROOM_MS);
  for (int i = 0; i < 2; i++) { press_a(); wait_ms(100); press_a(); }
  press_a();
  CHECK(sp.state == SPEECH_DONE && !sp.recording && !sp.failed, "the last set ended: done");
  speech_free(&sp);

  SDL_DestroyAudioStream(mic);
  SDL_RemovePath(lines);
  static const char *const sets[] = { "quiet", "rhythm", "drone" }, *const files[] = { "mic.wav", "fez.wav", "lines.tsv" };
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 3; j++) { snprintf(path, sizeof path, "%s/%s/%s", dir, sets[i], files[j]); SDL_RemovePath(path); }
    snprintf(path, sizeof path, "%s/%s", dir, sets[i]); SDL_RemovePath(path);
  }
  SDL_RemovePath(dir);
  if (fails) { printf("%d speech test(s) failed\n", fails); return 1; }
  printf("speech tests ok\n");
  return 0;
}
