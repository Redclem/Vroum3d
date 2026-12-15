#include "geometry_processor.h"

#include "mikktspace.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <stdexcept>

using namespace Vroum3d::Pbr;

namespace
{

using vec2 = Vroum3d::Math::vec2;
using vec3 = Vroum3d::Math::vec3;
using vec4 = Vroum3d::Math::vec4;
using PackedVector = Vroum3d::Math::PackedVector;

constexpr unsigned int c_vcache_analysis_size = 16;

float canonicalize_zero(float v) { return v == 0.0f ? 0.0f : v; }

vec3 canonicalize_zero(const vec3 &v) { return vec3(canonicalize_zero(v.x), canonicalize_zero(v.y), canonicalize_zero(v.z)); }

vec4 canonicalize_zero(const vec4 &v) { return vec4(canonicalize_zero(v.x), canonicalize_zero(v.y), canonicalize_zero(v.z), canonicalize_zero(v.w)); }

float determinant3(const Vroum3d::Math::mat3 &m)
{
  return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
         m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

vec3 safe_normalize(const vec3 &v, const vec3 &fallback = vec3(0.0f, 0.0f, 0.0f))
{
  float len = v.norm();
  return len > 1e-12f ? canonicalize_zero(v / len) : fallback;
}

template<typename T>
std::vector<T> gather_corners(const std::vector<T> &src, const std::vector<GeometryProcessor::index_t> &indices, std::size_t n_corners)
{
  std::vector<T> out;
  if(src.empty()) return out;

  out.resize(n_corners);
  for(std::size_t i = 0; i != n_corners; ++i) { out[i] = src[indices[i]]; }
  return out;
}

struct MikkContextData
{
  const std::vector<vec3>* positions;
  const std::vector<vec3>* normals;
  const std::vector<vec2>* uvs;
  const std::vector<GeometryProcessor::index_t>* indices;
  std::vector<vec4>* out_tangents;
  int n_faces;
};

int mikk_get_num_faces(const SMikkTSpaceContext* ctx) { return static_cast<const MikkContextData*>(ctx->m_pUserData)->n_faces; }

int mikk_get_num_vertices_of_face(const SMikkTSpaceContext*, const int) { return 3; }

void mikk_get_position(const SMikkTSpaceContext* ctx, float fvPosOut[], const int iFace, const int iVert)
{
  const auto* ud = static_cast<const MikkContextData*>(ctx->m_pUserData);
  const auto idx = (*ud->indices)[static_cast<std::size_t>(iFace) * 3 + iVert];
  const auto &p = (*ud->positions)[idx];
  fvPosOut[0] = p.x;
  fvPosOut[1] = p.y;
  fvPosOut[2] = p.z;
}

void mikk_get_normal(const SMikkTSpaceContext* ctx, float fvNormOut[], const int iFace, const int iVert)
{
  const auto* ud = static_cast<const MikkContextData*>(ctx->m_pUserData);
  const auto idx = (*ud->indices)[static_cast<std::size_t>(iFace) * 3 + iVert];
  const auto &n = (*ud->normals)[idx];
  fvNormOut[0] = n.x;
  fvNormOut[1] = n.y;
  fvNormOut[2] = n.z;
}

void mikk_get_texcoord(const SMikkTSpaceContext* ctx, float fvTexcOut[], const int iFace, const int iVert)
{
  const auto* ud = static_cast<const MikkContextData*>(ctx->m_pUserData);
  const auto idx = (*ud->indices)[static_cast<std::size_t>(iFace) * 3 + iVert];
  const auto &uv = (*ud->uvs)[idx];
  fvTexcOut[0] = uv.x;
  fvTexcOut[1] = uv.y;
}

void mikk_set_tspace_basic(const SMikkTSpaceContext* ctx, const float fvTangent[], const float fSign, const int iFace, const int iVert)
{
  auto* ud = static_cast<MikkContextData*>(ctx->m_pUserData);
  const std::size_t corner = static_cast<std::size_t>(iFace) * 3 + iVert;

  vec3 t(fvTangent[0], fvTangent[1], fvTangent[2]);
  if(t.norm() > 1e-12f)
  {
    t = safe_normalize(t, vec3(1.0f, 0.0f, 0.0f));
  }
  else
  {
    const auto &n = (*ud->normals)[(*ud->indices)[corner]];
    vec3 up = std::abs(n.y) < 0.99f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f);
    t = safe_normalize(Vroum3d::Math::cross(up, n), vec3(1.0f, 0.0f, 0.0f));
  }

  const float sign = (fSign < 0.0f) ? -1.0f : 1.0f;
  (*ud->out_tangents)[corner] = canonicalize_zero(vec4(t.x, t.y, t.z, sign));
}

} // namespace

void GeometryProcessor::process(const mat4 &transform, const mat3 &normal_transform, const GeometryProcessConfig &config)
{
  m_opt_stats = {};
  m_meshlet_stats = {};

  pass_normalize_indices();

  const bool apply_tx = config.apply_transforms && !is_dynamic();
  if(apply_tx) { pass_apply_transforms(transform, normal_transform); }

  pass_compute_aabb(transform, apply_tx);

  const bool need_tangents = config.generate_missing_tangents && m_tangents.empty() && !m_uvs.empty();

  if((config.generate_missing_normals || need_tangents) && m_normals.empty()) { pass_generate_normals(config.flat_normals); }

  bool already_welded = false;
  if(need_tangents && !m_normals.empty())
  {
    pass_generate_tangents();
    already_welded = true;
  }

  if constexpr(c_enable_geometry_opt_stats) { m_opt_stats.before = analyze_metrics(); }

  if(config.weld_vertices && !already_welded) { pass_weld_vertices(); }

  if(config.filter_triangles) { pass_filter_triangles(); }

  if(config.generate_lods) { pass_generate_lods(config); }
  else
  {
    m_lods.clear();
    m_lods.push_back(LodRange{0, static_cast<uint32_t>(m_indices.size()), 0.0f, 0, 0});
  }

  if(config.optimize_vertex_cache || config.optimize_overdraw || config.optimize_vertex_fetch) { pass_optimize_mesh(config); }

  if constexpr(c_enable_geometry_opt_stats) { m_opt_stats.after = analyze_metrics(); }

  if(config.generate_meshlets) { pass_build_meshlets(config); }
}

uint32_t GeometryProcessor::index_count(uint32_t lod) const
{
  if(lod < m_lods.size()) { return m_lods[lod].index_count; }
  return lod == 0 ? static_cast<uint32_t>(m_indices.size()) : 0;
}

void GeometryProcessor::pass_normalize_indices()
{
  if(m_indices.empty() && !m_positions.empty())
  {
    m_indices.resize(m_positions.size());
    std::iota(m_indices.begin(), m_indices.end(), 0u);
  }
}

void GeometryProcessor::pass_apply_transforms(const mat4 &transform, const mat3 &normal_transform)
{
  const mat3 linear(transform);
  const bool flip_handedness = determinant3(linear) < 0.0f;

  for(auto &pos: m_positions) { pos = transform * vec4(pos.x, pos.y, pos.z, 1.0f); }

  for(auto &nrm: m_normals) { nrm = safe_normalize(normal_transform * nrm); }

  for(auto &tan: m_tangents)
  {
    vec3 t = safe_normalize(linear * vec3(tan.x, tan.y, tan.z));
    float w = flip_handedness ? -tan.w : tan.w;
    tan = canonicalize_zero(vec4(t.x, t.y, t.z, w));
  }

  if(flip_handedness)
  {
    for(std::size_t i = 0; i + 2 < m_indices.size(); i += 3) { std::swap(m_indices[i + 1], m_indices[i + 2]); }
  }
}

void GeometryProcessor::pass_compute_aabb(const mat4 &transform, bool transforms_applied)
{
  m_aabb = AABB();

  if(transforms_applied)
  {
    for(const auto &pos: m_positions) { m_aabb.merge_in(pos); }
  }
  else
  {
    for(const auto &pos: m_positions) { m_aabb.merge_in(vec3(transform * vec4(pos.x, pos.y, pos.z, 1.0f))); }
  }
}

void GeometryProcessor::apply_vertex_remap(const unsigned int* remap, std::size_t unique_vertices, const index_t* src_indices, std::size_t index_count)
{
  const std::size_t src_vertex_count = m_positions.size();

  std::vector<vec3> new_positions(unique_vertices);
  meshopt_remapVertexBuffer(new_positions.data(), m_positions.data(), src_vertex_count, sizeof(vec3), remap);
  m_positions = std::move(new_positions);

  if(m_normals.size() == src_vertex_count)
  {
    std::vector<vec3> new_normals(unique_vertices);
    meshopt_remapVertexBuffer(new_normals.data(), m_normals.data(), src_vertex_count, sizeof(vec3), remap);
    m_normals = std::move(new_normals);
  }

  if(m_tangents.size() == src_vertex_count)
  {
    std::vector<vec4> new_tangents(unique_vertices);
    meshopt_remapVertexBuffer(new_tangents.data(), m_tangents.data(), src_vertex_count, sizeof(vec4), remap);
    m_tangents = std::move(new_tangents);
  }

  if(m_uvs.size() == src_vertex_count)
  {
    std::vector<vec2> new_uvs(unique_vertices);
    meshopt_remapVertexBuffer(new_uvs.data(), m_uvs.data(), src_vertex_count, sizeof(vec2), remap);
    m_uvs = std::move(new_uvs);
  }

  if(m_skin_vertices.size() == src_vertex_count)
  {
    std::vector<SkinVertex> new_skin(unique_vertices);
    meshopt_remapVertexBuffer(new_skin.data(), m_skin_vertices.data(), src_vertex_count, sizeof(SkinVertex), remap);
    m_skin_vertices = std::move(new_skin);
  }

  for(auto &morph: m_morph_targets)
  {
    if(morph.size() == src_vertex_count)
    {
      std::vector<MorphDelta> new_morph(unique_vertices);
      meshopt_remapVertexBuffer(new_morph.data(), morph.data(), src_vertex_count, sizeof(MorphDelta), remap);
      morph = std::move(new_morph);
    }
  }

  std::vector<index_t> new_indices(index_count);
  meshopt_remapIndexBuffer(new_indices.data(), src_indices, index_count, remap);
  m_indices = std::move(new_indices);
}

void GeometryProcessor::gather_dynamic_corners(std::size_t n_corners)
{
  const std::size_t src_vertex_count = m_positions.size();
  if(m_skin_vertices.size() == src_vertex_count)
    m_skin_vertices = gather_corners(m_skin_vertices, m_indices, n_corners);
  for(auto &morph: m_morph_targets)
  {
    if(morph.size() == src_vertex_count)
      morph = gather_corners(morph, m_indices, n_corners);
  }
}

void GeometryProcessor::weld_streams(const index_t* src_indices, std::size_t index_count)
{
  const std::size_t src_vertex_count = m_positions.size();
  if(src_vertex_count == 0 || index_count == 0) return;

  std::vector<meshopt_Stream> streams;
  streams.reserve(5 + m_morph_targets.size());

  streams.push_back({m_positions.data(), sizeof(vec3), sizeof(vec3)});
  if(m_normals.size() == src_vertex_count) streams.push_back({m_normals.data(), sizeof(vec3), sizeof(vec3)});
  if(m_tangents.size() == src_vertex_count) streams.push_back({m_tangents.data(), sizeof(vec4), sizeof(vec4)});
  if(m_uvs.size() == src_vertex_count) streams.push_back({m_uvs.data(), sizeof(vec2), sizeof(vec2)});
  if(m_skin_vertices.size() == src_vertex_count) streams.push_back({m_skin_vertices.data(), sizeof(SkinVertex), sizeof(SkinVertex)});
  for(const auto &morph: m_morph_targets)
  {
    if(morph.size() == src_vertex_count) streams.push_back({morph.data(), sizeof(MorphDelta), sizeof(MorphDelta)});
  }

  std::vector<unsigned int> remap(src_vertex_count);
  const std::size_t unique_vertices =
    meshopt_generateVertexRemapMulti(remap.data(), src_indices, index_count, src_vertex_count, streams.data(), streams.size());

  apply_vertex_remap(remap.data(), unique_vertices, src_indices, index_count);
}

void GeometryProcessor::pass_weld_vertices()
{
  if(m_positions.empty() || m_indices.empty()) return;
  weld_streams(m_indices.data(), m_indices.size());
}

void GeometryProcessor::pass_filter_triangles()
{
  const std::size_t tri_index_count = (m_indices.size() / 3) * 3;
  if(m_positions.empty() || tri_index_count == 0) return;

  std::vector<index_t> filtered(tri_index_count);
  const std::size_t kept_indices =
    meshopt_filterIndexBuffer(filtered.data(), m_indices.data(), tri_index_count, m_positions.data(), m_positions.size(), sizeof(vec3), sizeof(vec3));

  filtered.resize(kept_indices);
  m_indices = std::move(filtered);
}

void GeometryProcessor::pass_generate_normals(bool flat_normals)
{
  if(m_positions.empty()) return;

  const std::size_t n_faces = m_indices.size() / 3;
  if(n_faces == 0)
  {
    m_normals.assign(m_positions.size(), vec3(0.0f, 0.0f, 1.0f));
    return;
  }

  if(!flat_normals)
  {
    m_normals.assign(m_positions.size(), vec3(0.0f, 0.0f, 0.0f));

    for(std::size_t f = 0; f != n_faces; ++f)
    {
      const index_t i0 = m_indices[f * 3 + 0];
      const index_t i1 = m_indices[f * 3 + 1];
      const index_t i2 = m_indices[f * 3 + 2];

      const vec3 face_n = Vroum3d::Math::cross(m_positions[i1] - m_positions[i0], m_positions[i2] - m_positions[i0]);
      m_normals[i0] += face_n;
      m_normals[i1] += face_n;
      m_normals[i2] += face_n;
    }

    for(auto &n: m_normals) { n = safe_normalize(n, vec3(0.0f, 0.0f, 1.0f)); }
  }
  else
  {
    const std::size_t n_corners = n_faces * 3;

    auto unindexed_positions = gather_corners(m_positions, m_indices, n_corners);
    auto unindexed_tangents = gather_corners(m_tangents, m_indices, n_corners);
    auto unindexed_uvs = gather_corners(m_uvs, m_indices, n_corners);

    std::vector<vec3> unindexed_normals(n_corners);
    for(std::size_t f = 0; f != n_faces; ++f)
    {
      const vec3 &p0 = unindexed_positions[f * 3 + 0];
      const vec3 &p1 = unindexed_positions[f * 3 + 1];
      const vec3 &p2 = unindexed_positions[f * 3 + 2];

      const vec3 face_n = safe_normalize(Vroum3d::Math::cross(p1 - p0, p2 - p0), vec3(0.0f, 0.0f, 1.0f));
      unindexed_normals[f * 3 + 0] = face_n;
      unindexed_normals[f * 3 + 1] = face_n;
      unindexed_normals[f * 3 + 2] = face_n;
    }

    gather_dynamic_corners(n_corners);
    m_positions = std::move(unindexed_positions);
    m_normals = std::move(unindexed_normals);
    m_tangents = std::move(unindexed_tangents);
    m_uvs = std::move(unindexed_uvs);

    weld_streams(nullptr, n_corners);
  }
}

void GeometryProcessor::pass_generate_tangents()
{
  const std::size_t n_faces = m_indices.size() / 3;
  if(m_positions.empty() || m_normals.size() != m_positions.size() || m_uvs.size() != m_positions.size() || n_faces == 0) return;

  const std::size_t n_corners = n_faces * 3;
  std::vector<vec4> corner_tangents(n_corners, vec4(1.0f, 0.0f, 0.0f, 1.0f));

  SMikkTSpaceInterface iface{};
  iface.m_getNumFaces = mikk_get_num_faces;
  iface.m_getNumVerticesOfFace = mikk_get_num_vertices_of_face;
  iface.m_getPosition = mikk_get_position;
  iface.m_getNormal = mikk_get_normal;
  iface.m_getTexCoord = mikk_get_texcoord;
  iface.m_setTSpaceBasic = mikk_set_tspace_basic;

  MikkContextData user_data{&m_positions, &m_normals, &m_uvs, &m_indices, &corner_tangents, static_cast<int>(n_faces)};

  SMikkTSpaceContext ctx{};
  ctx.m_pInterface = &iface;
  ctx.m_pUserData = &user_data;

  if(!genTangSpaceDefault(&ctx)) { throw std::runtime_error("GeometryProcessor: MikkTSpace tangent generation failed"); }

  // MikkTSpace returns unindexed per-corner tangents; expand streams and re-index via meshoptimizer
  // so vertices with split tangent frames / handedness seams are preserved without overwriting.
  gather_dynamic_corners(n_corners);
  m_positions = gather_corners(m_positions, m_indices, n_corners);
  m_normals = gather_corners(m_normals, m_indices, n_corners);
  m_uvs = gather_corners(m_uvs, m_indices, n_corners);
  m_tangents = std::move(corner_tangents);

  weld_streams(nullptr, n_corners);
}

void GeometryProcessor::pass_optimize_mesh(const GeometryProcessConfig &config)
{
  if(m_positions.empty() || m_indices.size() < 3) return;

  const std::size_t vertex_count = m_positions.size();

  // Overdraw optimization requires vertex-cache-optimized indices as input
  const bool run_vcache = config.optimize_vertex_cache || config.optimize_overdraw;

  for(const auto &lod: m_lods)
  {
    const std::size_t tri_index_count = (static_cast<std::size_t>(lod.index_count) / 3) * 3;
    if(tri_index_count == 0) continue;

    index_t* lod_indices = m_indices.data() + lod.first_index;

    if(run_vcache) { meshopt_optimizeVertexCache(lod_indices, lod_indices, tri_index_count, vertex_count); }

    if(config.optimize_overdraw)
    {
      std::vector<index_t> tmp(tri_index_count);
      meshopt_optimizeOverdraw(tmp.data(), lod_indices, tri_index_count, &m_positions[0].x, vertex_count, sizeof(vec3), config.overdraw_threshold);
      std::memcpy(lod_indices, tmp.data(), tri_index_count * sizeof(index_t));
    }
  }

  if(config.optimize_vertex_fetch)
  {
    std::vector<unsigned int> remap(vertex_count);
    const std::size_t unique_vertices = meshopt_optimizeVertexFetchRemap(remap.data(), m_indices.data(), m_indices.size(), vertex_count);
    apply_vertex_remap(remap.data(), unique_vertices, m_indices.data(), m_indices.size());
  }
}

void GeometryProcessor::pass_generate_lods(const GeometryProcessConfig &)
{ throw std::logic_error("GeometryProcessor::pass_generate_lods is not yet implemented"); }

void GeometryProcessor::pass_build_meshlets(const GeometryProcessConfig &config)
{
  m_meshlets.clear();
  m_meshlet_vertices.clear();
  m_meshlet_triangles.clear();
  m_meshlet_bounds.clear();
  m_clusters.clear();
  m_cluster_indices.clear();
  m_meshlet_stats = {};

  const std::size_t vcount = m_positions.size();
  const std::size_t base_tri_index_count = (m_indices.size() / 3) * 3;
  if(vcount == 0 || base_tri_index_count == 0) return;

  const std::size_t max_verts = std::clamp<std::size_t>(config.max_meshlet_vertices, 3, 256);
  const std::size_t max_tris = std::clamp<std::size_t>(config.max_meshlet_triangles, 1, 512);

  // Helper: split an index buffer into optimized meshlets and append them as Clusters
  auto append_meshlets = [&](const index_t* src_indices, std::size_t tri_index_count, uint32_t lod_level, float lod_error, const vec3* group_lod_center,
                             float group_lod_radius, std::vector<uint32_t> &out_cluster_ids) {
    if(tri_index_count < 3) return;

    const std::size_t max_meshlets = meshopt_buildMeshletsBound(tri_index_count, max_verts, max_tris);
    std::vector<meshopt_Meshlet> local_meshlets(max_meshlets);
    std::vector<unsigned int> local_vertices(tri_index_count);
    std::vector<unsigned char> local_triangles(tri_index_count);

    const std::size_t meshlet_count = meshopt_buildMeshlets(local_meshlets.data(), local_vertices.data(), local_triangles.data(), src_indices, tri_index_count,
                                                            &m_positions[0].x, vcount, sizeof(vec3), max_verts, max_tris, config.meshlet_cone_weight);

    local_meshlets.resize(meshlet_count);
    if(meshlet_count == 0) return;

    const auto &last = local_meshlets.back();
    local_vertices.resize(last.vertex_offset + last.vertex_count);
    local_triangles.resize(last.triangle_offset + last.triangle_count * 3);

    const uint32_t base_v_ofs = static_cast<uint32_t>(m_meshlet_vertices.size());
    const uint32_t base_t_ofs = static_cast<uint32_t>(m_meshlet_triangles.size());

    m_meshlets.reserve(m_meshlets.size() + meshlet_count);
    m_meshlet_bounds.reserve(m_meshlet_bounds.size() + meshlet_count);
    m_clusters.reserve(m_clusters.size() + meshlet_count);
    m_cluster_indices.reserve(m_cluster_indices.size() + tri_index_count);

    for(const auto &m: local_meshlets)
    {
      meshopt_optimizeMeshlet(&local_vertices[m.vertex_offset], &local_triangles[m.triangle_offset], m.triangle_count, m.vertex_count);

      const meshopt_Bounds bounds =
        meshopt_computeMeshletBounds(&local_vertices[m.vertex_offset], &local_triangles[m.triangle_offset], m.triangle_count, &m_positions[0].x, vcount, sizeof(vec3));

      const uint32_t cluster_first_index = static_cast<uint32_t>(m_cluster_indices.size());
      const uint32_t cluster_index_count = m.triangle_count * 3;
      for(uint32_t k = 0; k != cluster_index_count; ++k)
      {
        const uint8_t local_v = local_triangles[m.triangle_offset + k];
        m_cluster_indices.push_back(local_vertices[m.vertex_offset + local_v]);
      }

      meshopt_Meshlet stored_m = m;
      stored_m.vertex_offset += base_v_ofs;
      stored_m.triangle_offset += base_t_ofs;
      m_meshlets.push_back(stored_m);
      m_meshlet_bounds.push_back(bounds);

      Cluster c{};
      c.first_index = cluster_first_index;
      c.index_count = cluster_index_count;
      c.vertex_count = m.vertex_count;
      c.lod_level = lod_level;

      c.cull_center = vec3(bounds.center[0], bounds.center[1], bounds.center[2]);
      c.cull_radius = bounds.radius;
      c.cone_apex = vec3(bounds.cone_apex[0], bounds.cone_apex[1], bounds.cone_apex[2]);
      c.cone_axis = vec3(bounds.cone_axis[0], bounds.cone_axis[1], bounds.cone_axis[2]);
      c.cone_cutoff = bounds.cone_cutoff;

      // For leaves, lod_sphere == tight cull_sphere; for DAG parents, lod_sphere == enclosing child group sphere
      c.lod_center = group_lod_center ? *group_lod_center : c.cull_center;
      c.lod_radius = group_lod_center ? group_lod_radius : c.cull_radius;
      c.lod_error = lod_error;

      c.parent_center = c.lod_center;
      c.parent_radius = c.lod_radius;
      c.parent_error = std::numeric_limits<float>::max();

      out_cluster_ids.push_back(static_cast<uint32_t>(m_clusters.size()));
      m_clusters.push_back(c);
    }

    m_meshlet_vertices.insert(m_meshlet_vertices.end(), local_vertices.begin(), local_vertices.end());
    m_meshlet_triangles.insert(m_meshlet_triangles.end(), local_triangles.begin(), local_triangles.end());
  };

  // Level 0 (leaves) from LOD 0 base mesh
  const uint32_t base_start = m_lods.empty() ? 0u : m_lods[0].first_index;
  const std::size_t base_count = m_lods.empty() ? base_tri_index_count : (static_cast<std::size_t>(m_lods[0].index_count) / 3) * 3;

  std::vector<uint32_t> current_level;
  append_meshlets(m_indices.data() + base_start, base_count, 0, 0.0f, nullptr, 0.0f, current_level);

  if(!m_lods.empty())
  {
    m_lods[0].first_meshlet = 0;
    m_lods[0].meshlet_count = static_cast<uint32_t>(current_level.size());
  }

  // Stage 3: Nanite-style bottom-up Cluster LoD DAG (skip for dynamic skinned/morphed meshes)
  if(config.generate_cluster_dag && !is_dynamic() && current_level.size() > 1)
  {
    // Position remap collapses UV/normal seams so partitioning & boundary locking see true geometric adjacency
    std::vector<unsigned int> pos_remap(vcount);
    meshopt_generatePositionRemap(pos_remap.data(), &m_positions[0].x, vcount, sizeof(vec3));

    // Optional attribute buffer for attribute-aware simplification (normals + UVs)
    const bool use_normals = m_normals.size() == vcount;
    const bool use_uvs = m_uvs.size() == vcount;
    const std::size_t attr_floats = (use_normals ? 3u : 0u) + (use_uvs ? 2u : 0u);

    std::vector<float> packed_attrs;
    std::array<float, 5> attr_weights{};
    if(attr_floats > 0)
    {
      packed_attrs.resize(vcount * attr_floats);
      std::size_t w_idx = 0;
      if(use_normals)
      {
        attr_weights[w_idx++] = 0.5f;
        attr_weights[w_idx++] = 0.5f;
        attr_weights[w_idx++] = 0.5f;
      }
      if(use_uvs)
      {
        attr_weights[w_idx++] = 0.25f;
        attr_weights[w_idx++] = 0.25f;
      }

      for(std::size_t v = 0; v != vcount; ++v)
      {
        float* dst = packed_attrs.data() + v * attr_floats;
        std::size_t f = 0;
        if(use_normals)
        {
          dst[f++] = m_normals[v].x;
          dst[f++] = m_normals[v].y;
          dst[f++] = m_normals[v].z;
        }
        if(use_uvs)
        {
          dst[f++] = m_uvs[v].x;
          dst[f++] = m_uvs[v].y;
        }
      }
    }

    const std::size_t target_group_size = std::max<std::size_t>(config.dag_group_size, 2);
    unsigned int simp_options = meshopt_SimplifyLockBorder | meshopt_SimplifySparse | meshopt_SimplifyErrorAbsolute;
    if(config.simplify_permissive) { simp_options |= meshopt_SimplifyPermissive; }

    std::vector<int32_t> pos_owner_group(vcount);
    std::vector<unsigned char> vertex_lock(vcount);

    for(uint32_t level = 1; level < config.max_dag_levels && current_level.size() > 1; ++level)
    {
      const std::size_t n_cur = current_level.size();

      // Partition current-level clusters into compact sibling groups using position-remapped indices
      std::vector<unsigned int> part_indices;
      std::vector<unsigned int> part_counts(n_cur);
      std::size_t total_cur_indices = 0;
      for(std::size_t i = 0; i != n_cur; ++i)
      {
        part_counts[i] = m_clusters[current_level[i]].index_count;
        total_cur_indices += part_counts[i];
      }
      part_indices.reserve(total_cur_indices);

      for(std::size_t i = 0; i != n_cur; ++i)
      {
        const auto &c = m_clusters[current_level[i]];
        for(uint32_t k = 0; k != c.index_count; ++k) { part_indices.push_back(pos_remap[m_cluster_indices[c.first_index + k]]); }
      }

      std::vector<unsigned int> cluster_part(n_cur);
      const std::size_t n_groups = meshopt_partitionClusters(cluster_part.data(), part_indices.data(), part_indices.size(), part_counts.data(), n_cur,
                                                             &m_positions[0].x, vcount, sizeof(vec3), target_group_size);

      std::vector<std::vector<uint32_t>> groups(n_groups);
      for(std::size_t i = 0; i != n_cur; ++i) { groups[cluster_part[i]].push_back(current_level[i]); }

      // Mark every 3D position shared across >= 2 groups so group boundaries stay 100% crack-free
      std::fill(pos_owner_group.begin(), pos_owner_group.end(), -1);
      for(std::size_t g = 0; g != n_groups; ++g)
      {
        const int32_t gid = static_cast<int32_t>(g);
        for(uint32_t cid: groups[g])
        {
          const auto &c = m_clusters[cid];
          for(uint32_t k = 0; k != c.index_count; ++k)
          {
            const unsigned int p = pos_remap[m_cluster_indices[c.first_index + k]];
            if(pos_owner_group[p] == -1)
              pos_owner_group[p] = gid;
            else if(pos_owner_group[p] != gid)
              pos_owner_group[p] = -2; // shared across multiple groups -> lock!
          }
        }
      }

      for(std::size_t v = 0; v != vcount; ++v) { vertex_lock[v] = (pos_owner_group[pos_remap[v]] == -2) ? meshopt_SimplifyVertex_Lock : 0; }

      std::vector<uint32_t> next_level;
      std::vector<index_t> group_indices;
      std::vector<index_t> simplified_indices;
      std::vector<vec3> child_centers;
      std::vector<float> child_radii;

      for(std::size_t g = 0; g != n_groups; ++g)
      {
        const auto &grp = groups[g];
        if(grp.empty()) continue;

        group_indices.clear();
        child_centers.clear();
        child_radii.clear();
        float max_child_error = 0.0f;

        for(uint32_t cid: grp)
        {
          const auto &c = m_clusters[cid];
          group_indices.insert(group_indices.end(), m_cluster_indices.begin() + c.first_index, m_cluster_indices.begin() + c.first_index + c.index_count);
          child_centers.push_back(c.lod_center);
          child_radii.push_back(c.lod_radius);
          max_child_error = std::max(max_child_error, c.lod_error);
        }

        const std::size_t group_tris = group_indices.size() / 3;
        if(group_tris < 2) continue;

        // Target ~50% triangle reduction per DAG level
        const std::size_t target_tris = std::max<std::size_t>(group_tris / 2, 1);
        const std::size_t target_indices = target_tris * 3;

        simplified_indices.resize(group_indices.size());
        float simp_error = 0.0f;
        std::size_t out_indices = 0;

        if(attr_floats > 0)
        {
          out_indices = meshopt_simplifyWithAttributes(simplified_indices.data(), group_indices.data(), group_indices.size(), &m_positions[0].x, vcount, sizeof(vec3),
                                                       packed_attrs.data(), attr_floats * sizeof(float), attr_weights.data(), attr_floats, vertex_lock.data(),
                                                       target_indices, 1e10f, simp_options, &simp_error);
        }
        else
        {
          out_indices = meshopt_simplifyWithAttributes(simplified_indices.data(), group_indices.data(), group_indices.size(), &m_positions[0].x, vcount, sizeof(vec3),
                                                       nullptr, 0, nullptr, 0, vertex_lock.data(), target_indices, 1e10f, simp_options, &simp_error);
        }

        const std::size_t out_tris = out_indices / 3;
        // If simplification stalled (>= 85% of input tris) or collapsed completely, keep these children as DAG roots
        if(out_tris == 0 || out_tris * 100 >= group_tris * 85) continue;

        // Compute enclosing bounding sphere over all children's lod_spheres for strict monotonicity
        const meshopt_Bounds merged = meshopt_computeSphereBounds(&child_centers[0].x, child_centers.size(), sizeof(vec3), child_radii.data(), sizeof(float));
        const vec3 group_center(merged.center[0], merged.center[1], merged.center[2]);
        float group_radius = merged.radius;
        for(std::size_t i = 0; i != child_centers.size(); ++i)
        {
          group_radius = std::max(group_radius, (child_centers[i] - group_center).norm() + child_radii[i]);
        }

        // Guarantee monotonic error >= every child's error
        const float group_error = std::max(max_child_error, simp_error);

        // Emit parent meshlets for this group
        const std::size_t prev_next_count = next_level.size();
        append_meshlets(simplified_indices.data(), out_tris * 3, level, group_error, &group_center, group_radius, next_level);

        if(next_level.size() > prev_next_count)
        {
          // Stamp identical (parent_error, parent_sphere) onto every child in this group
          for(uint32_t cid: grp)
          {
            auto &child = m_clusters[cid];
            child.parent_center = group_center;
            child.parent_radius = group_radius;
            child.parent_error = group_error;
          }
        }
      }

      if(next_level.empty()) break;
      current_level = std::move(next_level);
    }
  }

  if constexpr(c_enable_geometry_opt_stats)
  {
    for(const auto &c: m_clusters)
    {
      m_meshlet_stats.meshlet_count += 1;
      if(c.lod_level == 0) m_meshlet_stats.leaf_meshlets += 1;
      if(c.parent_error == std::numeric_limits<float>::max()) m_meshlet_stats.root_meshlets += 1;
      m_meshlet_stats.total_vertices += c.vertex_count;
      m_meshlet_stats.total_triangles += c.index_count / 3;
      if(c.cone_cutoff < 1.0f) m_meshlet_stats.cullable_cones += 1;
      m_meshlet_stats.max_lod_level = std::max(m_meshlet_stats.max_lod_level, c.lod_level);
    }
  }
}

MeshMetrics GeometryProcessor::analyze_metrics() const
{
  MeshMetrics metrics{};
  const std::size_t vcount = m_positions.size();
  const std::size_t tri_index_count = (m_indices.size() / 3) * 3;

  metrics.vertex_count = vcount;
  metrics.triangle_count = tri_index_count / 3;

  if(vcount == 0 || tri_index_count == 0) return metrics;

  const auto vc = meshopt_analyzeVertexCache(m_indices.data(), tri_index_count, vcount, c_vcache_analysis_size, 0, 0);
  const auto vf = meshopt_analyzeVertexFetch(m_indices.data(), tri_index_count, vcount, sizeof(PackedVertex));
  const auto od = meshopt_analyzeOverdraw(m_indices.data(), tri_index_count, &m_positions[0].x, vcount, sizeof(vec3));

  metrics.vertices_transformed = vc.vertices_transformed;
  metrics.bytes_fetched = vf.bytes_fetched;
  metrics.pixels_covered = od.pixels_covered;
  metrics.pixels_shaded = od.pixels_shaded;

  return metrics;
}

void GeometryProcessor::print_optimization_stats(const GeometryOptimizationStats &stats, const char* label, std::size_t primitive_count)
{
  if constexpr(!c_enable_geometry_opt_stats)
  {
    (void)stats;
    (void)label;
    (void)primitive_count;
    return;
  }
  else
  {
    const auto &b = stats.before;
    const auto &a = stats.after;

    auto pct_delta = [](uint64_t before_val, uint64_t after_val) -> double {
      if(before_val == 0) return 0.0;
      return (static_cast<double>(after_val) - static_cast<double>(before_val)) * 100.0 / static_cast<double>(before_val);
    };

    const auto prev_flags = std::cout.flags();
    const auto prev_prec = std::cout.precision();

    std::cout << "[GeometryProcessor] Optimization stats (" << (label ? label : "Geometry") << ", " << primitive_count << " prims):\n"
              << std::fixed << std::setprecision(1) << "  Vertices  : " << b.vertex_count << " -> " << a.vertex_count << " (" << std::showpos
              << pct_delta(b.vertex_count, a.vertex_count) << std::noshowpos << "%)\n"
              << "  Triangles : " << b.triangle_count << " -> " << a.triangle_count << " (" << std::showpos
              << pct_delta(b.triangle_count, a.triangle_count) << std::noshowpos << "%)\n"
              << std::setprecision(3) << "  ACMR      : " << b.acmr() << " -> " << a.acmr() << "\n"
              << "  ATVR      : " << b.atvr() << " -> " << a.atvr() << "\n"
              << "  Overdraw  : " << b.overdraw() << " -> " << a.overdraw() << "\n"
              << "  Overfetch : " << b.overfetch() << " -> " << a.overfetch() << "\n";

    std::cout.flags(prev_flags);
    std::cout.precision(prev_prec);
  }
}

void GeometryProcessor::print_shadow_index_stats(const ShadowIndexStats &stats, const char* label, std::size_t primitive_count)
{
  if constexpr(!c_enable_geometry_opt_stats)
  {
    (void)stats;
    (void)label;
    (void)primitive_count;
    return;
  }
  else
  {
    auto pct_delta = [](uint64_t before_val, uint64_t after_val) -> double {
      if(before_val == 0) return 0.0;
      return (static_cast<double>(after_val) - static_cast<double>(before_val)) * 100.0 / static_cast<double>(before_val);
    };

    const auto prev_flags = std::cout.flags();
    const auto prev_prec = std::cout.precision();

    std::cout << "[GeometryProcessor] Shadow index stats (" << (label ? label : "Shadow indices") << ", " << primitive_count << " prims):\n"
              << std::fixed << std::setprecision(1) << "  Unique verts ref'd : " << stats.base_unique_vertices << " -> " << stats.shadow_unique_vertices << " ("
              << std::showpos << pct_delta(stats.base_unique_vertices, stats.shadow_unique_vertices) << std::noshowpos << "%)\n"
              << "  VS invocations     : " << stats.base_vertices_transformed << " -> " << stats.shadow_vertices_transformed << " (" << std::showpos
              << pct_delta(stats.base_vertices_transformed, stats.shadow_vertices_transformed) << std::noshowpos << "%)\n"
              << std::setprecision(3) << "  Shadow ACMR        : " << stats.base_acmr() << " -> " << stats.shadow_acmr() << "\n";

    std::cout.flags(prev_flags);
    std::cout.precision(prev_prec);
  }
}

void GeometryProcessor::print_meshlet_stats(const MeshletStats &stats, const char* label, std::size_t primitive_count)
{
  if constexpr(!c_enable_geometry_opt_stats)
  {
    (void)stats;
    (void)label;
    (void)primitive_count;
    return;
  }
  else
  {
    const auto prev_flags = std::cout.flags();
    const auto prev_prec = std::cout.precision();

    std::cout << "[GeometryProcessor] Meshlet DAG stats (" << (label ? label : "Meshlets") << ", " << primitive_count << " prims):\n"
              << std::fixed << std::setprecision(1) << "  DAG clusters   : " << stats.meshlet_count << " (leaves: " << stats.leaf_meshlets
              << ", roots: " << stats.root_meshlets << ", levels: " << (stats.meshlet_count ? stats.max_lod_level + 1 : 0) << ")\n"
              << "  Avg verts/mlet : " << stats.avg_vertices() << "\n"
              << "  Avg tris/mlet  : " << stats.avg_triangles() << "\n"
              << "  Cullable cones : " << stats.cullable_cones << " / " << stats.meshlet_count << " (" << stats.cullable_pct() << "%)\n";

    std::cout.flags(prev_flags);
    std::cout.precision(prev_prec);
  }
}

void GeometryProcessor::pack_interleaved_vertices(PackedVertex* dst) const
{
  const std::size_t n = m_positions.size();
  const bool has_uv = m_uvs.size() == n;
  const bool has_nrm = m_normals.size() == n;
  const bool has_tan = m_tangents.size() == n;

  for(std::size_t i = 0; i != n; ++i)
  {
    dst[i].pos = m_positions[i];
    dst[i].uv = has_uv ? m_uvs[i] : vec2(0.0f, 0.0f);
    dst[i].normal = has_nrm ? PackedVector(m_normals[i]) : PackedVector(0u);
    dst[i].tangent = has_tan ? PackedVector(m_tangents[i]) : PackedVector(0u);
  }
}

void GeometryProcessor::export_positions(vec3* dst) const
{
  if(!m_positions.empty()) { std::memcpy(dst, m_positions.data(), m_positions.size() * sizeof(vec3)); }
}

void GeometryProcessor::export_indices(index_t* dst, uint32_t vertex_offset, uint32_t lod) const
{
  uint32_t start = 0;
  uint32_t count = static_cast<uint32_t>(m_indices.size());

  if(lod < m_lods.size())
  {
    start = m_lods[lod].first_index;
    count = m_lods[lod].index_count;
  }
  else if(lod != 0)
  {
    return;
  }

  if(count == 0) return;

  if(vertex_offset == 0)
  {
    std::memcpy(dst, m_indices.data() + start, count * sizeof(index_t));
  }
  else
  {
    for(uint32_t i = 0; i != count; ++i) { dst[i] = m_indices[start + i] + vertex_offset; }
  }
}

void GeometryProcessor::export_shadow_indices(index_t* dst, bool preserve_uvs, uint32_t lod, ShadowIndexStats* stats_out) const
{
  uint32_t start = 0;
  uint32_t count = static_cast<uint32_t>(m_indices.size());

  if(lod < m_lods.size())
  {
    start = m_lods[lod].first_index;
    count = m_lods[lod].index_count;
  }
  else if(lod != 0)
  {
    return;
  }

  const std::size_t vcount = m_positions.size();
  const std::size_t tri_index_count = (static_cast<std::size_t>(count) / 3) * 3;
  if(vcount == 0 || tri_index_count == 0) return;

  const index_t* src_indices = m_indices.data() + start;

  if(preserve_uvs && m_uvs.size() == vcount)
  {
    const std::array<meshopt_Stream, 2> streams{{
      {m_positions.data(), sizeof(vec3), sizeof(vec3)},
      {m_uvs.data(), sizeof(vec2), sizeof(vec2)},
    }};
    meshopt_generateShadowIndexBufferMulti(dst, src_indices, tri_index_count, vcount, streams.data(), streams.size());
  }
  else
  {
    meshopt_generateShadowIndexBuffer(dst, src_indices, tri_index_count, m_positions.data(), vcount, sizeof(vec3), sizeof(vec3));
  }

  meshopt_optimizeVertexCache(dst, dst, tri_index_count, vcount);

  if(tri_index_count < count) { std::memcpy(dst + tri_index_count, src_indices + tri_index_count, (count - tri_index_count) * sizeof(index_t)); }

  if constexpr(c_enable_geometry_opt_stats)
  {
    if(stats_out)
    {
      auto count_unique = [&](const index_t* idx) -> uint64_t {
        std::vector<uint8_t> seen(vcount, 0);
        uint64_t unique = 0;
        for(std::size_t i = 0; i != tri_index_count; ++i)
        {
          const index_t v = idx[i];
          if(v < vcount && !seen[v])
          {
            seen[v] = 1;
            ++unique;
          }
        }
        return unique;
      };

      const auto base_vc = meshopt_analyzeVertexCache(src_indices, tri_index_count, vcount, c_vcache_analysis_size, 0, 0);
      const auto shadow_vc = meshopt_analyzeVertexCache(dst, tri_index_count, vcount, c_vcache_analysis_size, 0, 0);

      ShadowIndexStats local{};
      local.triangle_count = tri_index_count / 3;
      local.base_unique_vertices = count_unique(src_indices);
      local.shadow_unique_vertices = count_unique(dst);
      local.base_vertices_transformed = base_vc.vertices_transformed;
      local.shadow_vertices_transformed = shadow_vc.vertices_transformed;

      stats_out->accumulate(local);
    }
  }
  else
  {
    (void)stats_out;
  }
}

void GeometryProcessor::export_vertex_attributes(VertexAttributes* dst) const
{
  const std::size_t n = m_positions.size();
  const bool has_uv = m_uvs.size() == n;
  const bool has_nrm = m_normals.size() == n;
  const bool has_tan = m_tangents.size() == n;

  for(std::size_t i = 0; i != n; ++i)
  {
    dst[i] = {
      .uv = has_uv ? m_uvs[i] : vec2(0.0f, 0.0f),
      .normal = has_nrm ? PackedVector(m_normals[i]) : PackedVector(0u),
      .tangent = has_tan ? PackedVector(m_tangents[i]) : PackedVector(0u),
    };
  }
}

void GeometryProcessor::export_cluster_indices(index_t* dst) const
{
  if(!m_cluster_indices.empty()) { std::memcpy(dst, m_cluster_indices.data(), m_cluster_indices.size() * sizeof(index_t)); }
}

void GeometryProcessor::export_gpu_clusters(GpuCluster* dst, uint32_t base_index_offset, uint32_t base_vertex_offset, uint32_t instance_id, uint32_t alpha_mode,
                                            uint32_t first_cluster_id) const
{
  const bool dynamic = is_dynamic();
  for(std::size_t i = 0; i != m_clusters.size(); ++i)
  {
    const auto &c = m_clusters[i];
    dst[i] = GpuCluster{
      .cull_center = c.cull_center,
      .cull_radius = dynamic ? -1.0f : c.cull_radius,
      .cone_apex = c.cone_apex,
      .lod_error = c.lod_error,
      .cone_axis = c.cone_axis,
      .cone_cutoff = dynamic ? 2.0f : c.cone_cutoff,
      .lod_center = c.lod_center,
      .lod_radius = c.lod_radius,
      .parent_center = c.parent_center,
      .parent_radius = c.parent_radius,
      .parent_error = c.parent_error,
      .first_index = base_index_offset + c.first_index,
      .index_count = c.index_count,
      .vertex_offset = base_vertex_offset,
      .instance_id = instance_id,
      .alpha_mode = alpha_mode,
      .lod_level = c.lod_level,
      .cluster_id = first_cluster_id + static_cast<uint32_t>(i),
    };
  }
}

void GeometryProcessor::export_skin_vertices(SkinVertex* dst) const
{
  if(!m_skin_vertices.empty()) { std::copy(m_skin_vertices.begin(), m_skin_vertices.end(), dst); }
}

void GeometryProcessor::export_morph_deltas(MorphDelta* dst) const
{
  const std::size_t vcount = m_positions.size();
  for(std::size_t t = 0; t != m_morph_targets.size(); ++t)
  {
    if(m_morph_targets[t].size() == vcount && vcount > 0)
    {
      std::copy(m_morph_targets[t].begin(), m_morph_targets[t].end(), dst + t * vcount);
    }
  }
}

void GeometryProcessor::clear()
{
  release_cpu_buffers();
  m_aabb = AABB();
  m_opt_stats = {};
  m_meshlet_stats = {};
}

void GeometryProcessor::release_cpu_buffers()
{
  m_positions.clear();
  m_positions.shrink_to_fit();
  m_normals.clear();
  m_normals.shrink_to_fit();
  m_tangents.clear();
  m_tangents.shrink_to_fit();
  m_uvs.clear();
  m_uvs.shrink_to_fit();
  m_indices.clear();
  m_indices.shrink_to_fit();
  m_skin_vertices.clear();
  m_skin_vertices.shrink_to_fit();
  m_morph_targets.clear();
  m_morph_targets.shrink_to_fit();
  m_lods.clear();
  m_lods.shrink_to_fit();
  m_meshlets.clear();
  m_meshlets.shrink_to_fit();
  m_meshlet_vertices.clear();
  m_meshlet_vertices.shrink_to_fit();
  m_meshlet_triangles.clear();
  m_meshlet_triangles.shrink_to_fit();
  m_meshlet_bounds.clear();
  m_meshlet_bounds.shrink_to_fit();
  m_clusters.clear();
  m_clusters.shrink_to_fit();
  m_cluster_indices.clear();
  m_cluster_indices.shrink_to_fit();
}
