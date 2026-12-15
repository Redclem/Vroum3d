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

layout(set = 3, binding = 2, scalar) buffer readonly u_deformed_vertex_buffer
{
  PackedVertex deformed_vertices[];
};

layout(set = 0, binding = 0) uniform Uniform
{
  mat4 transform;
} uni;

layout(set = 0, binding = 4, scalar) buffer readonly u_visible_draws
{
  VisibleDraw visible_draws[];
};

vec4 unpack_a2b10g10r10_snorm(uint p)
{
  float x = clamp(float(bitfieldExtract(int(p), 0, 10)) / 511.0, -1.0, 1.0);
  float y = clamp(float(bitfieldExtract(int(p), 10, 10)) / 511.0, -1.0, 1.0);
  float z = clamp(float(bitfieldExtract(int(p), 20, 10)) / 511.0, -1.0, 1.0);
  float w = (bitfieldExtract(int(p), 30, 2) >= 0) ? 1.0 : -1.0;
  return vec4(x, y, z, w);
}

void main()
{
  VisibleDraw vd = visible_draws[gl_InstanceIndex];
  uint inst_id = vd.instance_id;
  InstanceInfo inst = instances[inst_id];

  vec3 pos = i_pos;
  vec2 uv = i_uv;
  vec3 nrm = i_nrm.xyz;
  vec4 tan = i_tan;

  if(inst.deformed_vertex_offset != 0xFFFFFFFFu)
  {
    PackedVertex dv = deformed_vertices[inst.deformed_vertex_offset + (uint(gl_VertexIndex) - inst.rest_vertex_offset)];
    pos = dv.pos;
    uv = dv.uv;
    nrm = unpack_a2b10g10r10_snorm(dv.normal).xyz;
    tan = unpack_a2b10g10r10_snorm(dv.tangent);
  }

  vec4 world_pos = inst.transform * vec4(pos, 1.0);

  o_pos = world_pos.xyz;
  gl_Position = uni.transform * world_pos;

  o_uv = uv;
  o_nrm = normalize(inst.normal_transform * nrm);
  o_tan = vec4(normalize(mat3(inst.transform) * tan.xyz), tan.w);
  o_matid = inst.material_id;
  o_cluster_id = vd.cluster_id;
  o_lod_level = vd.lod_level;
}
