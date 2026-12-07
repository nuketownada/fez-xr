// The sky's colour in one direction, from an equirectangular picture: its width is all the way round (the middle is straight
// ahead, -z), its height from straight up to straight down.
#version 450
layout(location = 0) in vec3 way;
layout(location = 0) out vec4 out_colour;
layout(set = 2, binding = 0) uniform sampler2D sky;
layout(set = 3, binding = 0) uniform Light { float light; };     // how bright, 1 is as the picture is

const float PI = 3.14159265;

void main() {
  vec3 d = normalize(way);
  float v = acos(clamp(d.y, -1.0, 1.0)) / PI;
  float u = atan(d.x, -d.z) / (2.0 * PI) + 0.5;
  // Behind you u jumps from 1 to 0, and the GPU would take that for a whole picture squeezed into one pixel and draw a blurred
  // line. The same u counted from half a turn on (-0.5 to 0.5) is smooth there, so use whichever changes less.
  float other = fract(u + 0.5) - 0.5;
  vec2 dx = vec2(abs(dFdx(u)) < abs(dFdx(other)) ? dFdx(u) : dFdx(other), dFdx(v));
  vec2 dy = vec2(abs(dFdy(u)) < abs(dFdy(other)) ? dFdy(u) : dFdy(other), dFdy(v));
  out_colour = vec4(textureGrad(sky, vec2(u, v), dx, dy).rgb * light, 1.0);
}
