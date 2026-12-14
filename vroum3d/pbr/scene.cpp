#include "scene.h"

#include <algorithm>
#include <cassert>

using namespace Vroum3d::Math;
using namespace Vroum3d::Pbr;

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

std::vector<uint32_t> PbrScene::instantiate_model(const ModelAsset &asset, int32_t root_parent)
{
  const auto &src_nodes = asset.nodes();
  std::vector<uint32_t> node_map(src_nodes.size(), 0);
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
      created_instances.push_back(attach_mesh(node_map[i], asset, uint32_t(src_nodes[i].mesh_index)));
  }

  return created_instances;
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

void PbrScene::write_instance_data(GltfPipeline::InstanceData* dst) const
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
      GltfPipeline::InstanceData &out = dst[cursor++];
      out.transform = n.world_matrix;
      out.normal_transform = n.world_normal_matrix;
      out.material_index = p < inst.material_overrides.size() ? inst.material_overrides[p] : prims[p].material_index;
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
