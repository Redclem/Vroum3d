#ifndef VROUM3D_GEOMETRY_TYPES_HPP_INCLUDED
#define VROUM3D_GEOMETRY_TYPES_HPP_INCLUDED

#include "../math/geometry.h"
#include "../math/vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace Vroum3d::Pbr
{

/** @brief Interleaved GPU vertex format (28 bytes) with A2B10G10R10_SNORM packed normal and tangent. */
struct PackedVertex
{
  using vec2 = Vroum3d::Math::vec2;
  using vec3 = Vroum3d::Math::vec3;
  using PackedVector = Vroum3d::Math::PackedVector;
  using normal_t = PackedVector;
  using tangent_t = PackedVector;

  vec3 pos;
  vec2 uv;
  normal_t normal;
  tangent_t tangent;
};

static_assert(sizeof(PackedVertex) == sizeof(Vroum3d::Math::vec3) + sizeof(Vroum3d::Math::vec2) + 8);

// Used to interpolate props in ray tracing
struct VertexAttributes
{
  using vec2 = Vroum3d::Math::vec2;
  using vec3 = Vroum3d::Math::vec3;
  using normal_t = PackedVertex::normal_t;
  using tangent_t = PackedVertex::tangent_t;

  vec2 uv;
  normal_t normal;
  tangent_t tangent;
};

struct PrimitiveInfo
{
  uint32_t index_ofs;
  uint32_t material;
};

struct SceneStats
{
  uint32_t n_vertex = 0;
  uint32_t n_index = 0;
};

using geometry_index_t = std::uint32_t;

/** @brief 112-byte (7 x vec4) GPU cluster descriptor, identical layout under GLSL std430 and scalar. */
struct GpuCluster
{
  Vroum3d::Math::vec3 cull_center;
  float cull_radius = 0.0f;

  Vroum3d::Math::vec3 cone_apex;
  float lod_error = 0.0f;

  Vroum3d::Math::vec3 cone_axis;
  float cone_cutoff = 1.0f; // >= 1.0 disables backface cone culling

  Vroum3d::Math::vec3 lod_center;
  float lod_radius = 0.0f;

  Vroum3d::Math::vec3 parent_center;
  float parent_radius = 0.0f;

  float parent_error = std::numeric_limits<float>::max();
  uint32_t first_index = 0;   // offset into global cluster index buffer
  uint32_t index_count = 0;   // triangle_count * 3
  uint32_t vertex_offset = 0; // base vertex in global vertex buffer

  uint32_t instance_id = 0; // index into InstanceInfo[]
  uint32_t alpha_mode = 0;  // 0 = opaque, 1 = mask, 2 = blend
  uint32_t lod_level = 0;   // 0 = leaf, 1+ = coarser DAG levels
  uint32_t cluster_id = 0;  // global cluster ID (for debug visualization)
};

static_assert(sizeof(GpuCluster) == 112);

/** @brief Indirection entry pairing a GPU cluster with a scene primitive instance for compute culling. */
struct ClusterInstancePair
{
  uint32_t cluster_id = 0;
  uint32_t instance_id = 0;
};

static_assert(sizeof(ClusterInstancePair) == 8);

/** @brief Per-vertex skeletal skinning weights and up to 4 joint indices. */
struct SkinVertex
{
  std::array<uint32_t, 4> joints{0, 0, 0, 0};
  Vroum3d::Math::vec4 weights{0.0f, 0.0f, 0.0f, 0.0f};
};

static_assert(sizeof(SkinVertex) == 32);

/** @brief Per-vertex morph target delta (position, normal, tangent) stored in GLSL scalar layout. */
struct MorphDelta
{
  Vroum3d::Math::vec3 pos{0.0f, 0.0f, 0.0f};
  Vroum3d::Math::vec3 normal{0.0f, 0.0f, 0.0f};
  Vroum3d::Math::vec3 tangent{0.0f, 0.0f, 0.0f};
};

static_assert(sizeof(MorphDelta) == 36);

} // namespace Vroum3d::Pbr

#endif
