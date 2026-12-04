// The texture's colour times the vertex colour: the desk panel is its picture times white, a coloured box is a white
// texture times its colour. SDL's GPU API puts a fragment shader's samplers in descriptor set 2.
#version 450
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 colour;
layout(location = 0) out vec4 out_colour;
layout(set = 2, binding = 0) uniform sampler2D tex;

void main() {
  out_colour = texture(tex, uv) * colour;
}
