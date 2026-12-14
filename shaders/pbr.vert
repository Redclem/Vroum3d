#version 450

#extension GL_GOOGLE_cpp_style_line_directive : require
#extension GL_GOOGLE_include_directive : require

#include "pbr_structs.glsl"

layout(location = 0) in vec3 i_pos;
layout(location = 1) in vec2 i_uv;
layout(location = 2) in vec4 i_nrm;
layout(location = 3) in vec4 i_tan;

layout(location = 0) out vec3 o_pos;
layout(location = 1) out vec2 o_uv;
layout(location = 2) out vec3 o_nrm;
layout(location = 3) out vec4 o_tan;
layout(location = 4) flat out uint o_matid;
layout(location = 5) flat out uint o_cluster_id;
layout(location = 6) flat out uint o_lod_level;


layout(set = 3, binding = 0, scalar) buffer readonly u_instance_buffer
{
  InstanceInfo instances[];
};

layout(set = 3, binding = 1, scalar) buffer readonly u_material_buffer
{
  MaterialInfo materials[];
};

layout(set = 0, binding = 0) uniform Uniform
{
  mat4 transform;
} uni;

layout(set = 0, binding = 4, scalar) buffer readonly u_visible_draws
{
  VisibleDraw visible_draws[];
};

void main()
{
  VisibleDraw vd = visible_draws[gl_InstanceIndex];
  uint inst_id = vd.instance_id;

  vec4 world_pos = instances[inst_id].transform * vec4(i_pos, 1.0);

  o_pos = world_pos.xyz;
  gl_Position = uni.transform * world_pos;

  o_uv = i_uv;
  o_nrm = normalize(instances[inst_id].normal_transform * i_nrm.xyz);
  o_tan = vec4(normalize(mat3(instances[inst_id].transform) * i_tan.xyz), i_tan.w);
  o_matid = instances[inst_id].material_id;
  o_cluster_id = vd.cluster_id;
  o_lod_level = vd.lod_level;
}
