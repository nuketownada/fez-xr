/* What is drawn in the headset: see scene.h. */
#include "scene.h"
#include "palette.h"
#include "scene_vert.h"          /* the shaders as SPIR-V words, made from shaders/ by the Makefile (glslangValidator) */
#include "scene_frag.h"
#include "sky_vert.h"
#include "sky_frag.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

static SDL_GPUShader *shader(SDL_GPUDevice *gpu, const uint32_t *code, size_t size, SDL_GPUShaderStage stage, Uint32 samplers, Uint32 uniforms) {
  SDL_GPUShaderCreateInfo ci = { 0 };
  ci.code = (const Uint8 *)code; ci.code_size = size; ci.entrypoint = "main";
  ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.stage = stage;
  ci.num_samplers = samplers; ci.num_uniform_buffers = uniforms;
  return SDL_CreateGPUShader(gpu, &ci);
}

static SDL_GPUTexture *texture(SDL_GPUDevice *gpu, int w, int h) {
  /* B8G8R8A8: a 0xAARRGGBB pixel is the bytes B G R A in memory (every machine FEZ runs on is little-endian). _SRGB: the
     FEZ palette is sRGB, so the GPU turns it into linear light when it samples, and back when it writes the sRGB eye. */
  SDL_GPUTextureCreateInfo ci = { 0 };
  ci.type = SDL_GPU_TEXTURETYPE_2D; ci.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
  ci.width = (Uint32)w; ci.height = (Uint32)h; ci.layer_count_or_depth = 1; ci.num_levels = 1;
  ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  return SDL_CreateGPUTexture(gpu, &ci);
}

int scene_init(Scene *s, SDL_GPUDevice *gpu, SDL_GPUTextureFormat colour_format, SDL_GPUTextureFormat depth_format, int panel_w, int panel_h) {
  memset(s, 0, sizeof *s);
  s->gpu = gpu; s->panel_w = panel_w; s->panel_h = panel_h;
  s->colour_format = colour_format; s->depth_format = depth_format;

  /* 1) the pipeline: one vertex layout, the two shaders, a depth test, no culling (a panel can be seen from behind) */
  SDL_GPUShader *vs = shader(gpu, scene_vert, sizeof scene_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
  SDL_GPUShader *fs = shader(gpu, scene_frag, sizeof scene_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
  if (!vs || !fs) { SDL_Log("scene: shaders: %s", SDL_GetError()); return -1; }
  SDL_GPUVertexBufferDescription vb = { 0 };
  vb.slot = 0; vb.pitch = sizeof(SceneVertex); vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
  SDL_GPUVertexAttribute at[3] = {
    { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(SceneVertex, x) },
    { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(SceneVertex, u) },
    { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(SceneVertex, r) } };
  SDL_GPUColorTargetDescription ct = { 0 };
  ct.format = colour_format;
  SDL_GPUGraphicsPipelineCreateInfo pi = { 0 };
  pi.vertex_shader = vs; pi.fragment_shader = fs;
  pi.vertex_input_state.vertex_buffer_descriptions = &vb; pi.vertex_input_state.num_vertex_buffers = 1;
  pi.vertex_input_state.vertex_attributes = at; pi.vertex_input_state.num_vertex_attributes = 3;
  pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  pi.depth_stencil_state.enable_depth_test = true; pi.depth_stencil_state.enable_depth_write = true;
  pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
  pi.target_info.color_target_descriptions = &ct; pi.target_info.num_color_targets = 1;
  pi.target_info.has_depth_stencil_target = true; pi.target_info.depth_stencil_format = depth_format;
  s->pipe = SDL_CreateGPUGraphicsPipeline(gpu, &pi);
  /* ... and the same for see-through things: the colour blended over what is there by its alpha (new x a + old x (1 - a)),
     and depth tested but not written, so a see-through thing never hides another drawn after it */
  ct.blend_state.enable_blend = true;
  ct.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
  ct.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  ct.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
  ct.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
  ct.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  ct.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
  pi.depth_stencil_state.enable_depth_write = false;
  s->glass_pipe = SDL_CreateGPUGraphicsPipeline(gpu, &pi);
  SDL_ReleaseGPUShader(gpu, vs); SDL_ReleaseGPUShader(gpu, fs);
  if (!s->pipe || !s->glass_pipe) { SDL_Log("scene: pipeline: %s", SDL_GetError()); return -1; }

  /* 2) textures: the panels (filled every frame) and a 1x1 white one for the boxes; a smooth sampler */
  for (int i = 0; i < SCENE_PANELS; i++) s->panel[i] = texture(gpu, panel_w, panel_h);
  s->white = texture(gpu, 1, 1);
  for (int i = 0; i < SCENE_LABELS; i++) s->label_tex[i] = texture(gpu, SCENE_LABEL_W, SCENE_LABEL_H);
  s->face_tex = texture(gpu, SCENE_FACE_W, SCENE_FACE_H);
  SDL_GPUSamplerCreateInfo si = { 0 };
  si.min_filter = SDL_GPU_FILTER_LINEAR; si.mag_filter = SDL_GPU_FILTER_LINEAR;
  si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  s->sampler = SDL_CreateGPUSampler(gpu, &si);

  /* 3) the buffers: one for the triangles (the list, then the plates' 6 each, then the faceplate's 6, then the
        panels' 6 each, then the see-through ones), and upload buffers (staging memory the CPU writes and the GPU copies from) */
  Uint32 all_verts = sizeof s->verts + sizeof s->label_verts + sizeof s->face_verts + sizeof s->panel_verts + sizeof s->glass;
  SDL_GPUBufferCreateInfo bi = { SDL_GPU_BUFFERUSAGE_VERTEX, all_verts, 0 };
  s->verts_gpu = SDL_CreateGPUBuffer(gpu, &bi);
  SDL_GPUTransferBufferCreateInfo ti = { SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, all_verts, 0 };
  s->vert_up = SDL_CreateGPUTransferBuffer(gpu, &ti);
  ti.size = (Uint32)(panel_w * panel_h * 4);
  for (int i = 0; i < SCENE_PANELS; i++) s->panel_up[i] = SDL_CreateGPUTransferBuffer(gpu, &ti);
  ti.size = sizeof s->label;
  s->label_up = SDL_CreateGPUTransferBuffer(gpu, &ti);
  ti.size = SCENE_FACE_W * SCENE_FACE_H * 4;
  s->face_up = SDL_CreateGPUTransferBuffer(gpu, &ti);
  int ok = s->white && s->sampler && s->verts_gpu && s->vert_up && s->label_up && s->face_tex && s->face_up;
  for (int i = 0; i < SCENE_LABELS; i++) ok = ok && s->label_tex[i];
  for (int i = 0; i < SCENE_PANELS; i++) ok = ok && s->panel[i] && s->panel_up[i];
  if (!ok) {
    SDL_Log("scene: %s", SDL_GetError());
    return -1;
  }

  /* 4) the white pixel, once */
  SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(gpu);
  uint32_t *p = SDL_MapGPUTransferBuffer(gpu, s->panel_up[0], false);
  *p = 0xffffffffu;
  SDL_UnmapGPUTransferBuffer(gpu, s->panel_up[0]);
  SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
  SDL_GPUTextureTransferInfo src = { s->panel_up[0], 0, 1, 1 };
  SDL_GPUTextureRegion dst = { 0 };
  dst.texture = s->white; dst.w = 1; dst.h = 1; dst.d = 1;
  SDL_UploadToGPUTexture(cp, &src, &dst, false);
  SDL_EndGPUCopyPass(cp);
  SDL_SubmitGPUCommandBuffer(cb);
  return 0;
}

/* The sky's picture as a texture, with smaller and smaller copies of itself (mipmaps): the headset shows fewer pixels than the
   picture has, and without them the stars would twinkle with every move of the head. NULL if it cannot be made. */
static SDL_GPUTexture *sky_texture(SDL_GPUDevice *gpu, SDL_Surface *picture) {
  SDL_Surface *px = SDL_ConvertSurface(picture, SDL_PIXELFORMAT_ARGB8888);   /* 0xAARRGGBB, as every picture here */
  if (!px) return NULL;
  Uint32 w = (Uint32)px->w, h = (Uint32)px->h, levels = 1;
  while (w >> levels) levels++;
  SDL_GPUTextureCreateInfo ci = { 0 };
  ci.type = SDL_GPU_TEXTURETYPE_2D; ci.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
  ci.width = w; ci.height = h; ci.layer_count_or_depth = 1; ci.num_levels = levels;
  ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;   /* (the GPU draws the smaller copies) */
  SDL_GPUTexture *t = SDL_CreateGPUTexture(gpu, &ci);
  SDL_GPUTransferBufferCreateInfo ti = { SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, w * h * 4, 0 };
  SDL_GPUTransferBuffer *up = t ? SDL_CreateGPUTransferBuffer(gpu, &ti) : NULL;
  char *to = up ? SDL_MapGPUTransferBuffer(gpu, up, false) : NULL;
  if (to) {
    for (Uint32 y = 0; y < h; y++) memcpy(to + y * w * 4, (char *)px->pixels + y * (Uint32)px->pitch, w * 4);
    SDL_UnmapGPUTransferBuffer(gpu, up);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(gpu);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTextureTransferInfo src = { up, 0, w, h };
    SDL_GPUTextureRegion dst = { 0 };
    dst.texture = t; dst.w = w; dst.h = h; dst.d = 1;
    SDL_UploadToGPUTexture(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp);
    SDL_GenerateMipmapsForGPUTexture(cb, t);
    SDL_SubmitGPUCommandBuffer(cb);
  } else if (t) { SDL_ReleaseGPUTexture(gpu, t); t = NULL; }
  if (up) SDL_ReleaseGPUTransferBuffer(gpu, up);                  /* (SDL keeps it until the GPU has read it) */
  SDL_DestroySurface(px);
  return t;
}

int scene_sky(Scene *s, SDL_Surface *picture, float light) {
  /* 1) its pipeline: its own shaders, no vertices to read, and no depth test or write, since it is drawn first and is behind it all */
  SDL_GPUShader *vs = shader(s->gpu, sky_vert, sizeof sky_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
  SDL_GPUShader *fs = shader(s->gpu, sky_frag, sizeof sky_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
  SDL_GPUColorTargetDescription ct = { 0 };
  ct.format = s->colour_format;
  SDL_GPUGraphicsPipelineCreateInfo pi = { 0 };
  pi.vertex_shader = vs; pi.fragment_shader = fs;
  pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  pi.target_info.color_target_descriptions = &ct; pi.target_info.num_color_targets = 1;
  pi.target_info.has_depth_stencil_target = true; pi.target_info.depth_stencil_format = s->depth_format;
  if (vs && fs) s->sky_pipe = SDL_CreateGPUGraphicsPipeline(s->gpu, &pi);
  if (vs) SDL_ReleaseGPUShader(s->gpu, vs);
  if (fs) SDL_ReleaseGPUShader(s->gpu, fs);

  /* 2) a sampler that joins the picture's left edge to its right, and uses the smaller copies */
  SDL_GPUSamplerCreateInfo si = { 0 };
  si.min_filter = SDL_GPU_FILTER_LINEAR; si.mag_filter = SDL_GPU_FILTER_LINEAR; si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
  si.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
  si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  si.max_lod = 16;
  s->sky_sampler = SDL_CreateGPUSampler(s->gpu, &si);

  /* 3) the picture. Without every part there is no sky, and scene_draw goes by s->sky */
  if (s->sky_pipe && s->sky_sampler) s->sky = sky_texture(s->gpu, picture);
  s->sky_light = light;
  if (!s->sky) { SDL_Log("no sky: %s", SDL_GetError()); return -1; }
  return 0;
}

void scene_free(Scene *s) {
  if (!s->gpu) return;
  if (s->sky) SDL_ReleaseGPUTexture(s->gpu, s->sky);
  if (s->sky_sampler) SDL_ReleaseGPUSampler(s->gpu, s->sky_sampler);
  if (s->sky_pipe) SDL_ReleaseGPUGraphicsPipeline(s->gpu, s->sky_pipe);
  SDL_ReleaseGPUGraphicsPipeline(s->gpu, s->pipe); SDL_ReleaseGPUGraphicsPipeline(s->gpu, s->glass_pipe);
  SDL_ReleaseGPUSampler(s->gpu, s->sampler);
  for (int i = 0; i < SCENE_PANELS; i++) { SDL_ReleaseGPUTexture(s->gpu, s->panel[i]); SDL_ReleaseGPUTransferBuffer(s->gpu, s->panel_up[i]); }
  SDL_ReleaseGPUTexture(s->gpu, s->white); for (int i = 0; i < SCENE_LABELS; i++) SDL_ReleaseGPUTexture(s->gpu, s->label_tex[i]);
  SDL_ReleaseGPUTexture(s->gpu, s->face_tex); SDL_ReleaseGPUTransferBuffer(s->gpu, s->face_up);
  SDL_ReleaseGPUTransferBuffer(s->gpu, s->label_up);
  SDL_ReleaseGPUTransferBuffer(s->gpu, s->vert_up);
  SDL_ReleaseGPUBuffer(s->gpu, s->verts_gpu);
  s->gpu = NULL;
}

/* ---------------------------------------------------------------- building the frame's triangles */

void scene_begin(Scene *s) {
  s->nverts = s->nglass = s->nlabels = 0;
  s->face = NULL;                                                /* (face_changed stays until sent) */
  for (int i = 0; i < SCENE_PANELS; i++) s->panel_px[i] = NULL;
}

static void vert(Scene *s, V3 p, float u, float v, Colour c) {
  SceneVertex *o;                                                /* a see-through colour goes in the list drawn last */
  if (c.a < 1) { if (s->nglass >= SCENE_MAX_GLASS) return; o = &s->glass[s->nglass++]; }
  else { if (s->nverts >= SCENE_MAX_VERTS) return; o = &s->verts[s->nverts++]; }   /* (a full list draws what it has) */
  o->x = p.x; o->y = p.y; o->z = p.z; o->u = u; o->v = v; o->r = c.r; o->g = c.g; o->b = c.b; o->a = c.a;
}

static void quad(Scene *s, V3 tl, V3 tr, V3 bl, V3 br, Colour c) {   /* two triangles; u, v run 0..1 from the top left */
  vert(s, tl, 0, 0, c); vert(s, tr, 1, 0, c); vert(s, bl, 0, 1, c);
  vert(s, tr, 1, 0, c); vert(s, br, 1, 1, c); vert(s, bl, 0, 1, c);
}

/* The six vertices of a picture's rectangle: centred at c, reaching `right` to its right edge and `up` to its top. A picture's
   vertices are not in the plain list: each draws with its own texture. scene_upload puts them after the list. */
static void picture(SceneVertex out[6], V3 c, V3 right, V3 up) {
  V3 tl = v3_add(v3_sub(c, right), up), tr = v3_add(v3_add(c, right), up);
  V3 bl = v3_sub(v3_sub(c, right), up), br = v3_sub(v3_add(c, right), up);
  const V3 P[6] = { tl, tr, bl, tr, br, bl };
  const float U[6] = { 0, 1, 0, 1, 1, 0 }, V[6] = { 0, 0, 1, 0, 1, 1 };
  for (int i = 0; i < 6; i++) {
    SceneVertex v = { P[i].x, P[i].y, P[i].z, U[i], V[i], 1, 1, 1, 1 };
    out[i] = v;
  }
}

void scene_panel(Scene *s, int which, const uint32_t *pixels, V3 c, V3 right, V3 up) {
  s->panel_px[which] = pixels;
  picture(s->panel_verts[which], c, right, up);
}

uint32_t *scene_label(Scene *s, V3 centre, V3 across, float width) {
  if (s->nlabels >= SCENE_LABELS) return NULL;
  int n = s->nlabels++;
  picture(s->label_verts[n], centre, v3_scale(across, width / 2), v3(0, width / 2 * SCENE_LABEL_H / SCENE_LABEL_W, 0));
  return s->label[n];
}

void scene_face(Scene *s, const uint32_t *pixels, int changed, V3 c, V3 right, V3 up) {
  if (pixels != s->face_sent) changed = 1;                       /* never sent (the first frame): they must be */
  s->face = pixels;
  s->face_changed |= changed;
  picture(s->face_verts, c, right, up);
}

void scene_quad(Scene *s, V3 c, V3 right, V3 up, Colour col) {
  quad(s, v3_add(v3_sub(c, right), up), v3_add(v3_add(c, right), up), v3_sub(v3_sub(c, right), up), v3_sub(v3_add(c, right), up), col);
}

void scene_box(Scene *s, V3 c, V3 h, Colour col) {
  /* each face a little darker than the top, so the shape reads without any lighting */
  static const float SHADE[6] = { 1.0f, 0.45f, 0.8f, 0.8f, 0.65f, 0.65f };   /* top, bottom, front, back, left, right */
  V3 p[8];
  for (int i = 0; i < 8; i++) p[i] = v3(c.x + (i & 1 ? h.x : -h.x), c.y + (i & 2 ? h.y : -h.y), c.z + (i & 4 ? h.z : -h.z));
  static const int F[6][4] = { { 6, 7, 2, 3 }, { 0, 1, 4, 5 }, { 6, 7, 4, 5 }, { 2, 3, 0, 1 }, { 2, 6, 0, 4 }, { 7, 3, 5, 1 } };
  for (int f = 0; f < 6; f++) {
    Colour k = { col.r * SHADE[f], col.g * SHADE[f], col.b * SHADE[f], col.a };
    quad(s, p[F[f][0]], p[F[f][1]], p[F[f][2]], p[F[f][3]], k);
  }
}

void scene_segment(Scene *s, V3 a, V3 b, float width, Colour c) {
  V3 d = v3_sub(b, a);
  float len = v3_len(d);
  if (len <= 0) return;
  d = v3_scale(d, 1 / len);
  /* two directions square to the line and to each other: across it and level (p), and across it and upright (q) */
  V3 p = v3(d.z, 0, -d.x);                                       /* up x d, which is level */
  float pl = v3_len(p);
  p = pl > 1e-4f ? v3_scale(p, width / 2 / pl) : v3(width / 2, 0, 0);   /* (a line straight up: any level direction) */
  V3 q = v3(d.y * p.z - d.z * p.y, d.z * p.x - d.x * p.z, d.x * p.y - d.y * p.x);   /* d x p: already width / 2 long */
  quad(s, v3_sub(a, p), v3_add(a, p), v3_sub(b, p), v3_add(b, p), c);
  quad(s, v3_sub(a, q), v3_add(a, q), v3_sub(b, q), v3_add(b, q), c);
}

static float linear(unsigned char srgb) {                        /* the sRGB curve undone */
  float c = srgb / 255.0f;
  return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

Colour scene_ink(int i, float k) {
  const unsigned char *c = FEZ_PALETTE[i];
  Colour r = { linear(c[0]) * k, linear(c[1]) * k, linear(c[2]) * k, 1 };
  return r;
}

/* ---------------------------------------------------------------- to the GPU, and drawing */

void scene_upload(Scene *s, SDL_GPUCommandBuffer *cb) {
  size_t panel_bytes = (size_t)s->panel_w * (size_t)s->panel_h * 4, vert_bytes = (size_t)s->nverts * sizeof(SceneVertex);
  /* cycle = true: if the GPU is still reading last frame's copy, SDL hands us fresh memory instead of waiting */
  void *p;
  for (int i = 0; i < SCENE_PANELS; i++) {
    if (!s->panel_px[i]) continue;
    p = SDL_MapGPUTransferBuffer(s->gpu, s->panel_up[i], true);
    memcpy(p, s->panel_px[i], panel_bytes);
    SDL_UnmapGPUTransferBuffer(s->gpu, s->panel_up[i]);
  }
  size_t label_bytes = (size_t)s->nlabels * sizeof s->label_verts[0];
  size_t face_bytes = s->face ? sizeof s->face_verts : 0, glass_bytes = (size_t)s->nglass * sizeof(SceneVertex);
  size_t all_bytes = vert_bytes + label_bytes + face_bytes + sizeof s->panel_verts + glass_bytes;
  /* the list, the labels' six each, the faceplate's, the panels' (all of them, placed or not), the see-through */
  char *to = SDL_MapGPUTransferBuffer(s->gpu, s->vert_up, true);
  memcpy(to, s->verts, vert_bytes);              to += vert_bytes;
  memcpy(to, s->label_verts, label_bytes);       to += label_bytes;
  memcpy(to, s->face_verts, face_bytes);         to += face_bytes;
  memcpy(to, s->panel_verts, sizeof s->panel_verts); to += sizeof s->panel_verts;
  memcpy(to, s->glass, glass_bytes);
  SDL_UnmapGPUTransferBuffer(s->gpu, s->vert_up);
  int send_face = s->face && s->face_changed;
  if (send_face) {
    p = SDL_MapGPUTransferBuffer(s->gpu, s->face_up, true);
    memcpy(p, s->face, SCENE_FACE_W * SCENE_FACE_H * 4);
    SDL_UnmapGPUTransferBuffer(s->gpu, s->face_up);
    s->face_sent = s->face;
    s->face_changed = 0;
  }
  if (s->nlabels) {
    p = SDL_MapGPUTransferBuffer(s->gpu, s->label_up, true);
    memcpy(p, s->label, (size_t)s->nlabels * sizeof s->label[0]);
    SDL_UnmapGPUTransferBuffer(s->gpu, s->label_up);
  }
  SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
  for (int i = 0; i < SCENE_PANELS; i++) {
    if (!s->panel_px[i]) continue;
    SDL_GPUTextureTransferInfo src = { s->panel_up[i], 0, (Uint32)s->panel_w, (Uint32)s->panel_h };
    SDL_GPUTextureRegion dst = { 0 };
    dst.texture = s->panel[i]; dst.w = (Uint32)s->panel_w; dst.h = (Uint32)s->panel_h; dst.d = 1;
    SDL_UploadToGPUTexture(cp, &src, &dst, true);
  }
  for (int i = 0; i < s->nlabels; i++) {
    SDL_GPUTextureTransferInfo lsrc = { s->label_up, (Uint32)(i * sizeof s->label[0]), SCENE_LABEL_W, SCENE_LABEL_H };
    SDL_GPUTextureRegion ldst = { 0 };
    ldst.texture = s->label_tex[i]; ldst.w = SCENE_LABEL_W; ldst.h = SCENE_LABEL_H; ldst.d = 1;
    SDL_UploadToGPUTexture(cp, &lsrc, &ldst, true);
  }
  if (send_face) {
    SDL_GPUTextureTransferInfo fsrc = { s->face_up, 0, SCENE_FACE_W, SCENE_FACE_H };
    SDL_GPUTextureRegion fdst = { 0 };
    fdst.texture = s->face_tex; fdst.w = SCENE_FACE_W; fdst.h = SCENE_FACE_H; fdst.d = 1;
    SDL_UploadToGPUTexture(cp, &fsrc, &fdst, false);              /* (not cycled: an unchanged face keeps its old pixels) */
  }
  SDL_GPUTransferBufferLocation vsrc = { s->vert_up, 0 };
  SDL_GPUBufferRegion vdst = { s->verts_gpu, 0, (Uint32)all_bytes };
  SDL_UploadToGPUBuffer(cp, &vsrc, &vdst, true);
  SDL_EndGPUCopyPass(cp);
}

/* Draw n vertices from `first` on, with a texture. */
static void run(const Scene *s, SDL_GPURenderPass *rp, SDL_GPUTexture *texture, int first, int n) {
  if (n <= 0) return;
  SDL_GPUTextureSamplerBinding tb = { texture, s->sampler };
  SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
  SDL_DrawGPUPrimitives(rp, (Uint32)n, 1, (Uint32)first, 0);
}

void scene_draw(Scene *s, SDL_GPUCommandBuffer *cb, SDL_GPUTexture *target, SDL_GPUTexture *depth, int w, int h, Mat4 view, Mat4 proj) {
  SDL_GPUColorTargetInfo ct = { 0 };
  ct.texture = target; ct.load_op = SDL_GPU_LOADOP_CLEAR; ct.store_op = SDL_GPU_STOREOP_STORE;
  ct.clear_color.r = 0.004f; ct.clear_color.g = 0.004f; ct.clear_color.b = 0.008f; ct.clear_color.a = 1;   /* nearly black, as FEZ is */
  SDL_GPUDepthStencilTargetInfo dt = { 0 };
  dt.texture = depth; dt.clear_depth = 1; dt.load_op = SDL_GPU_LOADOP_CLEAR; dt.store_op = SDL_GPU_STOREOP_DONT_CARE;
  dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE; dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE; dt.cycle = true;
  SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cb, &ct, 1, &dt);
  SDL_GPUViewport vp = { 0, 0, (float)w, (float)h, 0, 1 };
  SDL_SetGPUViewport(rp, &vp);
  if (s->sky) {                                                   /* first, behind everything: the eye's turn without its place */
    Mat4 turn = view;
    turn.m[12] = turn.m[13] = turn.m[14] = 0;
    turn = mat_mul(turn, proj);
    SDL_BindGPUGraphicsPipeline(rp, s->sky_pipe);
    SDL_PushGPUVertexUniformData(cb, 0, &turn, sizeof turn);
    SDL_PushGPUFragmentUniformData(cb, 0, &s->sky_light, sizeof s->sky_light);
    SDL_GPUTextureSamplerBinding tb = { s->sky, s->sky_sampler };
    SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
    SDL_DrawGPUPrimitives(rp, 36, 1, 0, 0);
  }
  SDL_BindGPUGraphicsPipeline(rp, s->pipe);
  SDL_GPUBufferBinding vb = { s->verts_gpu, 0 };
  SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
  Mat4 vp_mat = mat_mul(view, proj);
  SDL_PushGPUVertexUniformData(cb, 0, &vp_mat, sizeof vp_mat);
  /* in the order scene_upload laid them out: `at` is where each part starts */
  int at = 0;
  run(s, rp, s->white, at, s->nverts);                            /* plain colours */
  at += s->nverts;
  for (int i = 0; i < s->nlabels; i++, at += 6) run(s, rp, s->label_tex[i], at, 6);
  if (s->face) { run(s, rp, s->face_tex, at, 6); at += 6; }
  for (int i = 0; i < SCENE_PANELS; i++, at += 6) if (s->panel_px[i]) run(s, rp, s->panel[i], at, 6);
  if (s->nglass) {                                                /* the see-through triangles, last, blended */
    SDL_BindGPUGraphicsPipeline(rp, s->glass_pipe);
    run(s, rp, s->white, at, s->nglass);
  }
  SDL_EndGPURenderPass(rp);
}
