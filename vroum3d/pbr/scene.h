#ifndef VROUM3D_PBR_SCENE_H_INCLUDED
#define VROUM3D_PBR_SCENE_H_INCLUDED

#include "../math/mat.hpp"
#include "../math/vec.hpp"
#include "gltf_pipeline.hpp"
#include "model_asset.h"

#include <cstdint>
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

/**
 * Scene graph managing hierarchical SceneNodes and MeshInstances backed by ModelAssets.
 * Supports both pre-placed glTF hierarchies and runtime-spawned/animated objects.
 */
class PbrScene {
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
  std::vector<uint32_t> instantiate_model(const ModelAsset &asset, int32_t root_parent = -1, std::vector<uint32_t>* out_node_map = nullptr,
                                          std::vector<int32_t>* out_node_to_instance = nullptr);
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
  void update_node_recursive(uint32_t node_idx, const Math::mat4 &parent_world, const Math::mat3 &parent_normal, bool parent_dirty);

  std::vector<SceneNode> m_nodes;
  std::vector<MeshInstance> m_instances;
};

} // namespace Vroum3d::Pbr

#endif
