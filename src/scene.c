/* What is drawn in the headset: see scene.h. */
#include "scene.h"
#include "palette.h"
#include "scene_vert.h"          /* the shaders as SPIR-V words, made from shaders/ by the Makefile (glslangValidator) */
#include "scene_frag.h"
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

  /* 1) the pipeline: one vertex layout, the two shaders, a depth test, no culling (the panel can be seen from behind) */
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

  /* 2) textures: the panel (filled every frame) and a 1x1 white one for the boxes; a smooth sampler */
  s->panel = texture(gpu, panel_w, panel_h);
  s->white = texture(gpu, 1, 1);
  for (int i = 0; i < SCENE_LABELS; i++) s->label_tex[i] = texture(gpu, SCENE_LABEL_W, SCENE_LABEL_H);
  s->face_tex = texture(gpu, SCENE_FACE_W, SCENE_FACE_H);
  SDL_GPUSamplerCreateInfo si = { 0 };
  si.min_filter = SDL_GPU_FILTER_LINEAR; si.mag_filter = SDL_GPU_FILTER_LINEAR;
  si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  s->sampler = SDL_CreateGPUSampler(gpu, &si);

  /* 3) the buffers: one for the triangles (the list, then the plates' 6 each, then the faceplate's 6, then the
        see-through ones), and upload buffers (staging memory the CPU writes and the GPU copies from) */
  Uint32 all_verts = sizeof s->verts + sizeof s->label_verts + sizeof s->face_verts + sizeof s->glass;
  SDL_GPUBufferCreateInfo bi = { SDL_GPU_BUFFERUSAGE_VERTEX, all_verts, 0 };
  s->verts_gpu = SDL_CreateGPUBuffer(gpu, &bi);
  SDL_GPUTransferBufferCreateInfo ti = { SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, all_verts, 0 };
  s->vert_up = SDL_CreateGPUTransferBuffer(gpu, &ti);
  ti.size = (Uint32)(panel_w * panel_h * 4);
  s->panel_up = SDL_CreateGPUTransferBuffer(gpu, &ti);
  ti.size = sizeof s->label;
  s->label_up = SDL_CreateGPUTransferBuffer(gpu, &ti);
  ti.size = SCENE_FACE_W * SCENE_FACE_H * 4;
  s->face_up = SDL_CreateGPUTransferBuffer(gpu, &ti);
  int ok = s->panel && s->white && s->sampler && s->verts_gpu && s->vert_up && s->panel_up && s->label_up && s->face_tex && s->face_up;
  for (int i = 0; i < SCENE_LABELS; i++) ok = ok && s->label_tex[i];
  if (!ok) {
    SDL_Log("scene: %s", SDL_GetError());
    return -1;
  }

  /* 4) the white pixel, once */
  SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(gpu);
  uint32_t *p = SDL_MapGPUTransferBuffer(gpu, s->panel_up, false);
  *p = 0xffffffffu;
  SDL_UnmapGPUTransferBuffer(gpu, s->panel_up);
  SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
  SDL_GPUTextureTransferInfo src = { s->panel_up, 0, 1, 1 };
  SDL_GPUTextureRegion dst = { 0 };
  dst.texture = s->white; dst.w = 1; dst.h = 1; dst.d = 1;
  SDL_UploadToGPUTexture(cp, &src, &dst, false);
  SDL_EndGPUCopyPass(cp);
  SDL_SubmitGPUCommandBuffer(cb);
  return 0;
}

void scene_free(Scene *s) {
  if (!s->gpu) return;
  SDL_ReleaseGPUGraphicsPipeline(s->gpu, s->pipe); SDL_ReleaseGPUGraphicsPipeline(s->gpu, s->glass_pipe);
  SDL_ReleaseGPUSampler(s->gpu, s->sampler);
  SDL_ReleaseGPUTexture(s->gpu, s->panel); SDL_ReleaseGPUTexture(s->gpu, s->white); for (int i = 0; i < SCENE_LABELS; i++) SDL_ReleaseGPUTexture(s->gpu, s->label_tex[i]);
  SDL_ReleaseGPUTexture(s->gpu, s->face_tex); SDL_ReleaseGPUTransferBuffer(s->gpu, s->face_up);
  SDL_ReleaseGPUTransferBuffer(s->gpu, s->panel_up); SDL_ReleaseGPUTransferBuffer(s->gpu, s->label_up);
  SDL_ReleaseGPUTransferBuffer(s->gpu, s->vert_up);
  SDL_ReleaseGPUBuffer(s->gpu, s->verts_gpu);
  s->gpu = NULL;
}

/* ---------------------------------------------------------------- building the frame's triangles */

void scene_begin(Scene *s) { s->nverts = 0; s->nglass = 0; s->panel_on = 0; s->nlabels = 0; s->face = NULL; }   /* (face_changed stays until sent) */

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

void scene_panel(Scene *s, V3 centre, float width, float height, float tilt) {
  if (s->nverts != 0) return;                                    /* the panel must be the first thing in the list */
  V3 right = v3(width / 2, 0, 0);
  V3 up = v3(0, cosf(tilt) * height / 2, -sinf(tilt) * height / 2);   /* tilted back: the top edge leans away */
  Colour white = { 1, 1, 1, 1 };
  quad(s, v3_add(v3_sub(centre, right), up), v3_add(v3_add(centre, right), up),
          v3_sub(v3_sub(centre, right), up), v3_sub(v3_add(centre, right), up), white);
  s->panel_on = 1;
}

uint32_t *scene_label(Scene *s, V3 centre, V3 across, float width) {
  /* each plate's six vertices go in their own little list: scene_upload puts them after everything else, and each plate
     draws with its own picture */
  if (s->nlabels >= SCENE_LABELS) return NULL;
  int n = s->nlabels++;
  V3 right = v3_scale(across, width / 2), up = v3(0, width / 2 * SCENE_LABEL_H / SCENE_LABEL_W, 0);
  V3 tl = v3_add(v3_sub(centre, right), up), tr = v3_add(v3_add(centre, right), up);
  V3 bl = v3_sub(v3_sub(centre, right), up), br = v3_sub(v3_add(centre, right), up);
  const V3 P[6] = { tl, tr, bl, tr, br, bl };
  const float U[6] = { 0, 1, 0, 1, 1, 0 }, V[6] = { 0, 0, 1, 0, 1, 1 };
  for (int i = 0; i < 6; i++) {
    SceneVertex *o = &s->label_verts[n][i];
    o->x = P[i].x; o->y = P[i].y; o->z = P[i].z; o->u = U[i]; o->v = V[i]; o->r = o->g = o->b = o->a = 1;
  }
  return s->label[n];
}

void scene_face(Scene *s, const uint32_t *pixels, int changed, V3 c, V3 right, V3 up) {
  if (pixels != s->face_sent) changed = 1;                       /* never sent (the first frame): they must be */
  s->face = pixels;
  s->face_changed |= changed;
  V3 tl = v3_add(v3_sub(c, right), up), tr = v3_add(v3_add(c, right), up);
  V3 bl = v3_sub(v3_sub(c, right), up), br = v3_sub(v3_add(c, right), up);
  const V3 P[6] = { tl, tr, bl, tr, br, bl };
  const float U[6] = { 0, 1, 0, 1, 1, 0 }, V[6] = { 0, 0, 1, 0, 1, 1 };
  for (int i = 0; i < 6; i++) {
    SceneVertex *o = &s->face_verts[i];
    o->x = P[i].x; o->y = P[i].y; o->z = P[i].z; o->u = U[i]; o->v = V[i]; o->r = o->g = o->b = o->a = 1;
  }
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

void scene_upload(Scene *s, SDL_GPUCommandBuffer *cb, const uint32_t *pixels) {
  size_t panel_bytes = (size_t)s->panel_w * (size_t)s->panel_h * 4, vert_bytes = (size_t)s->nverts * sizeof(SceneVertex);
  /* cycle = true: if the GPU is still reading last frame's copy, SDL hands us fresh memory instead of waiting */
  void *p = SDL_MapGPUTransferBuffer(s->gpu, s->panel_up, true);
  memcpy(p, pixels, panel_bytes);
  SDL_UnmapGPUTransferBuffer(s->gpu, s->panel_up);
  size_t label_bytes = (size_t)s->nlabels * sizeof s->label_verts[0];
  size_t face_bytes = s->face ? sizeof s->face_verts : 0, glass_bytes = (size_t)s->nglass * sizeof(SceneVertex);
  size_t all_bytes = vert_bytes + label_bytes + face_bytes + glass_bytes;
  if (all_bytes) {                                                 /* the list, the labels' six each, the faceplate's, the see-through */
    p = SDL_MapGPUTransferBuffer(s->gpu, s->vert_up, true);
    memcpy(p, s->verts, vert_bytes);
    memcpy((char *)p + vert_bytes, s->label_verts, label_bytes);
    memcpy((char *)p + vert_bytes + label_bytes, s->face_verts, face_bytes);
    memcpy((char *)p + vert_bytes + label_bytes + face_bytes, s->glass, glass_bytes);
    SDL_UnmapGPUTransferBuffer(s->gpu, s->vert_up);
  }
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
  SDL_GPUTextureTransferInfo src = { s->panel_up, 0, (Uint32)s->panel_w, (Uint32)s->panel_h };
  SDL_GPUTextureRegion dst = { 0 };
  dst.texture = s->panel; dst.w = (Uint32)s->panel_w; dst.h = (Uint32)s->panel_h; dst.d = 1;
  SDL_UploadToGPUTexture(cp, &src, &dst, true);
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
  if (all_bytes) {
    SDL_GPUTransferBufferLocation vsrc = { s->vert_up, 0 };
    SDL_GPUBufferRegion vdst = { s->verts_gpu, 0, (Uint32)all_bytes };
    SDL_UploadToGPUBuffer(cp, &vsrc, &vdst, true);
  }
  SDL_EndGPUCopyPass(cp);
}

void scene_draw(Scene *s, SDL_GPUCommandBuffer *cb, SDL_GPUTexture *target, SDL_GPUTexture *depth, int w, int h, Mat4 view, Mat4 proj) {
  SDL_GPUColorTargetInfo ct = { 0 };
  ct.texture = target; ct.load_op = SDL_GPU_LOADOP_CLEAR; ct.store_op = SDL_GPU_STOREOP_STORE;
  ct.clear_color.r = 0.004f; ct.clear_color.g = 0.004f; ct.clear_color.b = 0.008f; ct.clear_color.a = 1;   /* nearly black, as FEZ is */
  SDL_GPUDepthStencilTargetInfo dt = { 0 };
  dt.texture = depth; dt.clear_depth = 1; dt.load_op = SDL_GPU_LOADOP_CLEAR; dt.store_op = SDL_GPU_STOREOP_DONT_CARE;
  dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE; dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE; dt.cycle = true;
  SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cb, &ct, 1, &dt);
  if (s->nverts > 0 || s->nlabels || s->face || s->nglass) {
    SDL_BindGPUGraphicsPipeline(rp, s->pipe);
    SDL_GPUViewport vp = { 0, 0, (float)w, (float)h, 0, 1 };
    SDL_SetGPUViewport(rp, &vp);
    SDL_GPUBufferBinding vb = { s->verts_gpu, 0 };
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    Mat4 vp_mat = mat_mul(view, proj);
    SDL_PushGPUVertexUniformData(cb, 0, &vp_mat, sizeof vp_mat);
    int first = 0;
    if (s->panel_on) {                                             /* the panel's 6 vertices, with the FEZ picture */
      SDL_GPUTextureSamplerBinding tb = { s->panel, s->sampler };
      SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
      SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0);
      first = 6;
    }
    if (s->nverts > first) {                                       /* everything else, plain colours */
      SDL_GPUTextureSamplerBinding tb = { s->white, s->sampler };
      SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
      SDL_DrawGPUPrimitives(rp, (Uint32)(s->nverts - first), 1, (Uint32)first, 0);
    }
    for (int i = 0; i < s->nlabels; i++) {                         /* each plate's six, after the list */
      SDL_GPUTextureSamplerBinding tb = { s->label_tex[i], s->sampler };
      SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
      SDL_DrawGPUPrimitives(rp, 6, 1, (Uint32)(s->nverts + 6 * i), 0);
    }
    if (s->face) {                                                 /* the faceplate's six, after the plates */
      SDL_GPUTextureSamplerBinding tb = { s->face_tex, s->sampler };
      SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
      SDL_DrawGPUPrimitives(rp, 6, 1, (Uint32)(s->nverts + 6 * s->nlabels), 0);
    }
    if (s->nglass) {                                               /* the see-through triangles, last, blended */
      SDL_BindGPUGraphicsPipeline(rp, s->glass_pipe);
      SDL_GPUTextureSamplerBinding tb = { s->white, s->sampler };
      SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
      SDL_DrawGPUPrimitives(rp, (Uint32)s->nglass, 1, (Uint32)(s->nverts + 6 * s->nlabels + (s->face ? 6 : 0)), 0);
    }
  }
  SDL_EndGPURenderPass(rp);
}
