/* What is drawn in the headset, with SDL's GPU API: the FEZ screen on a floating panel, and a few coloured boxes (the
   theremin's antenna and volume loop, the hands). The scene is rebuilt every frame as one list of triangles in world
   coordinates, so drawing an eye is one camera matrix and two draw calls.

   Besides the panel, a few small pictures: label plates (scene_label places one and hands back its pixels, which the
   caller draws into with FEZ's gfx.c), for numbers that belong beside a thing in the room rather than on the panel. And
   one large picture that rarely changes, the patch rack's faceplate (scene_face): it goes to the GPU only when its owner
   says it changed, as it is too big to send every frame for nothing.

   Anything coloured with alpha under 1 (Colour.a) is see-through: it goes in a list of its own, drawn after everything
   else, blended over what is behind it, and without hiding what is drawn after it (it does not write depth).

   Per frame:  scene_begin, scene_panel, scene_box ...  then scene_upload (in a command buffer, before any eye), then
   scene_draw once per eye. */
#ifndef FEZXR_SCENE_H
#define FEZXR_SCENE_H

#include <SDL3/SDL.h>
#include <stdint.h>
#include "vmath.h"

#define SCENE_MAX_VERTS 100000  /* the Lorenz trail up to 36000 (3000 segments, 12 each), the patch rack up to about
                                   25000, the scope arc about 9900, the drum about 3500, the theremin about 2500 */
#define SCENE_MAX_GLASS 2048    /* see-through triangles' vertices: the hands, 72 */
#define SCENE_LABEL_W   320     /* a label plate's picture, pixels */
#define SCENE_LABEL_H   64
#define SCENE_LABELS    4       /* plates a frame */
#define SCENE_FACE_W    2176    /* the faceplate picture, pixels */
#define SCENE_FACE_H    576

typedef struct { float x, y, z, u, v, r, g, b, a; } SceneVertex;
typedef struct { float r, g, b, a; } Colour;   /* linear light, 0..1 (scene_ink converts a FEZ palette colour); a under 1
                                                  is see-through: 0.4 lets 60 percent of what is behind show */

typedef struct {
  SDL_GPUDevice *gpu;
  SDL_GPUGraphicsPipeline *pipe, *glass_pipe;   /* solid, and see-through (blended, no depth written) */
  SDL_GPUSampler *sampler;
  SDL_GPUTexture *panel, *white, *label_tex[SCENE_LABELS], *face_tex;
  SDL_GPUTransferBuffer *panel_up, *label_up, *vert_up, *face_up;
  SDL_GPUBuffer *verts_gpu;
  int panel_w, panel_h;
  SceneVertex verts[SCENE_MAX_VERTS];
  int nverts;              /* this frame's triangles: the first 6 (if panel_on) are the panel, the rest are boxes */
  SceneVertex glass[SCENE_MAX_GLASS];
  int nglass;              /* this frame's see-through triangles, drawn last */
  int panel_on;
  uint32_t label[SCENE_LABELS][SCENE_LABEL_W * SCENE_LABEL_H];   /* the plates' pictures, 0xAARRGGBB like the panel's */
  SceneVertex label_verts[SCENE_LABELS][6];
  int nlabels;             /* plates placed this frame */
  const uint32_t *face;    /* the faceplate's pixels (its owner keeps them), or NULL when none is placed this frame */
  const uint32_t *face_sent;   /* the pixels last sent to the GPU (a different owner's must be sent too) */
  int face_changed;        /* they changed since they last went to the GPU */
  SceneVertex face_verts[6];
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
/* A label plate: a rectangle `width` metres across (its height in proportion), centred at `centre`, upright, its text
   running along the level direction `across`. Opaque, like FEZ's black screen. Returns its picture (SCENE_LABEL_W x
   SCENE_LABEL_H pixels) for the caller to draw this frame's text into, or NULL when all SCENE_LABELS are taken. */
uint32_t *scene_label(Scene *s, V3 centre, V3 across, float width);
/* The faceplate: a picture of SCENE_FACE_W x SCENE_FACE_H pixels (0xAARRGGBB, kept by the caller until the frame is
   drawn), on a rectangle centred at c, reaching `right` to its right edge and `up` to its top edge. `changed`: the pixels
   are new, so send them to the GPU (the first time, always). */
void scene_face(Scene *s, const uint32_t *pixels, int changed, V3 c, V3 right, V3 up);
/* A flat rectangle, seen from both sides: centred at c, reaching `right` one way and `up` the other (half its size each). */
void scene_quad(Scene *s, V3 c, V3 right, V3 up, Colour col);
Colour scene_ink(int palette_index, float brightness);   /* a FEZ palette colour (COL_MAG ...) as linear light, scaled */
/* Copy this frame's FEZ picture (0xAARRGGBB pixels, panel_w x panel_h) and triangles to the GPU. */
void scene_upload(Scene *s, SDL_GPUCommandBuffer *cb, const uint32_t *pixels);
/* Draw the scene into `target` (with `depth`, both w x h) as seen through view and proj. */
void scene_draw(Scene *s, SDL_GPUCommandBuffer *cb, SDL_GPUTexture *target, SDL_GPUTexture *depth, int w, int h, Mat4 view, Mat4 proj);

#endif
