// The sky: a cube round the eye, drawn before everything else. Only which way each corner lies matters, not how far: the
// fragment shader looks the picture up by direction. `turn` is the eye's view and projection without its place in the room, so
// leaning does not bring the sky nearer. The corners are made here from the vertex's number, so there is no vertex buffer.
#version 450
layout(location = 0) out vec3 way;
layout(set = 1, binding = 0) uniform Camera { mat4 turn; };

// two triangles for each of the six faces, as corners numbered by their bits (1: x, 2: y, 4: z)
const int CORNER[36] = int[36](0, 1, 2, 1, 3, 2,  4, 6, 5, 5, 6, 7,  0, 2, 4, 2, 6, 4,  1, 5, 3, 3, 5, 7,  0, 4, 1, 1, 4, 5,  2, 3, 6, 3, 7, 6);

void main() {
  int c = CORNER[gl_VertexIndex];
  way = vec3((c & 1) != 0 ? 1.0 : -1.0, (c & 2) != 0 ? 1.0 : -1.0, (c & 4) != 0 ? 1.0 : -1.0);
  gl_Position = turn * vec4(way, 1.0);
  gl_Position.z = 0.5 * gl_Position.w;     // any depth between near and far: it is neither tested nor written
}
