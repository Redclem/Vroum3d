
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_scalar_block_layout : require

struct MaterialInfo
{
  vec4 color;
  int normal_tex, color_tex, mr_tex;
  int normal_samp, color_samp, mr_samp;
  float metallic, roughness;
  int alpha_mode;
  float alpha_cutoff;
};

struct Light
{
  mat4 transform;
  vec3 position_direction;
  uint is_point;
  vec3 power;
  float texel_size;
  float znear, zfar;
};

struct InstanceInfo
{
  mat4 transform;
  mat3 normal_transform;
  uint material_id;
};

struct GpuCluster
{
  vec3 cull_center;
  float cull_radius;

  vec3 cone_apex;
  float lod_error;

  vec3 cone_axis;
  float cone_cutoff;

  vec3 lod_center;
  float lod_radius;

  vec3 parent_center;
  float parent_radius;

  float parent_error;
  uint first_index;
  uint index_count;
  uint vertex_offset;

  uint instance_id;
  uint alpha_mode;
  uint lod_level;
  uint cluster_id;
};

struct VisibleDraw
{
  uint instance_id;
  uint cluster_id;
  uint lod_level;
};

struct ClusterInstancePair
{
  uint cluster_id;
  uint instance_id;
};
