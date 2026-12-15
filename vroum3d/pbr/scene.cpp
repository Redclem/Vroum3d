#include "scene.h"

#include <algorithm>
#include <cassert>

using namespace Vroum3d::Math;
using namespace Vroum3d::Pbr;

namespace
{
mat4 invert_mat4(const mat4 &m)
{
  // General 4x4 cofactor inversion (row-major m[row][col])
  const float a00 = m[0][0], a01 = m[0][1], a02 = m[0][2], a03 = m[0][3];
  const float a10 = m[1][0], a11 = m[1][1], a12 = m[1][2], a13 = m[1][3];
  const float a20 = m[2][0], a21 = m[2][1], a22 = m[2][2], a23 = m[2][3];
  const float a30 = m[3][0], a31 = m[3][1], a32 = m[3][2], a33 = m[3][3];

  const float b00 = a00 * a11 - a01 * a10;
  const float b01 = a00 * a12 - a02 * a10;
  const float b02 = a00 * a13 - a03 * a10;
  const float b03 = a01 * a12 - a02 * a11;
  const float b04 = a01 * a13 - a03 * a11;
  const float b05 = a02 * a13 - a03 * a12;
  const float b06 = a20 * a31 - a21 * a30;
  const float b07 = a20 * a32 - a22 * a30;
  const float b08 = a20 * a33 - a23 * a30;
  const float b09 = a21 * a32 - a22 * a31;
  const float b10 = a21 * a33 - a23 * a31;
  const float b11 = a22 * a33 - a23 * a32;

  const float det = b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 + b05 * b06;
  if(std::abs(det) < 1e-12f)
    return mat4::identity();
  const float inv_det = 1.0f / det;

  mat4 r = mat4::identity();
  r[0][0] = (a11 * b11 - a12 * b10 + a13 * b09) * inv_det;
  r[0][1] = (a02 * b10 - a01 * b11 - a03 * b09) * inv_det;
  r[0][2] = (a31 * b05 - a32 * b04 + a33 * b03) * inv_det;
  r[0][3] = (a22 * b04 - a21 * b05 - a23 * b03) * inv_det;
  r[1][0] = (a12 * b08 - a10 * b11 - a13 * b07) * inv_det;
  r[1][1] = (a00 * b11 - a02 * b08 + a03 * b07) * inv_det;
  r[1][2] = (a32 * b02 - a30 * b05 - a33 * b01) * inv_det;
  r[1][3] = (a20 * b05 - a22 * b02 + a23 * b01) * inv_det;
  r[2][0] = (a10 * b10 - a11 * b08 + a13 * b06) * inv_det;
  r[2][1] = (a01 * b08 - a00 * b10 - a03 * b06) * inv_det;
  r[2][2] = (a30 * b04 - a31 * b02 + a33 * b00) * inv_det;
  r[2][3] = (a21 * b02 - a20 * b04 - a23 * b00) * inv_det;
  r[3][0] = (a11 * b07 - a10 * b09 - a12 * b06) * inv_det;
  r[3][1] = (a00 * b09 - a01 * b07 + a02 * b06) * inv_det;
  r[3][2] = (a31 * b01 - a30 * b03 - a32 * b00) * inv_det;
  r[3][3] = (a20 * b03 - a21 * b01 + a22 * b00) * inv_det;
  return r;
}
} // namespace

mat4 Transform::to_mat4() const
{
  mat4 m = mat4(quater_rotate(rotation.x, rotation.y, rotation.z, rotation.w)) * mat4(Math::scale(scale));
  return translate(translation) * m;
}

mat3 Transform::to_normal_mat3() const
{
  mat3 lin = quater_rotate(rotation.x, rotation.y, rotation.z, rotation.w) * Math::scale(scale);
  return associated_normal_transform(lin);
}

uint32_t PbrScene::create_node(int32_t parent, const Transform &t)
{
  uint32_t idx = uint32_t(m_nodes.size());
  SceneNode n;
  n.local = t;
  n.parent = parent;
  n.dirty = true;
  m_nodes.push_back(std::move(n));

  if(parent >= 0 && std::size_t(parent) < m_nodes.size())
    m_nodes[parent].children.push_back(idx);

  return idx;
}

void PbrScene::set_parent(uint32_t node_idx, int32_t new_parent)
{
  auto &n = m_nodes.at(node_idx);
  if(n.parent == new_parent)
    return;

  if(n.parent >= 0 && std::size_t(n.parent) < m_nodes.size())
  {
    auto &old_children = m_nodes[n.parent].children;
    std::erase(old_children, node_idx);
  }

  n.parent = new_parent;
  if(new_parent >= 0 && std::size_t(new_parent) < m_nodes.size())
    m_nodes[new_parent].children.push_back(node_idx);

  mark_dirty(node_idx);
}

void PbrScene::set_node_transform(uint32_t node_idx, const Transform &t)
{
  auto &n = m_nodes.at(node_idx);
  n.local = t;
  n.has_matrix_override = false;
  mark_dirty(node_idx);
}

void PbrScene::set_node_translation(uint32_t node_idx, const vec3 &translation)
{
  auto &n = m_nodes.at(node_idx);
  n.local.translation = translation;
  n.has_matrix_override = false;
  mark_dirty(node_idx);
}

void PbrScene::set_node_rotation(uint32_t node_idx, const vec4 &rotation)
{
  auto &n = m_nodes.at(node_idx);
  n.local.rotation = rotation;
  n.has_matrix_override = false;
  mark_dirty(node_idx);
}

void PbrScene::set_node_scale(uint32_t node_idx, const vec3 &scale)
{
  auto &n = m_nodes.at(node_idx);
  n.local.scale = scale;
  n.has_matrix_override = false;
  mark_dirty(node_idx);
}

void PbrScene::mark_dirty(uint32_t node_idx)
{
  auto &n = m_nodes.at(node_idx);
  if(n.dirty)
    return;
  n.dirty = true;
  for(uint32_t child: n.children)
    mark_dirty(child);
}

void PbrScene::update_node_recursive(uint32_t node_idx, const mat4 &parent_world, const mat3 &parent_normal, bool parent_dirty)
{
  auto &n = m_nodes[node_idx];
  bool is_dirty = n.dirty || parent_dirty;
  if(is_dirty)
  {
    const mat4 local_m = n.has_matrix_override ? n.local_matrix_override : n.local.to_mat4();
    const mat3 local_nm = n.has_matrix_override ? n.local_normal_override : n.local.to_normal_mat3();
    n.world_matrix = parent_world * local_m;
    n.world_normal_matrix = parent_normal * local_nm;
    n.dirty = false;
  }

  for(uint32_t child: n.children)
    update_node_recursive(child, n.world_matrix, n.world_normal_matrix, is_dirty);
}

void PbrScene::update_transforms()
{
  for(uint32_t i = 0; i < uint32_t(m_nodes.size()); ++i)
  {
    if(m_nodes[i].parent < 0)
      update_node_recursive(i, mat4::identity(), mat3::identity(), false);
  }
}

uint32_t PbrScene::attach_mesh(uint32_t node_idx, const ModelAsset &asset, uint32_t mesh_index)
{
  assert(node_idx < m_nodes.size());
  assert(mesh_index < asset.meshes().size());
  uint32_t idx = uint32_t(m_instances.size());
  MeshInstance inst;
  inst.asset = &asset;
  inst.mesh_index = mesh_index;
  inst.node_index = node_idx;
  m_instances.push_back(std::move(inst));
  return idx;
}

std::vector<uint32_t> PbrScene::instantiate_model(const ModelAsset &asset, int32_t root_parent, std::vector<uint32_t>* out_node_map,
                                                std::vector<int32_t>* out_node_to_instance)
{
  const auto &src_nodes = asset.nodes();
  std::vector<uint32_t> node_map(src_nodes.size(), 0);
  std::vector<int32_t> node_to_inst(src_nodes.size(), -1);
  std::vector<uint32_t> created_instances;

  // Create nodes first so parent indices are valid regardless of node order
  for(std::size_t i = 0; i < src_nodes.size(); ++i)
  {
    Transform t{src_nodes[i].translation, src_nodes[i].rotation, src_nodes[i].scale};
    node_map[i] = create_node(-1, t);
    if(src_nodes[i].has_matrix)
    {
      auto &n = m_nodes[node_map[i]];
      n.local_matrix_override = src_nodes[i].local_matrix;
      n.local_normal_override = src_nodes[i].local_normal_matrix;
      n.has_matrix_override = true;
    }
  }

  for(std::size_t i = 0; i < src_nodes.size(); ++i)
  {
    int32_t parent_idx = src_nodes[i].parent >= 0 ? int32_t(node_map[src_nodes[i].parent]) : root_parent;
    if(parent_idx >= 0)
      set_parent(node_map[i], parent_idx);

    if(src_nodes[i].mesh_index >= 0 && std::size_t(src_nodes[i].mesh_index) < asset.meshes().size())
    {
      uint32_t inst_idx = attach_mesh(node_map[i], asset, uint32_t(src_nodes[i].mesh_index));
      auto &inst = m_instances[inst_idx];

      if(!src_nodes[i].weights.empty())
        inst.morph_weights = src_nodes[i].weights;
      else
        inst.morph_weights = asset.meshes()[src_nodes[i].mesh_index].default_weights;

      if(src_nodes[i].skin_index >= 0 && std::size_t(src_nodes[i].skin_index) < asset.skins().size())
      {
        inst.skin_index = src_nodes[i].skin_index;
        const auto &skin = asset.skins()[inst.skin_index];
        inst.skin_nodes.reserve(skin.joints.size());
        for(uint32_t j_node: skin.joints)
          inst.skin_nodes.push_back(j_node < node_map.size() ? node_map[j_node] : node_map[i]);
      }

      node_to_inst[i] = int32_t(inst_idx);
      created_instances.push_back(inst_idx);
    }
  }

  if(out_node_map)
    *out_node_map = std::move(node_map);
  if(out_node_to_instance)
    *out_node_to_instance = std::move(node_to_inst);

  return created_instances;
}

void PbrScene::compute_skin_matrices(const MeshInstance &inst, std::vector<mat4> &out_matrices) const
{
  out_matrices.clear();
  if(!inst.asset || inst.skin_index < 0 || std::size_t(inst.skin_index) >= inst.asset->skins().size())
    return;

  const auto &skin = inst.asset->skins()[inst.skin_index];
  const std::size_t n_joints = std::min(skin.joints.size(), inst.skin_nodes.size());
  out_matrices.resize(n_joints, mat4::identity());

  const mat4 inv_mesh_world = invert_mat4(m_nodes[inst.node_index].world_matrix);
  for(std::size_t j = 0; j < n_joints; ++j)
  {
    const uint32_t j_node = inst.skin_nodes[j];
    const mat4 &joint_world = m_nodes[j_node].world_matrix;
    const mat4 &ibm = j < skin.inverse_bind_matrices.size() ? skin.inverse_bind_matrices[j] : mat4::identity();
    out_matrices[j] = inv_mesh_world * joint_world * ibm;
  }
}

uint32_t PbrScene::total_primitive_instances() const
{
  uint32_t total = 0;
  for(const auto &inst: m_instances)
  {
    if(!inst.visible || !inst.asset)
      continue;
    total += uint32_t(inst.asset->meshes()[inst.mesh_index].primitives.size());
  }
  return total;
}

void PbrScene::write_instance_data(GltfPipeline::InstanceData* dst, const std::vector<uint32_t>* deformed_offsets) const
{
  uint32_t cursor = 0;
  for(const auto &inst: m_instances)
  {
    if(!inst.visible || !inst.asset)
      continue;

    const auto &n = m_nodes[inst.node_index];
    const auto &prims = inst.asset->meshes()[inst.mesh_index].primitives;

    for(std::size_t p = 0; p < prims.size(); ++p)
    {
      const uint32_t idx = cursor++;
      GltfPipeline::InstanceData &out = dst[idx];
      out.transform = n.world_matrix;
      out.normal_transform = n.world_normal_matrix;
      out.material_index = p < inst.material_overrides.size() ? inst.material_overrides[p] : prims[p].material_index;
      out.deformed_vertex_offset = (deformed_offsets && idx < deformed_offsets->size()) ? (*deformed_offsets)[idx] : 0xFFFFFFFFu;
      out.rest_vertex_offset = uint32_t(prims[p].first_vertex);
    }
  }
}

uint32_t PbrScene::total_cluster_pairs() const
{
  uint32_t total = 0;
  for(const auto &inst: m_instances)
  {
    if(!inst.visible || !inst.asset)
      continue;
    for(const auto &prim: inst.asset->meshes()[inst.mesh_index].primitives)
      total += prim.cluster_count;
  }
  return total;
}

void PbrScene::write_cluster_instance_pairs(ClusterInstancePair* dst) const
{
  uint32_t inst_cursor = 0;
  uint32_t pair_cursor = 0;
  for(const auto &inst: m_instances)
  {
    if(!inst.visible || !inst.asset)
      continue;

    const auto &prims = inst.asset->meshes()[inst.mesh_index].primitives;
    for(const auto &prim: prims)
    {
      for(uint32_t k = 0; k < prim.cluster_count; ++k)
        dst[pair_cursor++] = ClusterInstancePair{prim.first_cluster + k, inst_cursor};
      ++inst_cursor;
    }
  }
}

uint32_t PbrScene::total_cluster_pairs_for_asset(const ModelAsset &asset) const
{
  uint32_t total = 0;
  for(const auto &inst: m_instances)
  {
    if(!inst.visible || inst.asset != &asset)
      continue;
    for(const auto &prim: inst.asset->meshes()[inst.mesh_index].primitives)
      total += prim.cluster_count;
  }
  return total;
}

uint32_t PbrScene::write_cluster_instance_pairs_for_asset(const ModelAsset &asset, ClusterInstancePair* dst) const
{
  uint32_t inst_cursor = 0;
  uint32_t pair_cursor = 0;
  for(const auto &inst: m_instances)
  {
    if(!inst.visible || !inst.asset)
      continue;

    const auto &prims = inst.asset->meshes()[inst.mesh_index].primitives;
    if(inst.asset == &asset)
    {
      for(const auto &prim: prims)
      {
        for(uint32_t k = 0; k < prim.cluster_count; ++k)
          dst[pair_cursor++] = ClusterInstancePair{prim.first_cluster + k, inst_cursor};
        ++inst_cursor;
      }
    }
    else
    {
      inst_cursor += uint32_t(prims.size());
    }
  }
  return pair_cursor;
}

std::vector<const ModelAsset*> PbrScene::collect_assets() const
{
  std::vector<const ModelAsset*> assets;
  for(const auto &inst: m_instances)
  {
    if(!inst.visible || !inst.asset)
      continue;
    if(std::find(assets.begin(), assets.end(), inst.asset) == assets.end())
      assets.push_back(inst.asset);
  }
  return assets;
}

void PbrScene::collect_draw_batches(std::vector<DrawBatch> &out) const
{
  out.clear();
  uint32_t instance_cursor = 0;
  for(const auto &inst: m_instances)
  {
    if(!inst.visible || !inst.asset)
      continue;

    const auto &prims = inst.asset->meshes()[inst.mesh_index].primitives;
    for(const auto &prim: prims)
    {
      out.push_back(DrawBatch{inst.asset, uint32_t(prim.first_index), prim.n_index, uint32_t(prim.first_vertex), instance_cursor++, prim.alpha_mode});
    }
  }
}

void PbrScene::clear()
{
  m_instances.clear();
  m_nodes.clear();
}
