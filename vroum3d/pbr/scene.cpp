#include "scene.h"

#include <algorithm>
#include <cassert>
#include <cmath>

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

vec4 normalize_quat(const vec4 &q)
{
  const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if(len > 1e-8f)
    return {q.x / len, q.y / len, q.z / len, q.w / len};
  return {0.0f, 0.0f, 0.0f, 1.0f};
}

vec4 quat_mul(const vec4 &a, const vec4 &b)
{
  return {
    a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
    a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
    a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
    a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
  };
}

vec4 scale_quat_delta(vec4 dq, float w)
{
  dq = normalize_quat(dq);
  if(dq.w < 0.0f)
    dq = {-dq.x, -dq.y, -dq.z, -dq.w};
  const float sin_half = std::sqrt(dq.x * dq.x + dq.y * dq.y + dq.z * dq.z);
  if(sin_half < 1e-6f)
    return {0.0f, 0.0f, 0.0f, 1.0f};
  const float half_angle = std::atan2(sin_half, dq.w) * w;
  const float s = std::sin(half_angle) / sin_half;
  return {dq.x * s, dq.y * s, dq.z * s, std::cos(half_angle)};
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

SceneObject PbrScene::instantiate_nodes_subset(const ModelAsset &asset, const Transform &t, int32_t root_parent, const std::vector<bool> &include_node,
                                               bool apply_parent_transforms)
{
  const auto &src_nodes = asset.nodes();
  ObjectRecord rec;
  rec.asset = &asset;
  rec.root_node = create_node(root_parent, t);
  rec.node_map.assign(src_nodes.size(), 0xFFFFFFFFu);
  rec.node_to_instance.assign(src_nodes.size(), -1);

  for(std::size_t i = 0; i < src_nodes.size(); ++i)
  {
    if(!include_node[i])
      continue;

    Transform nt{src_nodes[i].translation, src_nodes[i].rotation, src_nodes[i].scale};
    rec.node_map[i] = create_node(-1, nt);
    if(src_nodes[i].has_matrix)
    {
      auto &n = m_nodes[rec.node_map[i]];
      n.local_matrix_override = src_nodes[i].local_matrix;
      n.local_normal_override = src_nodes[i].local_normal_matrix;
      n.has_matrix_override = true;
    }
  }

  for(std::size_t i = 0; i < src_nodes.size(); ++i)
  {
    if(!include_node[i])
      continue;

    const int32_t src_parent = src_nodes[i].parent;
    const bool parent_included = (src_parent >= 0 && std::size_t(src_parent) < src_nodes.size() && include_node[std::size_t(src_parent)]);
    int32_t parent_idx = parent_included ? int32_t(rec.node_map[std::size_t(src_parent)]) : int32_t(rec.root_node);
    set_parent(rec.node_map[i], parent_idx);

    // If this node's glTF parent was not instantiated and apply_parent_transforms is requested,
    // bake all unincluded ancestor transforms into this node's local matrix.
    if(!parent_included && apply_parent_transforms && src_parent >= 0)
    {
      mat4 anc_mat = mat4::identity();
      mat3 anc_nmat = mat3::identity();
      int32_t p = src_parent;
      while(p >= 0 && std::size_t(p) < src_nodes.size() && !include_node[std::size_t(p)])
      {
        const auto &pn = src_nodes[std::size_t(p)];
        const Transform pt{pn.translation, pn.rotation, pn.scale};
        const mat4 pm = pn.has_matrix ? pn.local_matrix : pt.to_mat4();
        const mat3 pnm = pn.has_matrix ? pn.local_normal_matrix : pt.to_normal_mat3();
        anc_mat = pm * anc_mat;
        anc_nmat = pnm * anc_nmat;
        p = pn.parent;
      }

      auto &n = m_nodes[rec.node_map[i]];
      const mat4 lm = n.has_matrix_override ? n.local_matrix_override : n.local.to_mat4();
      const mat3 lnm = n.has_matrix_override ? n.local_normal_override : n.local.to_normal_mat3();
      n.local_matrix_override = anc_mat * lm;
      n.local_normal_override = anc_nmat * lnm;
      n.has_matrix_override = true;
      n.dirty = true;
    }

    if(!src_nodes[i].collision_only && src_nodes[i].mesh_index >= 0 && std::size_t(src_nodes[i].mesh_index) < asset.meshes().size())
    {
      uint32_t inst_idx = attach_mesh(rec.node_map[i], asset, uint32_t(src_nodes[i].mesh_index));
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
        {
          const bool j_valid = j_node < rec.node_map.size() && rec.node_map[j_node] != 0xFFFFFFFFu;
          inst.skin_nodes.push_back(j_valid ? rec.node_map[j_node] : rec.node_map[i]);
        }
      }

      rec.node_to_instance[i] = int32_t(inst_idx);
      rec.instances.push_back(inst_idx);
    }
  }

  const uint32_t obj_id = uint32_t(m_objects.size());
  m_objects.push_back(std::move(rec));
  return SceneObject(this, obj_id);
}

SceneObject PbrScene::instantiate_model(const ModelAsset &asset, const Transform &t, int32_t root_parent)
{
  std::vector<bool> include_node(asset.nodes().size(), true);
  return instantiate_nodes_subset(asset, t, root_parent, include_node, false);
}

SceneObject PbrScene::instantiate_node(const ModelAsset &asset, std::string_view node_name, const Transform &t, const InstantiateOptions &opts,
                                       int32_t root_parent)
{
  const int32_t idx = asset.find_node(node_name);
  if(idx < 0)
    return {};
  return instantiate_node(asset, uint32_t(idx), t, opts, root_parent);
}

SceneObject PbrScene::instantiate_node(const ModelAsset &asset, uint32_t node_index, const Transform &t, const InstantiateOptions &opts,
                                       int32_t root_parent)
{
  const auto &src_nodes = asset.nodes();
  if(node_index >= src_nodes.size())
    return {};

  std::vector<bool> include_node(src_nodes.size(), false);
  std::vector<uint32_t> stack{node_index};
  include_node[node_index] = true;

  if(opts.recursive)
  {
    while(!stack.empty())
    {
      const uint32_t cur = stack.back();
      stack.pop_back();
      for(uint32_t child: src_nodes[cur].children)
      {
        if(child < src_nodes.size() && !include_node[child])
        {
          include_node[child] = true;
          stack.push_back(child);
        }
      }
    }
  }

  if(opts.include_skin_joints)
  {
    for(std::size_t i = 0; i < src_nodes.size(); ++i)
    {
      if(!include_node[i] || src_nodes[i].skin_index < 0 || std::size_t(src_nodes[i].skin_index) >= asset.skins().size())
        continue;

      const auto &skin = asset.skins()[std::size_t(src_nodes[i].skin_index)];
      for(uint32_t j_node: skin.joints)
      {
        int32_t cur = int32_t(j_node);
        while(cur >= 0 && std::size_t(cur) < src_nodes.size() && !include_node[std::size_t(cur)])
        {
          include_node[std::size_t(cur)] = true;
          if(skin.skeleton >= 0 && cur == skin.skeleton)
            break;
          cur = src_nodes[std::size_t(cur)].parent;
        }
      }
    }
  }

  return instantiate_nodes_subset(asset, t, root_parent, include_node, opts.apply_parent_transforms);
}

SceneObject PbrScene::instantiate_mesh(const ModelAsset &asset, std::string_view mesh_name, const Transform &t, int32_t root_parent)
{
  const int32_t idx = asset.find_mesh(mesh_name);
  if(idx < 0)
    return {};
  return instantiate_mesh(asset, uint32_t(idx), t, root_parent);
}

SceneObject PbrScene::instantiate_mesh(const ModelAsset &asset, uint32_t mesh_index, const Transform &t, int32_t root_parent)
{
  if(mesh_index >= asset.meshes().size())
    return {};

  ObjectRecord rec;
  rec.asset = &asset;
  rec.root_node = create_node(root_parent, t);

  const uint32_t inst_idx = attach_mesh(rec.root_node, asset, mesh_index);
  m_instances[inst_idx].morph_weights = asset.meshes()[mesh_index].default_weights;
  rec.instances.push_back(inst_idx);

  const uint32_t obj_id = uint32_t(m_objects.size());
  m_objects.push_back(std::move(rec));
  return SceneObject(this, obj_id);
}

SceneObject PbrScene::attach_skinned_mesh(const SceneObject &skeleton_owner, const ModelAsset &part_asset, std::string_view mesh_name)
{
  const int32_t idx = part_asset.find_mesh(mesh_name);
  if(idx < 0)
    return {};
  return attach_skinned_mesh(skeleton_owner, part_asset, uint32_t(idx));
}

SceneObject PbrScene::attach_skinned_mesh(const SceneObject &skeleton_owner, const ModelAsset &part_asset, uint32_t mesh_index)
{
  if(!skeleton_owner.valid() || mesh_index >= part_asset.meshes().size())
    return {};

  ObjectRecord rec;
  rec.asset = &part_asset;
  rec.root_node = create_node(int32_t(skeleton_owner.root_node()), {});

  const uint32_t inst_idx = attach_mesh(rec.root_node, part_asset, mesh_index);
  auto &inst = m_instances[inst_idx];
  inst.morph_weights = part_asset.meshes()[mesh_index].default_weights;

  for(const auto &src_node: part_asset.nodes())
  {
    if(src_node.mesh_index == int32_t(mesh_index) && src_node.skin_index >= 0 && std::size_t(src_node.skin_index) < part_asset.skins().size())
    {
      inst.skin_index = src_node.skin_index;
      const auto &skin = part_asset.skins()[inst.skin_index];
      inst.skin_nodes.reserve(skin.joints.size());
      for(uint32_t j_node: skin.joints)
      {
        int32_t mapped = -1;
        if(j_node < part_asset.nodes().size() && !part_asset.nodes()[j_node].name.empty())
          mapped = skeleton_owner.find_bone_node(part_asset.nodes()[j_node].name);
        inst.skin_nodes.push_back(mapped >= 0 ? uint32_t(mapped) : rec.root_node);
      }
      break;
    }
  }

  rec.instances.push_back(inst_idx);
  const uint32_t obj_id = uint32_t(m_objects.size());
  m_objects.push_back(std::move(rec));
  return SceneObject(this, obj_id);
}

void PbrScene::apply_object_pose(ObjectRecord &rec)
{
  if(!rec.asset)
    return;

  const auto &src_nodes = rec.asset->nodes();
  for(std::size_t i = 0; i < rec.node_map.size() && i < src_nodes.size(); ++i)
  {
    const uint32_t sn = rec.node_map[i];
    if(sn == 0xFFFFFFFFu)
      continue;
    auto &n = m_nodes[sn];
    if(!n.has_matrix_override)
    {
      n.local.translation = src_nodes[i].translation;
      n.local.rotation = src_nodes[i].rotation;
      n.local.scale = src_nodes[i].scale;
      mark_dirty(sn);
    }
  }

  if(rec.has_animation)
    rec.anim_player.apply(*this);

  if(rec.has_bone_morphs)
  {
    const auto &bms = rec.asset->bone_morphs();
    for(std::size_t bm_idx = 0; bm_idx < rec.bone_morph_weights.size() && bm_idx < bms.size(); ++bm_idx)
    {
      const float w = rec.bone_morph_weights[bm_idx];
      if(std::abs(w) <= 1e-5f)
        continue;

      for(const auto &ch: bms[bm_idx].channels)
      {
        if(ch.target_node >= rec.node_map.size())
          continue;
        const uint32_t sn = rec.node_map[ch.target_node];
        if(sn == 0xFFFFFFFFu)
          continue;

        auto &n = m_nodes[sn];
        if(ch.has_translation)
          n.local.translation += ch.delta_translation * w;
        if(ch.has_rotation)
          n.local.rotation = normalize_quat(quat_mul(n.local.rotation, scale_quat_delta(ch.delta_rotation, w)));
        if(ch.has_scale)
          n.local.scale += ch.delta_scale * w;
        n.has_matrix_override = false;
        mark_dirty(sn);
      }
    }
  }
}

void PbrScene::update_animations(float dt)
{
  for(auto &obj: m_objects)
  {
    if(obj.has_animation)
    {
      obj.anim_player.advance(dt, *this);
      if(obj.anim_player.empty())
        obj.has_animation = false;
      if(obj.has_bone_morphs || obj.anim_player.layer_count() != 1)
        apply_object_pose(obj);
    }
  }
}

bool SceneObject::valid() const { return m_scene != nullptr && m_id < m_scene->m_objects.size(); }

uint32_t SceneObject::root_node() const { return m_scene->m_objects[m_id].root_node; }

const ModelAsset* SceneObject::asset() const { return m_scene->m_objects[m_id].asset; }

const std::vector<uint32_t> &SceneObject::mesh_instances() const
{
  static const std::vector<uint32_t> s_empty;
  if(!valid())
    return s_empty;
  return m_scene->m_objects[m_id].instances;
}

void SceneObject::set_position(const vec3 &pos) { m_scene->set_node_translation(root_node(), pos); }

void SceneObject::translate(const vec3 &delta)
{
  const uint32_t rn = root_node();
  m_scene->set_node_translation(rn, m_scene->node(rn).local.translation + delta);
}

vec3 SceneObject::position() const { return m_scene->node(root_node()).local.translation; }

void SceneObject::set_rotation(const vec4 &quat) { m_scene->set_node_rotation(root_node(), quat); }

void SceneObject::set_euler(float yaw, float pitch, float roll)
{
  const float cy = std::cos(yaw * 0.5f), sy = std::sin(yaw * 0.5f);
  const float cp = std::cos(pitch * 0.5f), sp = std::sin(pitch * 0.5f);
  const float cr = std::cos(roll * 0.5f), sr = std::sin(roll * 0.5f);
  vec4 q{
    cy * sp * cr + sy * cp * sr,
    sy * cp * cr - cy * sp * sr,
    cy * cp * sr - sy * sp * cr,
    cy * cp * cr + sy * sp * sr,
  };
  set_rotation(q);
}

vec4 SceneObject::rotation() const { return m_scene->node(root_node()).local.rotation; }

void SceneObject::set_scale(const vec3 &s) { m_scene->set_node_scale(root_node(), s); }

vec3 SceneObject::scale() const { return m_scene->node(root_node()).local.scale; }

void SceneObject::set_transform(const Transform &t) { m_scene->set_node_transform(root_node(), t); }

const mat4 &SceneObject::world_matrix() const
{
  m_scene->update_transforms();
  return m_scene->node(root_node()).world_matrix;
}

vec3 SceneObject::world_position() const
{
  const mat4 &m = world_matrix();
  return {m[0][3], m[1][3], m[2][3]};
}

void SceneObject::set_visible(bool visible)
{
  for(uint32_t inst_idx: m_scene->m_objects[m_id].instances)
    m_scene->mesh_instance(inst_idx).visible = visible;
}

void SceneObject::attach_to(const SceneObject &parent)
{
  if(!valid() || !parent.valid())
    return;
  m_scene->set_parent(root_node(), int32_t(parent.root_node()));
}

int32_t SceneObject::find_node(std::string_view node_name) const
{
  if(!valid())
    return -1;
  const auto &rec = m_scene->m_objects[m_id];
  if(!rec.asset)
    return -1;
  const int32_t src_idx = rec.asset->find_node(node_name);
  if(src_idx < 0 || std::size_t(src_idx) >= rec.node_map.size())
    return -1;
  const uint32_t mapped = rec.node_map[std::size_t(src_idx)];
  return mapped != 0xFFFFFFFFu ? int32_t(mapped) : -1;
}

mat4 SceneObject::node_world_matrix(std::string_view node_name) const
{
  const int32_t idx = find_node(node_name);
  if(idx < 0)
    return mat4::identity();
  m_scene->update_transforms();
  return m_scene->node(uint32_t(idx)).world_matrix;
}

vec3 SceneObject::node_world_position(std::string_view node_name) const
{
  const mat4 m = node_world_matrix(node_name);
  return {m[0][3], m[1][3], m[2][3]};
}

bool SceneObject::attach_to_bone(const SceneObject &parent, std::string_view bone_name)
{
  if(!valid() || !parent.valid())
    return false;
  const int32_t bone_node = parent.find_bone_node(bone_name);
  if(bone_node < 0)
    return false;
  m_scene->set_parent(root_node(), bone_node);
  return true;
}

void SceneObject::detach()
{
  if(valid())
    m_scene->set_parent(root_node(), -1);
}

bool SceneObject::play_animation(std::string_view clip_name, bool loop, float speed)
{
  if(!valid())
    return false;
  const auto* a = asset();
  if(!a)
    return false;
  const int32_t idx = a->find_animation(clip_name);
  if(idx < 0)
    return false;
  return play_animation(std::size_t(idx), loop, speed);
}

bool SceneObject::play_animation(std::size_t clip_index, bool loop, float speed)
{
  if(!valid())
    return false;
  auto &rec = m_scene->m_objects[m_id];
  if(!rec.asset || clip_index >= rec.asset->animations().size())
    return false;
  rec.anim_player.bind(rec.asset->animations()[clip_index], rec.node_map, rec.node_to_instance);
  rec.anim_player.set_loop(loop);
  rec.anim_player.set_speed(speed);
  rec.has_animation = true;
  return true;
}

void SceneObject::stop_animation()
{
  if(!valid())
    return;
  auto &rec = m_scene->m_objects[m_id];
  rec.anim_player.clear_layers();
  rec.has_animation = false;
  m_scene->apply_object_pose(rec);
}

bool SceneObject::crossfade_animation(std::string_view clip_name, float fade_duration, bool loop, float speed, bool sync_phase)
{
  if(!valid())
    return false;
  const auto* a = asset();
  if(!a)
    return false;
  const int32_t idx = a->find_animation(clip_name);
  if(idx < 0)
    return false;
  return crossfade_animation(std::size_t(idx), fade_duration, loop, speed, sync_phase);
}

bool SceneObject::crossfade_animation(std::size_t clip_index, float fade_duration, bool loop, float speed, bool sync_phase)
{
  if(!valid())
    return false;
  auto &rec = m_scene->m_objects[m_id];
  if(!rec.asset || clip_index >= rec.asset->animations().size())
    return false;
  if(!rec.has_animation || rec.anim_player.empty())
    rec.anim_player.set_binding(rec.node_map, rec.node_to_instance);
  rec.anim_player.crossfade(rec.asset->animations()[clip_index], fade_duration, loop, speed, sync_phase);
  rec.has_animation = true;
  return true;
}

int32_t SceneObject::add_animation_layer(std::string_view clip_name, float weight, bool loop, float speed)
{
  if(!valid())
    return -1;
  const auto* a = asset();
  if(!a)
    return -1;
  const int32_t idx = a->find_animation(clip_name);
  if(idx < 0)
    return -1;
  return add_animation_layer(std::size_t(idx), weight, loop, speed);
}

int32_t SceneObject::add_animation_layer(std::size_t clip_index, float weight, bool loop, float speed)
{
  if(!valid())
    return -1;
  auto &rec = m_scene->m_objects[m_id];
  if(!rec.asset || clip_index >= rec.asset->animations().size())
    return -1;
  if(!rec.has_animation || rec.anim_player.empty())
    rec.anim_player.set_binding(rec.node_map, rec.node_to_instance);
  const std::size_t layer_idx = rec.anim_player.add_layer(rec.asset->animations()[clip_index], weight, loop, speed);
  rec.has_animation = true;
  return int32_t(layer_idx);
}

void SceneObject::set_animation_layer_weight(std::size_t layer_index, float weight)
{
  if(!valid())
    return;
  auto &rec = m_scene->m_objects[m_id];
  rec.anim_player.set_layer_weight(layer_index, weight);
}

void SceneObject::set_animation_layer_speed(std::size_t layer_index, float speed)
{
  if(!valid())
    return;
  auto &rec = m_scene->m_objects[m_id];
  rec.anim_player.set_layer_speed(layer_index, speed);
}

void SceneObject::remove_animation_layer(std::size_t layer_index)
{
  if(!valid())
    return;
  auto &rec = m_scene->m_objects[m_id];
  rec.anim_player.remove_layer(layer_index);
  rec.has_animation = !rec.anim_player.empty();
  m_scene->apply_object_pose(rec);
}

void SceneObject::set_animation_time(float time)
{
  if(!valid())
    return;
  auto &rec = m_scene->m_objects[m_id];
  if(rec.has_animation)
  {
    rec.anim_player.set_time(time);
    if(rec.has_bone_morphs)
      m_scene->apply_object_pose(rec);
    else
      rec.anim_player.apply(*m_scene);
  }
}

int32_t SceneObject::find_morph_target(std::string_view target_name) const
{
  if(!valid())
    return -1;
  for(uint32_t inst_idx: m_scene->m_objects[m_id].instances)
  {
    const auto &mi = m_scene->mesh_instance(inst_idx);
    if(!mi.asset)
      continue;
    const int32_t idx = mi.asset->meshes()[mi.mesh_index].find_morph_target(target_name);
    if(idx >= 0)
      return idx;
  }
  return -1;
}

void SceneObject::set_morph_weight(uint32_t target_index, float weight)
{
  if(!valid())
    return;
  for(uint32_t inst_idx: m_scene->m_objects[m_id].instances)
  {
    auto &mw = m_scene->mesh_instance(inst_idx).morph_weights;
    if(target_index >= mw.size())
      mw.resize(target_index + 1, 0.0f);
    mw[target_index] = weight;
  }
}

bool SceneObject::set_morph_weight(std::string_view target_name, float weight)
{
  if(!valid())
    return false;
  bool found = false;
  for(uint32_t inst_idx: m_scene->m_objects[m_id].instances)
  {
    auto &mi = m_scene->mesh_instance(inst_idx);
    if(!mi.asset)
      continue;
    const int32_t idx = mi.asset->meshes()[mi.mesh_index].find_morph_target(target_name);
    if(idx >= 0)
    {
      const uint32_t uidx = uint32_t(idx);
      if(uidx >= mi.morph_weights.size())
        mi.morph_weights.resize(uidx + 1, 0.0f);
      mi.morph_weights[uidx] = weight;
      found = true;
    }
  }
  return found;
}

void SceneObject::set_morph_weights(const std::vector<float> &weights)
{
  if(!valid())
    return;
  for(uint32_t inst_idx: m_scene->m_objects[m_id].instances)
    m_scene->mesh_instance(inst_idx).morph_weights = weights;
}

bool SceneObject::set_bone_morph_weight(std::string_view name, float weight)
{
  if(!valid() || !asset())
    return false;
  const int32_t idx = asset()->find_bone_morph(name);
  if(idx < 0)
    return false;
  return set_bone_morph_weight(std::size_t(idx), weight);
}

bool SceneObject::set_bone_morph_weight(std::size_t index, float weight)
{
  if(!valid())
    return false;
  auto &rec = m_scene->m_objects[m_id];
  if(!rec.asset || index >= rec.asset->bone_morphs().size())
    return false;

  if(index >= rec.bone_morph_weights.size())
    rec.bone_morph_weights.resize(index + 1, 0.0f);
  rec.bone_morph_weights[index] = weight;
  rec.has_bone_morphs = false;
  for(float w: rec.bone_morph_weights)
  {
    if(std::abs(w) > 1e-5f)
    {
      rec.has_bone_morphs = true;
      break;
    }
  }
  m_scene->apply_object_pose(rec);
  return true;
}

void SceneObject::set_bone_morph_weights(const std::vector<float> &weights)
{
  if(!valid())
    return;
  auto &rec = m_scene->m_objects[m_id];
  rec.bone_morph_weights = weights;
  rec.has_bone_morphs = false;
  for(float w: rec.bone_morph_weights)
  {
    if(std::abs(w) > 1e-5f)
    {
      rec.has_bone_morphs = true;
      break;
    }
  }
  m_scene->apply_object_pose(rec);
}

void SceneObject::clear_bone_morphs()
{
  if(!valid())
    return;
  auto &rec = m_scene->m_objects[m_id];
  rec.bone_morph_weights.clear();
  rec.has_bone_morphs = false;
  m_scene->apply_object_pose(rec);
}

void SceneObject::set_morph_weights(const std::vector<std::pair<std::string_view, float>> &named_weights)
{
  if(!valid())
    return;
  for(const auto &[name, weight]: named_weights)
    set_morph_weight(name, weight);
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
  m_objects.clear();
  m_instances.clear();
  m_nodes.clear();
}
