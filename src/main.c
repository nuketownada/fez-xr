/* FEZ in VR: the desktop FEZ on a panel floating to your right, its devices as things in the room, the controllers as the handheld's sticks and buttons,
   and a theremin to play with your hands.

   It is the same program as the desktop app as far as the synth and its screens go: core/ for the sound, desk/ for the
   screens, drawn into a picture that becomes the panel. A small window on the computer shows the same picture and takes
   the keyboard, so authoring (the editor, CTRL, the matrix) works as it does on the desktop while you wear the headset.

   Threads: the audio callback renders the synth; everything else runs here. Anything that changes the synth holds
   `lock`, as the desktop app holds SDL's audio lock; drawing only reads, without it (see the desktop's main.c).

   Usage:  fez-xr [patch.fez] [--seconds S] [--shot FILE.ppm]
     --seconds S     quit after S seconds of frames (for tests)
     --shot FILE     after the first second (or after --seconds), save the left eye's view as a PPM picture, then quit
     --look X,Y,Z    ... with the eye turned to look at that point of the room (metres; the Lorenz cube is at -1,0.15,-0.7,
                     the patch rack at 0,-0.62,-0.65, FEZ's screens at 1.4,-0.1,0.24)
     --sky FILE.png  a 360 degree picture round the room (equirectangular: twice as wide as high, its middle straight ahead);
                     `none` for the dark
     --sky-light L   ... how bright, 0 to 1 (default 0.3: FEZ's colours are made for black)
     --talk HELPER   change the patch by voice (talk.h); HELPER is the program that hears and writes (blocks/helper.py)
     --record SET    record speech while FEZ plays, instead of showing FEZ's screens (speech.h): all, quiet, rhythm or drone
     --lines FILE    ... the lines to read (default blocks/speech.txt)
     --mic NAME      for --talk and --record: the microphone whose name has NAME in it (default: the computer's default input)
   FEZXR_FAKE_HANDS=1 holds two pretend controllers in place (the right one near the antenna, its trigger down, the
   left one over the loop), for testing the theremin with no controllers. With --record they press A once
   a second; with --talk the left one holds its talk button from 2 s to 8 s, and says yes at 30 s. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "desk.h"
#include "wordpick.h"
#include "xr.h"
#include "scene.h"
#include "theremin.h"
#include "lorenz.h"
#include "cellular.h"
#include "scope_arc.h"
#include "rack.h"
#include "board.h"
#include "speech.h"
#include "talk.h"

#define PANEL_W 1024              /* the FEZ picture: the desktop's home size, the Raspberry Pi LCD's */
#define PANEL_H 600
#define AUDIO_CHUNK 256           /* frames rendered per lock in the audio callback */

static FezSynth synth;
static Speech speech;
static int recording_speech;       /* --record */
static Talk talk;
static int talking;                /* --talk */
static Desk desk;
static WordPick pick;               /* the F3 palette of words in the editor, as on FEZ's desktop */
static SDL_Mutex *lock;
static uint32_t pixels[PANEL_W * PANEL_H];
static uint32_t board_pixels[BOARD_W * BOARD_H];   /* (a panel's size too: scene.h sends both alike) */
static float scope_ring[2 * SCOPE_RING];
static volatile unsigned scope_head;
static volatile float out_peak;

/* ---------------------------------------------------------------- sound */

/* SDL asks for more sound: render it in chunks, each with the synth locked, and keep a copy for the scope. A mute
   (Shift+Esc) fades over about 20 ms rather than cutting, as the desktop's does. */
static void SDLCALL audio_cb(void *ud, SDL_AudioStream *stream, int additional, int total) {
  (void)ud; (void)total;
  static float buf[2 * AUDIO_CHUNK];
  static float gain = 1;
  int frames = additional / (int)(2 * sizeof(float));
  float peak = 0;
  while (frames > 0) {
    int n = frames < AUDIO_CHUNK ? frames : AUDIO_CHUNK;
    SDL_LockMutex(lock);
    fez_render_stereo(&synth, buf, n);
    float target = desk.muted ? 0.0f : 1.0f;
    for (int i = 0; i < n; i++) {
      gain += (target - gain) * 0.0010f;                       /* about 20 ms to settle at 48 kHz */
      buf[2 * i] *= gain; buf[2 * i + 1] *= gain;
      unsigned slot = (scope_head + (unsigned)i) & (SCOPE_RING - 1);
      scope_ring[2 * slot] = buf[2 * i]; scope_ring[2 * slot + 1] = buf[2 * i + 1];
      float a = buf[2 * i] < 0 ? -buf[2 * i] : buf[2 * i];
      if (a > peak) peak = a;
    }
    scope_head += (unsigned)n;
    if (recording_speech) speech_fez(&speech, buf, n);
    SDL_UnlockMutex(lock);
    SDL_PutAudioStreamData(stream, buf, n * 2 * (int)sizeof(float));
    frames -= n;
  }
  out_peak = peak;
}

/* Open the microphone for --record and --talk, giving sound as `spec` says: the first whose name has `name` in it, or the default one. It starts at once. */
static SDL_AudioStream *open_mic(const char *name, SDL_AudioSpec spec) {
  SDL_AudioDeviceID id = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
  if (name) {
    int n = 0;
    SDL_AudioDeviceID *all = SDL_GetAudioRecordingDevices(&n);
    for (int i = 0; i < n; i++) {
      const char *called = SDL_GetAudioDeviceName(all[i]);
      SDL_Log("microphone: %s", called ? called : "(no name)");
      if (id == SDL_AUDIO_DEVICE_DEFAULT_RECORDING && called && SDL_strcasestr(called, name)) id = all[i];
    }
    SDL_free(all);
    if (id == SDL_AUDIO_DEVICE_DEFAULT_RECORDING) { SDL_Log("no microphone has \"%s\" in its name", name); return NULL; }
  }
  SDL_AudioSpec device;
  SDL_AudioStream *mic = SDL_OpenAudioDeviceStream(id, &spec, NULL, NULL);   /* no callback: speech_write or talk_io takes what has come */
  if (!mic) { SDL_Log("no microphone: %s", SDL_GetError()); return NULL; }
  const char *called = SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(mic));
  if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(mic), &device, NULL))
    SDL_Log("microphone: using %s, %d channel(s) at %d Hz", called ? called : "the default microphone", device.channels, device.freq);
  SDL_ResumeAudioStreamDevice(mic);
  return mic;
}

/* ---------------------------------------------------------------- the keyboard (the mirror window), as the desktop's main.c */

static int note_key_char(SDL_Scancode sc) {                    /* the piano plays by where a key is, not what it types */
  if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return 'a' + (int)(sc - SDL_SCANCODE_A);
  if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return '1' + (int)(sc - SDL_SCANCODE_1);
  return 0;
}

static int translate_key(SDL_Keycode k) {
  switch (k) {
    case SDLK_UP: return KEY_UP;         case SDLK_DOWN: return KEY_DOWN;
    case SDLK_LEFT: return KEY_LEFT;     case SDLK_RIGHT: return KEY_RIGHT;
    case SDLK_RETURN: case SDLK_KP_ENTER: return KEY_ENTER;
    case SDLK_ESCAPE: return KEY_ESC;    case SDLK_BACKSPACE: return KEY_BACKSPACE;
    case SDLK_TAB: return KEY_TAB;       case SDLK_DELETE: return KEY_DELETE;
    case SDLK_F1: return KEY_F1;         case SDLK_F2: return KEY_F2;
    case SDLK_F3: return KEY_F3;         case SDLK_F4: return KEY_F4;
    case SDLK_F5: return KEY_F5;         case SDLK_F6: return KEY_F6;
    case SDLK_F7: return KEY_F7;         case SDLK_F8: return KEY_F8;
    case SDLK_F9: return KEY_F9;
    default: return k > 32 && k < 127 ? (int)k : KEY_NONE;
  }
}

static int translate_mods(SDL_Keymod m) {
  return ((m & SDL_KMOD_SHIFT) ? MOD_SHIFT : 0) | ((m & SDL_KMOD_CTRL) ? MOD_CTRL : 0) | ((m & SDL_KMOD_ALT) ? MOD_ALT : 0);
}

/* FEZ's Patches tab lets go of the synth around each disk call, so that a slow disk never stops the sound. It does so only from
   inside the keys' handlers (below, and the text in main), which hold `lock`. */
static void synth_unlock(void) { SDL_UnlockMutex(lock); }
static void synth_lock(void) { SDL_LockMutex(lock); }

static void key_event(const SDL_KeyboardEvent *e) {
  int mods = translate_mods(e->mod), key = translate_key(e->key), nk = note_key_char(e->scancode);
  SDL_LockMutex(lock);
  if (!e->down) { if (nk) desk_note_key(&desk, nk, 0); }
  else if (nk && !(mods & (MOD_CTRL | MOD_ALT)) && desk_note_key(&desk, nk, 1)) { /* a note: nothing more */ }
  else if (e->repeat && (mods & MOD_CTRL) && (key == '7' || key == '8' || key == '9' || key == '0')) { /* a held pulser key fires once */ }
  else if (e->repeat && key == KEY_ESC && (mods & MOD_SHIFT)) { /* a held mute must not flicker */ }
  else if (key != KEY_NONE && (key >= 256 || (mods & (MOD_CTRL | MOD_ALT)))) {   /* plain letters come as text instead */
    if (!wordpick_desk_key(&pick, key, mods)) desk_key(&desk, key, mods);
  }
  SDL_UnlockMutex(lock);
}

/* ---------------------------------------------------------------- the controllers */

/* Each frame, with the synth locked: the thumbsticks are pots MP0..MP3 (as the handheld's sticks are), the face buttons
   fire the pulsers (right A B, then left A B: P0 to P3, as the STICKS tab's A B X Y), and the hands play the theremin.
   `hand` is the controllers as the theremin should hear them (see the frame loop: a trigger the rack is using is left out). */
static void controllers(const XrHand hand[2], Theremin *th, double now_ms) {
  static int last_axis[4] = { 1, 1, 1, 1 };                     /* (not 0, so the first frame always sets the pots) */
  static int was[2][2];
  const XrHand *l = &hand[HAND_LEFT], *r = &hand[HAND_RIGHT];
  /* desk_gamepad_axis takes SDL's numbers: axes 0..3 are left X, left Y, right X, right Y, and Y is negative upwards */
  int axis[4] = { (int)(l->stick_x * 32767), (int)(-l->stick_y * 32767), (int)(r->stick_x * 32767), (int)(-r->stick_y * 32767) };
  for (int a = 0; a < 4; a++)
    if (axis[a] != last_axis[a]) { desk_gamepad_axis(&desk, a, axis[a]); last_axis[a] = axis[a]; }   /* only on a change: a pot moved some other way keeps its place */
  const XrHand *hands[2] = { r, l };
  for (int h = 0; h < 2; h++) {
    if (hands[h]->primary && !was[h][0]) fez_pulse(&synth, 2 * h);
    if (hands[h]->secondary && !was[h][1]) fez_pulse(&synth, 2 * h + 1);
    was[h][0] = hands[h]->primary; was[h][1] = hands[h]->secondary;
  }
  theremin_update(th, &synth, l, r, now_ms);
}

/* FEZXR_FAKE_HANDS: two controllers held still, for a test with no hands: the right one 10 cm from the antenna with its
   trigger down, the left one 20 cm over the loop with its trigger half way. */
static void fake_hands(Xr *xr, const Theremin *th) {
  XrHand *l = &xr->hand[HAND_LEFT], *r = &xr->hand[HAND_RIGHT];
  memset(l, 0, sizeof *l); memset(r, 0, sizeof *r);
  r->valid = l->valid = 1;
  r->rot.w = l->rot.w = 1;
  r->pos = v3(th->antenna.x - 0.10f, -0.30f, th->antenna.z);
  r->trigger = 1;
  l->pos = v3(th->loop.x, th->loop.y + 0.20f, th->loop.z);
  l->trigger = 0.5f;
}

/* The large pictures: the block board ahead, and FEZ's own screens to your right, past the drum, turned to face you (Josh,
   6 Dec 2026: the things in the room are slowly taking their place). While recording speech, the lines to read are ahead. */
static void place_panels(Scene *sc, const Board *board) {
  const float half = 0.70f, half_h = half * PANEL_H / PANEL_W, tilt = 0.15f;
  if (recording_speech) {
    scene_panel(sc, 0, pixels, v3(0, -0.10f, -1.0f), v3(half, 0, 0), v3(0, cosf(tilt) * half_h, -sinf(tilt) * half_h));
    return;
  }
  const float turn = 100 * (float)FEZ_PI / 180, away = 1.4f;       /* round to the right from straight ahead (90 would put its near edge behind the drum) */
  V3 ahead = v3(sinf(turn), 0, -cosf(turn)), right = v3(cosf(turn), 0, sinf(turn));
  V3 up = v3_add(v3(0, cosf(tilt) * half_h, 0), v3_scale(ahead, sinf(tilt) * half_h));   /* the top edge leans away */
  scene_panel(sc, 0, pixels, v3_add(v3_scale(ahead, away), v3(0, -0.10f, 0)), v3_scale(right, half), up);
  board_draw(board, sc, 1, board_pixels);
}

/* ---------------------------------------------------------------- a picture of the left eye, for tests (--shot) */

static int save_shot(Xr *xr, Scene *sc, const char *path, const V3 *look) {
  XrEye *e = &xr->eye[0];
  XrVector3f at = e->xv.pose.position;
  Mat4 view = look ? mat_look(v3(at.x, at.y, at.z), *look) : e->view;   /* --look: from the same eye, turned to the point */
  SDL_GPUTextureCreateInfo ci = { 0 };
  ci.type = SDL_GPU_TEXTURETYPE_2D; ci.format = xr->color_format;
  ci.width = (Uint32)e->w; ci.height = (Uint32)e->h; ci.layer_count_or_depth = 1; ci.num_levels = 1;
  ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
  SDL_GPUTexture *t = SDL_CreateGPUTexture(xr->gpu, &ci);
  SDL_GPUTransferBufferCreateInfo ti = { SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, (Uint32)(e->w * e->h * 4), 0 };
  SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(xr->gpu, &ti);
  if (!t || !tb) { SDL_Log("shot: %s", SDL_GetError()); return -1; }
  SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(xr->gpu);
  scene_draw(sc, cb, t, e->depth, e->w, e->h, view, e->proj);
  SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
  SDL_GPUTextureRegion src = { 0 };
  src.texture = t; src.w = (Uint32)e->w; src.h = (Uint32)e->h; src.d = 1;
  SDL_GPUTextureTransferInfo dst = { tb, 0, (Uint32)e->w, (Uint32)e->h };
  SDL_DownloadFromGPUTexture(cp, &src, &dst);
  SDL_EndGPUCopyPass(cp);
  SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
  SDL_WaitForGPUFences(xr->gpu, true, &f, 1);
  SDL_ReleaseGPUFence(xr->gpu, f);
  const unsigned char *p = SDL_MapGPUTransferBuffer(xr->gpu, tb, false);
  FILE *out = fopen(path, "wb");
  if (out) {
    int bgr = xr->color_format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB || xr->color_format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    fprintf(out, "P6\n%d %d\n255\n", e->w, e->h);
    for (int i = 0; i < e->w * e->h; i++) { const unsigned char *q = p + 4 * i; unsigned char rgb[3] = { q[bgr ? 2 : 0], q[1], q[bgr ? 0 : 2] }; fwrite(rgb, 1, 3, out); }
    fclose(out);
  }
  SDL_UnmapGPUTransferBuffer(xr->gpu, tb);
  SDL_ReleaseGPUTransferBuffer(xr->gpu, tb);
  SDL_ReleaseGPUTexture(xr->gpu, t);
  return out ? 0 : -1;
}

/* ---------------------------------------------------------------- start up, and the frame loop */

int main(int argc, char **argv) {
  const char *patch = NULL, *shot = NULL, *record = NULL, *lines = "blocks/speech.txt", *mic_name = NULL, *helper = NULL, *sky_path = NULL;
  float sky_light = 0.3f;
  double seconds = 0;
  V3 look; int has_look = 0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atof(argv[++i]);
    else if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
    else if (!strcmp(argv[i], "--sky") && i + 1 < argc) sky_path = argv[++i];
    else if (!strcmp(argv[i], "--sky-light") && i + 1 < argc) sky_light = (float)atof(argv[++i]);
    else if (!strcmp(argv[i], "--talk") && i + 1 < argc) helper = argv[++i];
    else if (!strcmp(argv[i], "--record") && i + 1 < argc) record = argv[++i];
    else if (!strcmp(argv[i], "--lines") && i + 1 < argc) lines = argv[++i];
    else if (!strcmp(argv[i], "--mic") && i + 1 < argc) mic_name = argv[++i];
    else if (!strcmp(argv[i], "--look") && i + 1 < argc) has_look = sscanf(argv[++i], "%f,%f,%f", &look.x, &look.y, &look.z) == 3;
    else if (argv[i][0] != '-') patch = argv[i];
  }
  int fake = getenv("FEZXR_FAKE_HANDS") != NULL;

  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS)) { SDL_Log("SDL_Init: %s", SDL_GetError()); return 1; }
  lock = SDL_CreateMutex();

  /* 1) the synth and its screens, as the desktop app sets them up */
  fez_init(&synth, (uint32_t)SDL_GetTicks() | 1);
  desk_init(&desk, &synth);
  wordpick_init(&pick, &desk);                                  /* the F3 palette of words in the editor */
  desk.scope = scope_ring; desk.scope_head = &scope_head;
  desk_set_canvas(&desk, pixels, PANEL_W, PANEL_H);
  const char *home = getenv("HOME");                             /* the same patch folder as the desktop app: ~/FEZ/patches/ */
  if (home) {
    snprintf(desk.pat.dir, sizeof desk.pat.dir, "%s/FEZ/patches/", home);
    SDL_CreateDirectory(desk.pat.dir);
    desk_patches_refresh(&desk);
  }
  if (patch) desk_patches_load_path(&desk, patch);

  /* --record: the microphone, and the first set's patch. Each go has a directory of its own, named for the time. */
  SDL_AudioStream *mic = NULL;
  if (record) {
    char dir[64];
    SDL_Time t; SDL_DateTime d;
    SDL_GetCurrentTime(&t);
    SDL_TimeToDateTime(t, &d, true);
    snprintf(dir, sizeof dir, "fez-speech/%04d-%02d-%02d-%02d%02d%02d", d.year, d.month, d.day, d.hour, d.minute, d.second);
    mic = open_mic(mic_name, (SDL_AudioSpec){ SDL_AUDIO_F32, 2, FEZ_SAMPLE_RATE });
    if (!mic || speech_init(&speech, record, lines, dir, mic) != 0) { SDL_Quit(); return 1; }
    speech_begin(&speech, &synth);
    recording_speech = 1;
  } else if (helper) {                                             /* --talk: the microphone, and the helper started */
    mic = open_mic(mic_name, (SDL_AudioSpec){ SDL_AUDIO_S16, 1, TALK_RATE });
    if (!mic || talk_init(&talk, helper, mic) != 0) { SDL_Quit(); return 1; }
    talking = 1;
  }

  /* the sky's picture, read before the headset is waiting for frames (a large one takes a second or so) */
  SDL_Surface *sky = NULL;
  if (sky_path && strcmp(sky_path, "none") != 0 && !(sky = SDL_LoadPNG(sky_path))) SDL_Log("no sky: %s: %s", sky_path, SDL_GetError());

  /* 2) OpenXR, then the scene drawn in it */
  Xr xr;
  if (xr_init(&xr) != 0) { SDL_Quit(); return 1; }
  Theremin th;
  theremin_init(&th);
  LorenzView lz;
  lorenz_init(&lz);
  CellularView ca;
  cellular_init(&ca);
  ScopeArc arc;
  scope_arc_init(&arc);
  Rack rack;
  rack_init(&rack);
  Board board;
  board_init(&board);
  Scene sc;
  int scene_ready = 0;                                            /* the scene needs the eyes' format: made once the session runs */

  /* 3) the mirror window: the same picture, and the keyboard. Optional: with no display (a test) there is none. */
  SDL_Window *win = SDL_CreateWindow("FEZ XR", PANEL_W, PANEL_H, SDL_WINDOW_RESIZABLE);
  if (win && !SDL_ClaimWindowForGPUDevice(xr.gpu, win)) { SDL_Log("no mirror window: %s", SDL_GetError()); SDL_DestroyWindow(win); win = NULL; }
  if (win) {
    if (SDL_WindowSupportsGPUPresentMode(xr.gpu, win, SDL_GPU_PRESENTMODE_MAILBOX))   /* never let the window hold up the headset */
      SDL_SetGPUSwapchainParameters(xr.gpu, win, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_MAILBOX);
    SDL_StartTextInput(win);
  }

  /* 4) sound, and from here on the Patches tab lets go of the lock for the disk (the patch on the command line, above, was
        loaded without it) */
  desk.audio_unlock = synth_unlock; desk.audio_lock = synth_lock;
  SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, FEZ_SAMPLE_RATE };
  SDL_AudioStream *audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_cb, NULL);
  if (!audio) SDL_Log("no sound: %s", SDL_GetError());
  else SDL_ResumeAudioStreamDevice(audio);

  Uint64 start = SDL_GetTicks(), last = start;
  int quit = 0;
  while (!quit && !xr.quit && !desk.quit) {
    /* 5) the computer's events: the mirror window's keys, and closing it */
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      if (ev.type == SDL_EVENT_QUIT) quit = 1;
      else if (ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP) key_event(&ev.key);
      else if (ev.type == SDL_EVENT_TEXT_INPUT) {
        SDL_LockMutex(lock);
        for (const char *t = ev.text.text; *t; t++)
          if ((unsigned char)*t >= 32 && (unsigned char)*t < 127 && !wordpick_desk_text(&pick, *t)) desk_text(&desk, *t);
        SDL_UnlockMutex(lock);
      } else if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        SDL_LockMutex(lock); desk_all_notes_off(&desk); SDL_UnlockMutex(lock);   /* the key ups will never come */
      }
    }

    /* 6) OpenXR's events, and this frame's eyes and hands (xr_frame_begin waits for the headset: it paces the loop) */
    xr_poll(&xr);
    if (!xr.running) { SDL_Delay(10); continue; }
    if (!scene_ready) {
      if (scene_init(&sc, xr.gpu, xr.color_format, xr.depth_format, PANEL_W, PANEL_H) != 0) break;
      scene_ready = 1;
      if (sky) { scene_sky(&sc, sky, sky_light); SDL_DestroySurface(sky); sky = NULL; }
    }
    int draw = xr_frame_begin(&xr);
    if (fake) fake_hands(&xr, &th);
    Uint64 now = SDL_GetTicks();
    if (fake && recording_speech) xr.hand[HAND_RIGHT].primary = (now / 500) & 1;
    if (fake && talking) {
      xr.hand[HAND_LEFT].secondary = now - start > 2000 && now - start < 8000;
      xr.hand[HAND_LEFT].primary = now - start > 30000;
    }

    /* 7) with the synth locked: the hands and the screens' tick */
    SDL_LockMutex(lock);
    desk.peak = out_peak;
    rack_update(&rack, &synth, xr.hand, (double)now);
    XrHand played[2] = { xr.hand[0], xr.hand[1] };                /* a trigger setting a weight on the rack is not the theremin's */
    for (int h = 0; h < 2; h++) if (rack_uses_trigger(&rack, h)) played[h].trigger = 0;
    if (recording_speech) {                                        /* the right A and B run the recording, not pulsers */
      speech_update(&speech, &synth, xr.hand, (double)now);
      played[HAND_RIGHT].primary = played[HAND_RIGHT].secondary = 0;
    }
    if (!recording_speech) board_update(&board, &desk, xr.hand);
    if (talking) {                                                 /* the left B is the talk button, and A may be a yes */
      talk_update(&talk, &desk, xr.hand, (double)now);
      played[HAND_LEFT].secondary = 0;
      if (talk_uses_a(&talk)) played[HAND_LEFT].primary = 0;
    }
    controllers(played, &th, (double)now);
    lorenz_update(&lz, &synth, xr.hand, (double)now);
    cellular_update(&ca, &synth, xr.hand, (double)now);
    desk_tick(&desk, (double)(now - last));
    SDL_UnlockMutex(lock);
    last = now;

    /* 8) without the lock: the FEZ picture, then the scene around it */
    if (recording_speech) { speech_write(&speech); speech_draw(&speech, pixels, PANEL_W, PANEL_H); }
    else { desk_draw(&desk); wordpick_desk_draw(&pick); }
    if (!recording_speech) board_paint(&board, &desk, board_pixels);
    if (talking) talk_draw(&talk, board_pixels, BOARD_W, BOARD_TEXT_H);   /* over the code, above the tiles */
    scene_begin(&sc);
    place_panels(&sc, &board);
    theremin_draw(&th, &sc, xr.hand);
    lorenz_draw(&lz, &sc, (double)now);
    cellular_draw(&ca, &sc, desk.dev.ca_hist, desk.dev.ca_n, (double)now);
    scope_arc_draw(&arc, &sc, scope_ring, scope_head, out_peak);
    rack_draw(&rack, &sc);

    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(xr.gpu);
    scene_upload(&sc, cb);
    if (draw) for (int i = 0; i < xr.neyes; i++) scene_draw(&sc, cb, xr.eye[i].color, xr.eye[i].depth, xr.eye[i].w, xr.eye[i].h, xr.eye[i].view, xr.eye[i].proj);
    if (win) {                                                      /* the mirror: the panel's picture, stretched to the window */
      SDL_GPUTexture *wt; Uint32 ww, wh;
      if (SDL_AcquireGPUSwapchainTexture(cb, win, &wt, &ww, &wh) && wt) {
        SDL_GPUBlitInfo bi = { 0 };
        bi.source.texture = sc.panel[0]; bi.source.w = PANEL_W; bi.source.h = PANEL_H;
        bi.destination.texture = wt; bi.destination.w = ww; bi.destination.h = wh;
        bi.load_op = SDL_GPU_LOADOP_DONT_CARE; bi.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(cb, &bi);
      }
    }
    SDL_SubmitGPUCommandBuffer(cb);
    xr_frame_end(&xr);                                              /* after the submit: the runtime takes the pictures as they are */
    for (int h = 0; h < 2; h++) xr_buzz(&xr, h, rack.buzz[h]);     /* the pulses the rack asked for this frame */
    if (recording_speech) xr_buzz(&xr, HAND_RIGHT, speech.buzz);
    else for (int h = 0; h < 2; h++) xr_buzz(&xr, h, board.buzz[h]);
    if (talking) { xr_buzz(&xr, HAND_LEFT, talk.buzz); talk_io(&talk); }

    double secs = (now - start) / 1000.0;
    if (shot && draw && secs >= (seconds > 0 ? seconds : 1.0)) {   /* with --seconds too, the shot is taken then */
      int ok = save_shot(&xr, &sc, shot, has_look ? &look : NULL) == 0;
      SDL_LockMutex(lock);
      SDL_Log("shot %s: %s; PITCH %d LPG %d; Lorenz trail %d points, LZX %d", shot, ok ? "saved" : "FAILED",
              fez_reg_read(&synth, REG_PITCH), fez_reg_read(&synth, REG_LPG), lz.n, fez_reg_read(&synth, REG_LZX));
      SDL_UnlockMutex(lock);
      quit = 1;
    }
    if (seconds > 0 && secs >= seconds) quit = 1;
  }

  if (audio) SDL_DestroyAudioStream(audio);
  if (recording_speech) speech_free(&speech);
  if (talking) talk_free(&talk);
  if (mic) SDL_DestroyAudioStream(mic);
  if (scene_ready) { SDL_WaitForGPUIdle(xr.gpu); scene_free(&sc); }
  if (win) { SDL_ReleaseWindowFromGPUDevice(xr.gpu, win); SDL_DestroyWindow(win); }
  xr_shutdown(&xr);
  SDL_DestroyMutex(lock);
  SDL_Quit();
  return 0;
}
