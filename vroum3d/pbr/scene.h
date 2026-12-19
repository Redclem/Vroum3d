#ifndef VROUM3D_PBR_SCENE_H_INCLUDED
#define VROUM3D_PBR_SCENE_H_INCLUDED

#include "../math/mat.hpp"
#include "../math/vec.hpp"
#include "animation.h"
#include "gltf_pipeline.hpp"
#include "model_asset.h"

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace Vroum3d::Pbr
{

struct Transform
{
  using vec3 = Math::vec3;
  using vec4 = Math::vec4;
  using mat3 = Math::mat3;
  using mat4 = Math::mat4;

  vec3 translation{0.0f, 0.0f, 0.0f};
  vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f}; // quaternion (x, y, z, w)
  vec3 scale{1.0f, 1.0f, 1.0f};

  mat4 to_mat4() const;
  mat3 to_normal_mat3() const;
};

struct SceneNode
{
  Transform local;
  Math::mat4 local_matrix_override = Math::mat4::identity();
  Math::mat3 local_normal_override = Math::mat3::identity();
  bool has_matrix_override = false;
  int32_t parent = -1;
  std::vector<uint32_t> children;

  Math::mat4 world_matrix = Math::mat4::identity();
  Math::mat3 world_normal_matrix = Math::mat3::identity();
  bool dirty = true;
};

struct MeshInstance
{
  const ModelAsset* asset = nullptr;
  uint32_t mesh_index = 0;
  uint32_t node_index = 0;
  bool visible = true;
  std::vector<uint32_t> material_overrides;
  int32_t skin_index = -1;
  std::vector<uint32_t> skin_nodes; // PbrScene node indices corresponding to asset->skins()[skin_index].joints
  std::vector<float> morph_weights;

  bool is_dynamic() const { return skin_index >= 0 || !morph_weights.empty(); }
};

struct DrawBatch
{
  const ModelAsset* asset = nullptr;
  uint32_t first_index = 0;
  uint32_t index_count = 0;
  uint32_t vertex_offset = 0;
  uint32_t instance_id = 0;
  uint32_t alpha_mode = 0;
};

class PbrScene;

/**
 * Lightweight handle to an instantiated object (model, single mesh, or modular part) inside a PbrScene.
 */
class SceneObject {
public:
  SceneObject() = default;
  SceneObject(PbrScene* scene, std::uint32_t id) : m_scene(scene), m_id(id) {}

  bool valid() const;
  explicit operator bool() const { return valid(); }

  std::uint32_t id() const { return m_id; }

  std::uint32_t root_node() const;
  const ModelAsset* asset() const;
  const std::vector<std::uint32_t> &mesh_instances() const;

  void set_position(const Math::vec3 &pos);
  void translate(const Math::vec3 &delta);
  Math::vec3 position() const;

  void set_rotation(const Math::vec4 &quat);
  void set_euler(float yaw, float pitch, float roll = 0.0f);
  Math::vec4 rotation() const;

  void set_scale(const Math::vec3 &s);
  void set_scale(float uniform_scale) { set_scale(Math::vec3(uniform_scale)); }
  Math::vec3 scale() const;

  void set_transform(const Transform &t);
  const Math::mat4 &world_matrix() const;
  Math::vec3 world_position() const;

  void set_visible(bool visible);

  void attach_to(const SceneObject &parent);
  bool attach_to_bone(const SceneObject &parent, std::string_view bone_name);
  void detach();
  std::int32_t find_node(std::string_view node_name) const;
  std::int32_t find_bone_node(std::string_view bone_name) const { return find_node(bone_name); }
  Math::mat4 node_world_matrix(std::string_view node_name) const;
  Math::vec3 node_world_position(std::string_view node_name) const;

  bool play_animation(std::string_view clip_name, bool loop = true, float speed = 1.0f);
  bool play_animation(std::size_t clip_index, bool loop = true, float speed = 1.0f);
  void stop_animation();
  void set_animation_time(float time);

  std::int32_t find_morph_target(std::string_view target_name) const;
  void set_morph_weight(std::uint32_t target_index, float weight);
  bool set_morph_weight(std::string_view target_name, float weight);
  void set_morph_weights(const std::vector<float> &weights);
  void set_morph_weights(const std::vector<std::pair<std::string_view, float>> &named_weights);

private:
  PbrScene* m_scene = nullptr;
  std::uint32_t m_id = 0xFFFFFFFFu;
};

struct InstantiateOptions
{
  bool recursive = true;
  bool apply_parent_transforms = true;
  bool include_skin_joints = true;
};

/**
 * Scene graph managing hierarchical SceneNodes, MeshInstances, and SceneObjects backed by ModelAssets.
 * Supports both pre-placed glTF hierarchies and runtime-spawned/animated objects.
 */
class PbrScene {
  friend class SceneObject;

public:
  uint32_t create_node(int32_t parent = -1, const Transform &t = {});
  void set_parent(uint32_t node_idx, int32_t new_parent);

  void set_node_transform(uint32_t node_idx, const Transform &t);
  void set_node_translation(uint32_t node_idx, const Math::vec3 &translation);
  void set_node_rotation(uint32_t node_idx, const Math::vec4 &rotation);
  void set_node_scale(uint32_t node_idx, const Math::vec3 &scale);
  void mark_dirty(uint32_t node_idx);

  void update_transforms();

  uint32_t attach_mesh(uint32_t node_idx, const ModelAsset &asset, uint32_t mesh_index);
  SceneObject instantiate_model(const ModelAsset &asset, const Transform &t = {}, int32_t root_parent = -1);
  SceneObject instantiate_node(const ModelAsset &asset, std::string_view node_name, const Transform &t = {}, const InstantiateOptions &opts = {},
                               int32_t root_parent = -1);
  SceneObject instantiate_node(const ModelAsset &asset, uint32_t node_index, const Transform &t = {}, const InstantiateOptions &opts = {},
                               int32_t root_parent = -1);
  SceneObject instantiate_mesh(const ModelAsset &asset, std::string_view mesh_name, const Transform &t = {}, int32_t root_parent = -1);
  SceneObject instantiate_mesh(const ModelAsset &asset, uint32_t mesh_index, const Transform &t = {}, int32_t root_parent = -1);
  SceneObject attach_skinned_mesh(const SceneObject &skeleton_owner, const ModelAsset &part_asset, std::string_view mesh_name);
  SceneObject attach_skinned_mesh(const SceneObject &skeleton_owner, const ModelAsset &part_asset, uint32_t mesh_index);

  void update_animations(float dt);
  void compute_skin_matrices(const MeshInstance &inst, std::vector<Math::mat4> &out_matrices) const;

  const SceneNode &node(uint32_t idx) const { return m_nodes.at(idx); }

  SceneNode &node_mut(uint32_t idx)
  {
    mark_dirty(idx);
    return m_nodes.at(idx);
  }

  const std::vector<SceneNode> &nodes() const { return m_nodes; }

  MeshInstance &mesh_instance(uint32_t idx) { return m_instances.at(idx); }

  const MeshInstance &mesh_instance(uint32_t idx) const { return m_instances.at(idx); }

  const std::vector<MeshInstance> &mesh_instances() const { return m_instances; }

  uint32_t total_primitive_instances() const;
  uint32_t total_cluster_pairs() const;
  uint32_t total_cluster_pairs_for_asset(const ModelAsset &asset) const;
  void write_instance_data(GltfPipeline::InstanceData* dst, const std::vector<uint32_t>* deformed_offsets = nullptr) const;
  void write_cluster_instance_pairs(ClusterInstancePair* dst) const;
  uint32_t write_cluster_instance_pairs_for_asset(const ModelAsset &asset, ClusterInstancePair* dst) const;
  std::vector<const ModelAsset*> collect_assets() const;
  void collect_draw_batches(std::vector<DrawBatch> &out) const;

  void clear();

private:
  struct ObjectRecord
  {
    const ModelAsset* asset = nullptr;
    uint32_t root_node = 0;
    std::vector<uint32_t> node_map;
    std::vector<int32_t> node_to_instance;
    std::vector<uint32_t> instances;
    AnimationPlayer anim_player;
    bool has_animation = false;
  };

  SceneObject instantiate_nodes_subset(const ModelAsset &asset, const Transform &t, int32_t root_parent, const std::vector<bool> &include_node,
                                       bool apply_parent_transforms);
  void update_node_recursive(uint32_t node_idx, const Math::mat4 &parent_world, const Math::mat3 &parent_normal, bool parent_dirty);

  std::vector<SceneNode> m_nodes;
  std::vector<MeshInstance> m_instances;
  std::vector<ObjectRecord> m_objects;
};

} // namespace Vroum3d::Pbr

#endif
