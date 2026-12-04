// Every triangle in the scene: a position in the world, a place on a texture and a colour (linear, not sRGB).
// SDL's GPU API puts a vertex shader's uniform buffers in descriptor set 1.
#version 450
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_colour;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 colour;
layout(set = 1, binding = 0) uniform Camera { mat4 view_proj; };

void main() {
  gl_Position = view_proj * vec4(in_pos, 1.0);
  uv = in_uv;
  colour = in_colour;
}
