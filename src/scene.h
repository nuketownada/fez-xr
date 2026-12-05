/* What is drawn in the headset, with SDL's GPU API: the FEZ screen on a floating panel, and a few coloured boxes (the
   theremin's antenna and volume loop, the hands). The scene is rebuilt every frame as one list of triangles in world
   coordinates, so drawing an eye is one camera matrix and two draw calls.

   Per frame:  scene_begin, scene_panel, scene_box ...  then scene_upload (in a command buffer, before any eye), then
   scene_draw once per eye. */
#ifndef FEZXR_SCENE_H
#define FEZXR_SCENE_H

#include <SDL3/SDL.h>
#include <stdint.h>
#include "vmath.h"

#define SCENE_MAX_VERTS 30000   /* the Lorenz trail is most of it: 12 per segment */

typedef struct { float x, y, z, u, v, r, g, b, a; } SceneVertex;
typedef struct { float r, g, b, a; } Colour;   /* linear light, 0..1 (scene_ink converts a FEZ palette colour) */

typedef struct {
  SDL_GPUDevice *gpu;
  SDL_GPUGraphicsPipeline *pipe;
  SDL_GPUSampler *sampler;
  SDL_GPUTexture *panel, *white;
  SDL_GPUTransferBuffer *panel_up, *vert_up;
  SDL_GPUBuffer *verts_gpu;
  int panel_w, panel_h;
  SceneVertex verts[SCENE_MAX_VERTS];
  int nverts;              /* this frame's triangles: the first 6 (if panel_on) are the panel, the rest are boxes */
  int panel_on;
} Scene;

/* colour_format and depth_format: the eyes' (xr.h). The panel is panel_w x panel_h pixels of the FEZ screen. 0 on success. */
int  scene_init(Scene *s, SDL_GPUDevice *gpu, SDL_GPUTextureFormat colour_format, SDL_GPUTextureFormat depth_format, int panel_w, int panel_h);
void scene_free(Scene *s);
void scene_begin(Scene *s);
/* The panel: a rectangle width x height metres, centred at `centre`, facing the origin's way (+z), tilted back by `tilt`
   radians about its horizontal axis. */
void scene_panel(Scene *s, V3 centre, float width, float height, float tilt);
void scene_box(Scene *s, V3 centre, V3 half, Colour c);   /* a box lined up with the world's axes; half: half its size each way */
/* A thin line from a to b, `width` metres across: two flat strips crossed along it, so it shows from any side. */
void scene_segment(Scene *s, V3 a, V3 b, float width, Colour c);
Colour scene_ink(int palette_index, float brightness);   /* a FEZ palette colour (COL_MAG ...) as linear light, scaled */
/* Copy this frame's FEZ picture (0xAARRGGBB pixels, panel_w x panel_h) and triangles to the GPU. */
void scene_upload(Scene *s, SDL_GPUCommandBuffer *cb, const uint32_t *pixels);
/* Draw the scene into `target` (with `depth`, both w x h) as seen through view and proj. */
void scene_draw(Scene *s, SDL_GPUCommandBuffer *cb, SDL_GPUTexture *target, SDL_GPUTexture *depth, int w, int h, Mat4 view, Mat4 proj);

#endif
