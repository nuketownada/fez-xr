/* The little vector and matrix maths the VR scene needs. Plain functions on small structs; nothing clever.

   Matrices follow the convention of SDL's own XR example (test/testgpu_spinning_cube_xr.c, zlib licence), which this was
   written from: 16 floats, and mat_mul(a, b) means "a, then b". So a point goes through model, then view, then
   projection as mat_mul(mat_mul(model, view), proj), and the shader multiplies `mvp * position`. */
#ifndef FEZXR_VMATH_H
#define FEZXR_VMATH_H

#include <math.h>

typedef struct { float x, y, z; } V3;
typedef struct { float x, y, z, w; } Quat;
typedef struct { float m[16]; } Mat4;

static inline V3 v3(float x, float y, float z) { V3 r = { x, y, z }; return r; }
static inline V3 v3_add(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 v3_sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 v3_scale(V3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline float v3_dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float v3_len(V3 a) { return sqrtf(v3_dot(a, a)); }

static inline Mat4 mat_mul(Mat4 a, Mat4 b) {
  Mat4 r;
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++) {
      float sum = 0;
      for (int k = 0; k < 4; k++) sum += a.m[i * 4 + k] * b.m[k * 4 + j];
      r.m[i * 4 + j] = sum;
    }
  return r;
}

/* The view matrix for an eye (or any camera) at `pos` turned by the unit quaternion `q`: the inverse of where it is. */
static inline Mat4 mat_view(V3 pos, Quat q) {
  float x = q.x, y = q.y, z = q.z, w = q.w;
  V3 right = v3(1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y));   /* the camera's own axes, in the world */
  V3 up    = v3(2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x));
  V3 fwd   = v3(2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y));
  Mat4 r = {{ right.x, up.x, fwd.x, 0,  right.y, up.y, fwd.y, 0,  right.z, up.z, fwd.z, 0,
              -v3_dot(right, pos), -v3_dot(up, pos), -v3_dot(fwd, pos), 1 }};
  return r;
}

/* The projection for an eye's field of view: four angles in radians (left and down negative), as OpenXR gives them.
   Depth runs 0 (near) to 1 (far), as SDL's GPU API wants. */
static inline Mat4 mat_projection(float left, float right, float up, float down, float near_z, float far_z) {
  float tl = tanf(left), tr = tanf(right), tu = tanf(up), td = tanf(down);
  float w = tr - tl, h = tu - td;
  Mat4 r = {{ 2 / w, 0, 0, 0,
              0, 2 / h, 0, 0,
              (tr + tl) / w, (tu + td) / h, -far_z / (far_z - near_z), -1,
              0, 0, -(far_z * near_z) / (far_z - near_z), 0 }};
  return r;
}

/* A view matrix for a camera at `pos` looking at `target`, upright (for test pictures aimed at one part of the scene). */
static inline Mat4 mat_look(V3 pos, V3 target) {
  V3 back = v3_sub(pos, target);                                 /* the camera looks down its own -z */
  back = v3_scale(back, 1 / v3_len(back));
  V3 right = v3(back.z, 0, -back.x);                             /* up x back, level */
  right = v3_scale(right, 1 / v3_len(right));
  V3 up = v3(back.y * right.z - back.z * right.y, back.z * right.x - back.x * right.z, back.x * right.y - back.y * right.x);
  Mat4 r = {{ right.x, up.x, back.x, 0,  right.y, up.y, back.y, 0,  right.z, up.z, back.z, 0,
              -v3_dot(right, pos), -v3_dot(up, pos), -v3_dot(back, pos), 1 }};
  return r;
}

/* Quaternions turn things. q_mul(a, b) turns by b, then by a; q_conj undoes a unit quaternion's turn. */
static inline Quat q_mul(Quat a, Quat b) {
  Quat r = { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
             a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
             a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
             a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
  return r;
}
static inline Quat q_conj(Quat q) { Quat r = { -q.x, -q.y, -q.z, q.w }; return r; }

/* A point turned by a unit quaternion (for the controllers' axes). */
static inline V3 quat_rotate(Quat q, V3 v) {
  V3 u = v3(q.x, q.y, q.z);
  V3 t = v3_scale(v3(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x), 2);   /* t = 2 (u x v) */
  V3 c = v3(u.y * t.z - u.z * t.y, u.z * t.x - u.x * t.z, u.x * t.y - u.y * t.x);               /* u x t */
  return v3_add(v3_add(v, v3_scale(t, q.w)), c);                                                 /* v + w t + u x t */
}

#endif
