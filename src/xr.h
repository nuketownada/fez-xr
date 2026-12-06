/* The OpenXR side: the session, the per-eye swapchains, the frame loop and the two controllers.

   SDL creates the OpenXR instance together with its GPU device (SDL_openxr.h), so everything here draws with SDL's GPU
   API. What SDL does not cover, the session's life cycle, the views and the controllers (OpenXR "actions"), is plain
   OpenXR, called through function pointers SDL hands us.

   One frame:
     xr_poll           OpenXR's events: the session starting, stopping, losing focus
     xr_frame_begin    wait for the runtime's moment to draw, find the eyes and the hands; 1 if this frame is drawn
     ... draw each eye into xr.eye[i].color (xr_frame_begin acquired it) ...
     xr_frame_end      hand the pictures back to the runtime */
#ifndef FEZXR_XR_H
#define FEZXR_XR_H

#include <SDL3/SDL.h>
#include <openxr/openxr.h>
#include "vmath.h"

#define XR_MAX_EYES 2
enum { HAND_LEFT, HAND_RIGHT };

/* A grip or trigger pressed past XR_PRESS_ON acts (takes hold, starts turning), and lets go only below XR_PRESS_OFF: the
   gap between them stops a press held near one line from acting and letting go over and over. Everything you take hold
   of uses these. */
#define XR_PRESS_ON  0.5f
#define XR_PRESS_OFF 0.3f

/* A pulse for one controller's haptics: how strong (0..1; 0 is none) and how long. The parts of the scene ask for them
   (so the tests can see what they asked for), and main.c hands them to xr_buzz. */
typedef struct { float amplitude; float ms; } XrBuzz;

/* The controllers as the frame found them. A hand whose pose is not valid (out of view of the base stations, or no
   controller) keeps its last pose with valid 0. */
typedef struct {
  int valid;              /* the pose below is known this frame */
  V3 pos;                 /* the grip: where the hand holds it, in metres (the local space: the head where the session began) */
  Quat rot;
  V3 vel;                 /* metres per second, if the runtime knows (vel_valid) */
  int vel_valid;
  float trigger;          /* 0..1 */
  float squeeze;          /* 0..1: the Index's grip force, Touch's grip, a simple controller's nothing */
  float stick_x, stick_y; /* -1..1, up and right positive */
  int primary, secondary; /* the two face buttons: Index A B, Touch A B (right) or X Y (left) */
} XrHand;

typedef struct {
  SDL_GPUTexture *color;  /* this frame's picture for the eye (acquired by xr_frame_begin) */
  SDL_GPUTexture *depth;  /* our own depth buffer, the same size */
  int w, h;
  Mat4 view, proj;
  XrView xv;              /* the eye as OpenXR gave it */
} XrEye;

typedef struct Xr {
  SDL_GPUDevice *gpu;
  SDL_GPUTextureFormat color_format, depth_format;
  int running;            /* the session has begun: frames are wanted */
  int focused;            /* the session has the input focus (the controllers only report then) */
  int quit;               /* the runtime wants us gone */
  int neyes;
  XrEye eye[XR_MAX_EYES];
  XrHand hand[2];
  int64_t display_time;   /* when this frame will be seen (nanoseconds, the runtime's clock) */
  /* the rest is OpenXR's own state, used only in xr.c */
  XrInstance instance; XrSystemId system; XrSession session; XrSpace local;
  XrSwapchain swapchain[XR_MAX_EYES]; SDL_GPUTexture **images[XR_MAX_EYES]; uint32_t image_index[XR_MAX_EYES];
  XrActionSet actions;
  XrAction a_pose, a_trigger, a_squeeze, a_stick, a_primary, a_secondary, a_haptic;
  XrPath hand_path[2];
  XrSpace hand_space[2];
  XrFrameState frame;
  int drawing;            /* xr_frame_begin acquired the eyes' images */
} Xr;

/* Create the GPU device with OpenXR and the session. 0 on success; otherwise -1, and the reason has been logged. */
int  xr_init(Xr *x);
void xr_poll(Xr *x);
int  xr_frame_begin(Xr *x);
void xr_frame_end(Xr *x);
/* Play a pulse on one hand's controller (HAND_LEFT or HAND_RIGHT). A pulse with amplitude 0 does nothing. */
void xr_buzz(Xr *x, int hand, XrBuzz b);
void xr_shutdown(Xr *x);

#endif
