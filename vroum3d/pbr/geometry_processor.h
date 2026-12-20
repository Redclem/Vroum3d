#ifndef VROUM3D_PBR_GEOMETRY_PROCESSOR_H_INCLUDED
#define VROUM3D_PBR_GEOMETRY_PROCESSOR_H_INCLUDED

#include "../math/mat.hpp"
#include "../math/vec.hpp"
#include "geometry_types.hpp"

#include <cstdint>
#include <meshoptimizer.h>
#include <vector>

namespace Vroum3d::Pbr
{

// Set to false to compile out all meshoptimizer analysis & std::cout stats reporting with zero runtime overhead
inline constexpr bool c_enable_geometry_opt_stats = true;

/** @brief Configuration flags and parameters for GeometryProcessor::process(). */
struct GeometryProcessConfig
{
  bool apply_transforms = true;

  // Attribute generation passes
  bool generate_missing_normals = true;
  bool flat_normals = false;
  bool generate_missing_tangents = true;

  // Zero-pipeline-change meshoptimizer passes
  bool weld_vertices = true;
  bool filter_triangles = true;
  bool optimize_vertex_cache = true;
  bool optimize_overdraw = true;
  float overdraw_threshold = 1.05f;
  bool optimize_vertex_fetch = true;

  // Runtime toggle for std::cout stats output (effective only when c_enable_geometry_opt_stats is true)
  bool log_optimization_stats = true;

  // Future LoD generation pass
  bool generate_lods = false;
  uint32_t max_lods = 4;
  float lod_target_error = 1e-2f;
  float lod_ratio_per_level = 0.5f;

  // Meshlet & Nanite-style Cluster LoD DAG pass
  bool generate_meshlets = true;
  bool generate_cluster_dag = true;
  bool simplify_permissive = true;
  uint32_t max_meshlet_vertices = 64;
  uint32_t max_meshlet_triangles = 124;
  float meshlet_cone_weight = 0.25f;
  uint32_t dag_group_size = 4;
  uint32_t max_dag_levels = 16;
};

struct MeshMetrics
{
  uint64_t vertex_count = 0;
  uint64_t triangle_count = 0;
  uint64_t vertices_transformed = 0;
  uint64_t bytes_fetched = 0;
  uint64_t pixels_covered = 0;
  uint64_t pixels_shaded = 0;

  float acmr() const { return triangle_count ? static_cast<float>(vertices_transformed) / static_cast<float>(triangle_count) : 0.0f; }

  float atvr() const { return vertex_count ? static_cast<float>(vertices_transformed) / static_cast<float>(vertex_count) : 0.0f; }

  float overfetch() const
  {
    const uint64_t vb_bytes = vertex_count * sizeof(PackedVertex);
    return vb_bytes ? static_cast<float>(bytes_fetched) / static_cast<float>(vb_bytes) : 0.0f;
  }

  float overdraw() const { return pixels_covered ? static_cast<float>(pixels_shaded) / static_cast<float>(pixels_covered) : 0.0f; }

  void accumulate(const MeshMetrics &other)
  {
    vertex_count += other.vertex_count;
    triangle_count += other.triangle_count;
    vertices_transformed += other.vertices_transformed;
    bytes_fetched += other.bytes_fetched;
    pixels_covered += other.pixels_covered;
    pixels_shaded += other.pixels_shaded;
  }
};

struct GeometryOptimizationStats
{
  MeshMetrics before;
  MeshMetrics after;

  void accumulate(const GeometryOptimizationStats &other)
  {
    before.accumulate(other.before);
    after.accumulate(other.after);
  }
};

struct ShadowIndexStats
{
  uint64_t triangle_count = 0;
  uint64_t base_unique_vertices = 0;
  uint64_t shadow_unique_vertices = 0;
  uint64_t base_vertices_transformed = 0;
  uint64_t shadow_vertices_transformed = 0;

  float base_acmr() const { return triangle_count ? static_cast<float>(base_vertices_transformed) / static_cast<float>(triangle_count) : 0.0f; }

  float shadow_acmr() const { return triangle_count ? static_cast<float>(shadow_vertices_transformed) / static_cast<float>(triangle_count) : 0.0f; }

  void accumulate(const ShadowIndexStats &other)
  {
    triangle_count += other.triangle_count;
    base_unique_vertices += other.base_unique_vertices;
    shadow_unique_vertices += other.shadow_unique_vertices;
    base_vertices_transformed += other.base_vertices_transformed;
    shadow_vertices_transformed += other.shadow_vertices_transformed;
  }
};

struct MeshletStats
{
  uint64_t meshlet_count = 0;
  uint64_t leaf_meshlets = 0;
  uint64_t root_meshlets = 0;
  uint64_t total_vertices = 0;
  uint64_t total_triangles = 0;
  uint64_t cullable_cones = 0;
  uint32_t max_lod_level = 0;

  float avg_vertices() const { return meshlet_count ? static_cast<float>(total_vertices) / static_cast<float>(meshlet_count) : 0.0f; }

  float avg_triangles() const { return meshlet_count ? static_cast<float>(total_triangles) / static_cast<float>(meshlet_count) : 0.0f; }

  float cullable_pct() const { return meshlet_count ? static_cast<float>(cullable_cones) * 100.0f / static_cast<float>(meshlet_count) : 0.0f; }

  void accumulate(const MeshletStats &other)
  {
    meshlet_count += other.meshlet_count;
    leaf_meshlets += other.leaf_meshlets;
    root_meshlets += other.root_meshlets;
    total_vertices += other.total_vertices;
    total_triangles += other.total_triangles;
    cullable_cones += other.cullable_cones;
    max_lod_level = std::max(max_lod_level, other.max_lod_level);
  }
};

class GeometryProcessor {
public:
  using vec2 = Vroum3d::Math::vec2;
  using vec3 = Vroum3d::Math::vec3;
  using vec4 = Vroum3d::Math::vec4;
  using mat3 = Vroum3d::Math::mat3;
  using mat4 = Vroum3d::Math::mat4;
  using index_t = geometry_index_t;

  struct LodRange
  {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    float error = 0.0f;
    uint32_t first_meshlet = 0;
    uint32_t meshlet_count = 0;
  };

  struct Cluster
  {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    uint32_t vertex_count = 0;
    uint32_t lod_level = 0;

    vec3 cull_center = vec3(0.0f);
    float cull_radius = 0.0f;
    vec3 cone_apex = vec3(0.0f);
    vec3 cone_axis = vec3(0.0f);
    float cone_cutoff = 1.0f;

    vec3 lod_center = vec3(0.0f);
    float lod_radius = 0.0f;
    float lod_error = 0.0f;

    vec3 parent_center = vec3(0.0f);
    float parent_radius = 0.0f;
    float parent_error = std::numeric_limits<float>::max();
  };

  using AABB = Vroum3d::Math::AABB;

  // Raw float-precision SoA stream accessors for population by asset loaders
  std::vector<vec3> &positions() { return m_positions; }

  const std::vector<vec3> &positions() const { return m_positions; }

  std::vector<vec3> &normals() { return m_normals; }

  const std::vector<vec3> &normals() const { return m_normals; }

  std::vector<vec4> &tangents() { return m_tangents; }

  const std::vector<vec4> &tangents() const { return m_tangents; }

  std::vector<vec2> &uvs() { return m_uvs; }

  const std::vector<vec2> &uvs() const { return m_uvs; }

  std::vector<index_t> &indices() { return m_indices; }

  const std::vector<index_t> &indices() const { return m_indices; }

  std::vector<SkinVertex> &skin_vertices() { return m_skin_vertices; }

  const std::vector<SkinVertex> &skin_vertices() const { return m_skin_vertices; }

  std::vector<std::vector<MorphDelta>> &morph_targets() { return m_morph_targets; }

  const std::vector<std::vector<MorphDelta>> &morph_targets() const { return m_morph_targets; }

  /**
   * @brief Run all enabled geometry processing passes in canonical order.
   * @param transform Mesh-to-world transform (applied only when config.apply_transforms is true and !is_dynamic()).
   * @param normal_transform Normal matrix corresponding to @p transform.
   * @param config Processing and meshlet/LoD configuration.
   */
  void process(const mat4 &transform, const mat3 &normal_transform, const GeometryProcessConfig &config = {});

  /** @brief Return the processed vertex count. */
  uint32_t vertex_count() const { return static_cast<uint32_t>(m_positions.size()); }

  /** @brief Return the index count for the specified LoD level. */
  uint32_t index_count(uint32_t lod = 0) const;

  /** @brief Return the total index count across all LoDs. */
  uint32_t total_index_count() const { return static_cast<uint32_t>(m_indices.size()); }

  /** @brief Return true if per-vertex normals are present. */
  bool has_normals() const { return !m_normals.empty(); }

  /** @brief Return true if per-vertex tangents are present. */
  bool has_tangents() const { return !m_tangents.empty(); }

  /** @brief Return true if texture coordinates are present. */
  bool has_uvs() const { return !m_uvs.empty(); }

  /** @brief Return true if skeletal skinning weights/joints are present. */
  bool has_skinning() const { return !m_skin_vertices.empty(); }

  /** @brief Return true if morph target deltas are present. */
  bool has_morphs() const { return !m_morph_targets.empty(); }

  /** @brief Return true if the primitive has skinning or morph targets. */
  bool is_dynamic() const { return has_skinning() || has_morphs(); }

  /** @brief Return the number of morph targets on this primitive. */
  uint32_t morph_target_count() const { return static_cast<uint32_t>(m_morph_targets.size()); }

  /** @brief Return the local-space AABB computed during process(). */
  const AABB &aabb() const { return m_aabb; }

  /** @brief Return meshoptimizer before/after metrics. */
  const GeometryOptimizationStats &optimization_stats() const { return m_opt_stats; }

  /** @brief Return meshlet and cluster DAG statistics. */
  const MeshletStats &meshlet_stats() const { return m_meshlet_stats; }

  /** @brief Print vertex/triangle optimization metrics to stdout. */
  static void print_optimization_stats(const GeometryOptimizationStats &stats, const char* label = "Geometry", std::size_t primitive_count = 1);

  /** @brief Print shadow index deduplication metrics to stdout. */
  static void print_shadow_index_stats(const ShadowIndexStats &stats, const char* label = "Shadow indices", std::size_t primitive_count = 1);

  /** @brief Print meshlet and DAG cluster metrics to stdout. */
  static void print_meshlet_stats(const MeshletStats &stats, const char* label = "Meshlets", std::size_t primitive_count = 1);

  const std::vector<LodRange> &lods() const { return m_lods; }

  const std::vector<meshopt_Meshlet> &meshlets() const { return m_meshlets; }

  const std::vector<uint32_t> &meshlet_vertices() const { return m_meshlet_vertices; }

  const std::vector<uint8_t> &meshlet_triangles() const { return m_meshlet_triangles; }

  const std::vector<meshopt_Bounds> &meshlet_bounds() const { return m_meshlet_bounds; }

  const std::vector<Cluster> &clusters() const { return m_clusters; }

  const std::vector<index_t> &cluster_indices() const { return m_cluster_indices; }

  uint32_t cluster_count() const { return static_cast<uint32_t>(m_clusters.size()); }

  uint32_t cluster_index_count() const { return static_cast<uint32_t>(m_cluster_indices.size()); }

  /** @brief Pack processed vertices into interleaved PackedVertex structs at @p dst. */
  void pack_interleaved_vertices(PackedVertex* dst) const;

  /** @brief Copy vertex positions into @p dst. */
  void export_positions(vec3* dst) const;

  /** @brief Copy indices for @p lod into @p dst, adding @p vertex_offset to each index. */
  void export_indices(index_t* dst, uint32_t vertex_offset = 0, uint32_t lod = 0) const;

  /** @brief Generate and export position-only (or UV-preserving) shadow indices into @p dst. */
  void export_shadow_indices(index_t* dst, bool preserve_uvs = false, uint32_t lod = 0, ShadowIndexStats* stats_out = nullptr) const;

  /** @brief Export packed VertexAttributes (UV, normal, tangent) into @p dst. */
  void export_vertex_attributes(VertexAttributes* dst) const;

  /** @brief Export cluster-local triangle index buffer into @p dst. */
  void export_cluster_indices(index_t* dst) const;

  /** @brief Export GpuCluster descriptors into @p dst with global buffer offsets and IDs. */
  void export_gpu_clusters(GpuCluster* dst, uint32_t base_index_offset, uint32_t base_vertex_offset, uint32_t instance_id, uint32_t alpha_mode,
                           uint32_t first_cluster_id) const;

  /** @brief Copy remapped SkinVertex entries into @p dst. */
  void export_skin_vertices(SkinVertex* dst) const;

  /** @brief Copy remapped MorphDelta arrays (target-major) into @p dst. */
  void export_morph_deltas(MorphDelta* dst) const;

  /** @brief Clear all CPU buffers and reset AABB and optimization statistics. */
  void clear();

  /** @brief Release CPU vertex/index/cluster vectors while keeping metadata. */
  void release_cpu_buffers();

private:
  /** @brief Generate sequential indices when the input primitive is non-indexed. */
  void pass_normalize_indices();
  /** @brief Bake @p transform and @p normal_transform into vertex positions, normals, and tangents. */
  void pass_apply_transforms(const mat4 &transform, const mat3 &normal_transform);
  /** @brief Compute local-space AABB from current positions. */
  void pass_compute_aabb();

  // Attribute generation & optimization passes
  /** @brief Generate smooth or flat per-vertex normals. */
  void pass_generate_normals(bool flat_normals);
  /** @brief Generate MikkTSpace tangents on unindexed corners and re-weld streams. */
  void pass_generate_tangents();
  void pass_weld_vertices();
  void pass_filter_triangles();
  void pass_optimize_mesh(const GeometryProcessConfig &config);

  // Extension hooks for upcoming processing passes
  void pass_generate_lods(const GeometryProcessConfig &config);
  void pass_build_meshlets(const GeometryProcessConfig &config);

  void apply_vertex_remap(const unsigned int* remap, std::size_t unique_vertices, const index_t* src_indices, std::size_t index_count);
  void gather_dynamic_corners(std::size_t n_corners);
  void weld_streams(const index_t* src_indices, std::size_t index_count);
  MeshMetrics analyze_metrics() const;

  std::vector<vec3> m_positions;
  std::vector<vec3> m_normals;
  std::vector<vec4> m_tangents;
  std::vector<vec2> m_uvs;
  std::vector<index_t> m_indices;
  std::vector<SkinVertex> m_skin_vertices;
  std::vector<std::vector<MorphDelta>> m_morph_targets;

  AABB m_aabb;
  GeometryOptimizationStats m_opt_stats;
  MeshletStats m_meshlet_stats;

  std::vector<LodRange> m_lods;
  std::vector<meshopt_Meshlet> m_meshlets;
  std::vector<uint32_t> m_meshlet_vertices;
  std::vector<uint8_t> m_meshlet_triangles;
  std::vector<meshopt_Bounds> m_meshlet_bounds;

  std::vector<Cluster> m_clusters;
  std::vector<index_t> m_cluster_indices;
};

} // namespace Vroum3d::Pbr

#endif
