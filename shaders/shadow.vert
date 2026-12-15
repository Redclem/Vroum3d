
#version 450

#extension GL_GOOGLE_cpp_style_line_directive : require
#extension GL_GOOGLE_include_directive : require

#include "pbr_structs.glsl"

layout(location = 0) in vec3 i_pos;


layout(push_constant) uniform PC{
  uint u_light;
  uint u_face;
};

layout(set = 0, binding = 0, scalar) buffer readonly u_light_buffer
{
  uint n_lights;
  vec3 u_ambient;
  Light u_lights[];
};

layout(set = 1, binding = 0, scalar) buffer readonly u_instance_buffer
{
  InstanceInfo instances[];
};

layout(set = 1, binding = 1, scalar) buffer readonly u_material_buffer
{
  MaterialInfo materials[];
};

layout(set = 1, binding = 2, scalar) buffer readonly u_deformed_vertex_buffer
{
  PackedVertex deformed_vertices[];
};

void main()
{
  InstanceInfo inst = instances[gl_InstanceIndex];
  vec3 pos = i_pos;
  if(inst.deformed_vertex_offset != 0xFFFFFFFFu)
  {
    pos = deformed_vertices[inst.deformed_vertex_offset + (uint(gl_VertexIndex) - inst.rest_vertex_offset)].pos;
  }
  vec4 world_pos = inst.transform * vec4(pos, 1.0);

  if(u_lights[u_light].is_point != 0)
  {
    vec3 d = world_pos.xyz - u_lights[u_light].position_direction;

    // (sc, tc, ma) from the Vulkan cube map face table. ma is SIGNED here,
    // so geometry behind the face gets w < 0 and is clipped correctly.
    float sc, tc, ma;
    switch (u_face) {      // multiview: switch (gl_ViewIndex)
        case 0:  sc = -d.z; tc = -d.y; ma =  d.x; break;  // +X
        case 1:  sc =  d.z; tc = -d.y; ma = -d.x; break;  // -X
        case 2:  sc =  d.x; tc =  d.z; ma =  d.y; break;  // +Y
        case 3:  sc =  d.x; tc = -d.z; ma = -d.y; break;  // -Y
        case 4:  sc =  d.x; tc = -d.y; ma =  d.z; break;  // +Z
        default: sc = -d.x; tc = -d.y; ma = -d.z; break;  // -Z
    }

    // 90° FOV, aspect 1: x_ndc = sc/ma, y_ndc = tc/ma, so w = ma.
    // Perspective depth for [near, far] -> [0, 1] after divide by w:
    //   z_clip = f*(ma - n)/(f - n)   ->   z_ndc = f*(ma - n) / ((f - n)*ma)
    float zc = u_lights[u_light].zfar * (ma - u_lights[u_light].znear) / (u_lights[u_light].zfar - u_lights[u_light].znear);

    gl_Position = vec4(sc, tc, zc, ma);
  }
  else
  {
    vec3 pos = vec3(u_lights[u_light].transform * world_pos);

    gl_Position = vec4(pos.xy * 2.0 - 1.0, pos.z, 1.0);
  }
}
