
#version 450

#extension GL_GOOGLE_cpp_style_line_directive : require
#extension GL_GOOGLE_include_directive : require

#include "pbr_structs.glsl"

#define normalOffsetScale 2

#define M_PI 3.14159265358979323846

layout(location = 0) in vec2 i_uv;
layout(location = 1) flat in uint i_matid;


layout(set = 0, binding = 0, scalar) buffer readonly u_light_buffer
{
  uint n_lights;
  vec3 u_ambient;
  Light u_lights[];
};

layout(set = 1, binding = 0) uniform sampler u_samplers[];
layout(set = 2, binding = 0) uniform texture2D u_textures[];

layout(push_constant) uniform PC{
  uint u_instance;
};

layout(set = 3, binding = 0, scalar) buffer readonly u_instance_buffer
{
  InstanceInfo instances[];
};

layout(set = 3, binding = 1, scalar) buffer readonly u_material_buffer
{
  MaterialInfo materials[];
};

vec4 get_color()
{
  vec4 baseColor = materials[i_matid].color;

  int color_tex = materials[i_matid].color_tex;
  if(color_tex >= 0)
    baseColor *= texture(sampler2D(u_textures[color_tex], u_samplers[materials[i_matid].color_samp]), i_uv);

  return baseColor;
}

float ign(vec2 px)
{
  return fract(52.9829189 * fract(dot(px, vec2(0.06711056, 0.00583715))));
}

void main()
{
  vec4 baseColor = get_color();
  int alpha_mode = materials[i_matid].alpha_mode;
  if(alpha_mode == 1)
  {
    if(baseColor.a < materials[i_matid].alpha_cutoff) discard;
  }
  else if(alpha_mode == 2)
  {
    if(baseColor.a <= ign(gl_FragCoord.xy)) discard;
  }
}
