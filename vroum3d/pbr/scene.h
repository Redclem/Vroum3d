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

/**
 * @brief Local TRS transform with quaternion rotation.
 */
struct Transform
{
  using vec3 = Math::vec3;
  using vec4 = Math::vec4;
  using mat3 = Math::mat3;
  using mat4 = Math::mat4;

  vec3 translation{0.0f, 0.0f, 0.0f};
  vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f}; // quaternion (x, y, z, w)
  vec3 scale{1.0f, 1.0f, 1.0f};

  /**
   * @brief Convert this TRS transform into a 4x4 transformation matrix.
   * @return 4x4 homogeneous transform matrix.
   */
  mat4 to_mat4() const;

  /**
   * @brief Compute the 3x3 normal transformation matrix (inverse-transpose of upper-left 3x3).
   * @return 3x3 normal matrix.
   */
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
/**
 * @brief Lightweight handle to an instantiated object in a PbrScene.
 *
 * Wraps a scene pointer and object record ID to provide transform, hierarchy,
 * animation, morph target, and bone-morph manipulation.
 */
class SceneObject {
public:
  SceneObject() = default;

  /**
   * @brief Construct a SceneObject handle for an existing scene record.
   * @param scene Owning PbrScene pointer.
   * @param id    Object record ID within @p scene.
   */
  SceneObject(PbrScene* scene, std::uint32_t id) : m_scene(scene), m_id(id) {}

  /**
   * @brief Check whether this handle refers to a valid object in a live scene.
   * @return True if valid, false otherwise.
   */
  bool valid() const;
  explicit operator bool() const { return valid(); }

  /**
   * @brief Return the internal object record ID.
   * @return Object ID.
   */
  std::uint32_t id() const { return m_id; }

  /**
   * @brief Return the root SceneNode index associated with this object.
   * @return Root node index in the owning PbrScene.
   */
  std::uint32_t root_node() const;

  /**
   * @brief Return the ModelAsset from which this object was instantiated.
   * @return Pointer to the source ModelAsset, or nullptr if invalid.
   */
  const ModelAsset* asset() const;

  /**
   * @brief Return the indices of MeshInstance records owned by this object.
   * @return Const reference to the mesh instance index vector.
   */
  const std::vector<std::uint32_t> &mesh_instances() const;

  /**
   * @brief Set the local translation of the object's root node.
   * @param pos New local position.
   */
  void set_position(const Math::vec3 &pos);

  /**
   * @brief Offset the local translation of the object's root node.
   * @param delta Translation delta to add.
   */
  void translate(const Math::vec3 &delta);

  /**
   * @brief Get the local translation of the object's root node.
   * @return Local position vector.
   */
  Math::vec3 position() const;

  /**
   * @brief Set the local rotation of the object's root node.
   * @param quat Quaternion (x, y, z, w).
   */
  void set_rotation(const Math::vec4 &quat);

  /**
   * @brief Set the local rotation of the object's root node from Euler angles.
   * @param yaw   Yaw angle in radians.
   * @param pitch Pitch angle in radians.
   * @param roll  Roll angle in radians.
   */
  void set_euler(float yaw, float pitch, float roll = 0.0f);

  /**
   * @brief Get the local rotation quaternion of the object's root node.
   * @return Quaternion (x, y, z, w).
   */
  Math::vec4 rotation() const;

  /**
   * @brief Set the non-uniform local scale of the object's root node.
   * @param s Scale factors along X, Y, Z.
   */
  void set_scale(const Math::vec3 &s);

  /**
   * @brief Set a uniform local scale on the object's root node.
   * @param uniform_scale Uniform scale factor.
   */
  void set_scale(float uniform_scale) { set_scale(Math::vec3(uniform_scale)); }

  /**
   * @brief Get the local scale of the object's root node.
   * @return Local scale vector.
   */
  Math::vec3 scale() const;

  /**
   * @brief Set the full local TRS transform of the object's root node.
   * @param t New local Transform.
   */
  void set_transform(const Transform &t);

  /**
   * @brief Get the cached world-space transformation matrix of the object's root node.
   * @return Const reference to the 4x4 world matrix.
   */
  const Math::mat4 &world_matrix() const;

  /**
   * @brief Extract the world-space position from the object's root world matrix.
   * @return World-space position.
   */
  Math::vec3 world_position() const;

  /**
   * @brief Show or hide all mesh instances belonging to this object.
   * @param visible True to render, false to hide.
   */
  void set_visible(bool visible);

  /**
   * @brief Reparent this object's root node under @p parent's root node.
   * @param parent Target parent SceneObject.
   */
  void attach_to(const SceneObject &parent);

  /**
   * @brief Reparent this object's root node under a named bone/node of @p parent.
   * @param parent    Target parent SceneObject owning the skeleton/node hierarchy.
   * @param bone_name Name of the target node/bone in @p parent.
   * @return True if the bone node was found and attachment succeeded.
   */
  bool attach_to_bone(const SceneObject &parent, std::string_view bone_name);

  /**
   * @brief Detach this object's root node from its current parent (making it a scene root).
   */
  void detach();

  /**
   * @brief Find a PbrScene node index belonging to this object by its glTF node name.
   * @param node_name Name of the node to look up.
   * @return Scene node index, or -1 if not found.
   */
  std::int32_t find_node(std::string_view node_name) const;

  /**
   * @brief Alias for find_node() for bone lookups.
   * @param bone_name Name of the bone node to look up.
   * @return Scene node index, or -1 if not found.
   */
  std::int32_t find_bone_node(std::string_view bone_name) const { return find_node(bone_name); }

  /**
   * @brief Get the world-space matrix of a named node belonging to this object.
   * @param node_name Name of the node.
   * @return World-space 4x4 matrix (identity if not found).
   */
  Math::mat4 node_world_matrix(std::string_view node_name) const;

  /**
   * @brief Get the world-space position of a named node belonging to this object.
   * @param node_name Name of the node.
   * @return World-space position (zero vector if not found).
   */
  Math::vec3 node_world_position(std::string_view node_name) const;

  /**
   * @brief Start playing a named animation clip on this object's AnimationPlayer.
   * @param clip_name Name of the animation clip in the source ModelAsset.
   * @param loop      Whether to loop playback.
   * @param speed     Playback speed multiplier.
   * @return True if the clip was found and started.
   */
  bool play_animation(std::string_view clip_name, bool loop = true, float speed = 1.0f);

  /**
   * @brief Start playing an animation clip by index on this object's AnimationPlayer.
   * @param clip_index Index of the animation clip in the source ModelAsset.
   * @param loop       Whether to loop playback.
   * @param speed      Playback speed multiplier.
   * @return True if the clip index is valid and playback started.
   */
  bool play_animation(std::size_t clip_index, bool loop = true, float speed = 1.0f);

  /**
   * @brief Smoothly crossfade from currently active animation(s) to a named clip.
   * @param clip_name     Name of the target animation clip in the source ModelAsset.
   * @param fade_duration Transition duration in seconds (<= 0 performs an immediate cut).
   * @param loop          Whether the target clip loops.
   * @param speed         Playback speed multiplier.
   * @param sync_phase    If true, start the target clip at the normalized cycle phase of the primary active layer.
   * @return True if the clip was found and the transition started.
   */
  bool crossfade_animation(std::string_view clip_name, float fade_duration = 0.2f, bool loop = true, float speed = 1.0f, bool sync_phase = false);

  /**
   * @brief Smoothly crossfade from currently active animation(s) to a clip by index.
   * @param clip_index    Index of the target animation clip in the source ModelAsset.
   * @param fade_duration Transition duration in seconds (<= 0 performs an immediate cut).
   * @param loop          Whether the target clip loops.
   * @param speed         Playback speed multiplier.
   * @param sync_phase    If true, start the target clip at the normalized cycle phase of the primary active layer.
   * @return True if the clip index is valid and the transition started.
   */
  bool crossfade_animation(std::size_t clip_index, float fade_duration = 0.2f, bool loop = true, float speed = 1.0f, bool sync_phase = false);

  /**
   * @brief Add an animation layer for manual multi-clip mixing.
   * @param clip_name Name of the animation clip in the source ModelAsset.
   * @param weight    Initial blend weight.
   * @param loop      Whether the clip loops.
   * @param speed     Playback speed multiplier.
   * @return Layer index, or -1 if the clip was not found or the handle is invalid.
   */
  std::int32_t add_animation_layer(std::string_view clip_name, float weight = 1.0f, bool loop = true, float speed = 1.0f);

  /**
   * @brief Add an animation layer by clip index for manual multi-clip mixing.
   * @param clip_index Index of the animation clip in the source ModelAsset.
   * @param weight     Initial blend weight.
   * @param loop       Whether the clip loops.
   * @param speed      Playback speed multiplier.
   * @return Layer index, or -1 if the index is out of range or the handle is invalid.
   */
  std::int32_t add_animation_layer(std::size_t clip_index, float weight = 1.0f, bool loop = true, float speed = 1.0f);

  /**
   * @brief Set the manual blend weight of an active animation layer.
   * @param layer_index Layer index returned by add_animation_layer().
   * @param weight      New blend weight.
   */
  void set_animation_layer_weight(std::size_t layer_index, float weight);

  /**
   * @brief Set the playback speed of an active animation layer.
   * @param layer_index Layer index returned by add_animation_layer().
   * @param speed       Playback speed multiplier.
   */
  void set_animation_layer_speed(std::size_t layer_index, float speed);

  /**
   * @brief Remove an active animation layer by index.
   * @param layer_index Layer index to remove.
   */
  void remove_animation_layer(std::size_t layer_index);

  /**
   * @brief Stop the currently playing animation on this object.
   */
  void stop_animation();

  /**
   * @brief Seek the active animation to a specific timestamp.
   * @param time Target playback time in seconds.
   */
  void set_animation_time(float time);

  /**
   * @brief Find a morph target index by name on this object's meshes.
   * @param target_name Morph target name.
   * @return Morph target index, or -1 if not found.
   */
  std::int32_t find_morph_target(std::string_view target_name) const;

  /**
   * @brief Set the weight of a morph target by index across this object's meshes.
   * @param target_index Morph target index.
   * @param weight       Blend weight.
   */
  void set_morph_weight(std::uint32_t target_index, float weight);

  /**
   * @brief Set the weight of a morph target by name across this object's meshes.
   * @param target_name Morph target name.
   * @param weight      Blend weight.
   * @return True if the morph target was found.
   */
  bool set_morph_weight(std::string_view target_name, float weight);

  /**
   * @brief Replace all morph target weights on this object's meshes.
   * @param weights Vector of morph target weights.
   */
  void set_morph_weights(const std::vector<float> &weights);

  /**
   * @brief Set multiple morph target weights by name.
   * @param named_weights List of (target name, weight) pairs.
   */
  void set_morph_weights(const std::vector<std::pair<std::string_view, float>> &named_weights);

  /**
   * @brief Set the weight of a named bone-driven morph on this object.
   * @param name   Bone morph clip name.
   * @param weight Blend weight.
   * @return True if the bone morph was found.
   */
  bool set_bone_morph_weight(std::string_view name, float weight);

  /**
   * @brief Set the weight of a bone-driven morph by index on this object.
   * @param index  Bone morph clip index in the source ModelAsset.
   * @param weight Blend weight.
   * @return True if the index is valid.
   */
  bool set_bone_morph_weight(std::size_t index, float weight);

  /**
   * @brief Replace all bone-driven morph weights on this object.
   * @param weights Vector of bone morph weights.
   */
  void set_bone_morph_weights(const std::vector<float> &weights);

  /**
   * @brief Reset all bone-driven morph weights on this object to zero.
   */
  void clear_bone_morphs();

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
  /**
   * @brief Create a new SceneNode in the scene hierarchy.
   * @param parent Parent node index, or -1 for a root node.
   * @param t      Initial local Transform.
   * @return Index of the newly created node.
   */
  uint32_t create_node(int32_t parent = -1, const Transform &t = {});

  /**
   * @brief Reparent an existing node under @p new_parent (or -1 to make it a root).
   * @param node_idx   Node index to reparent.
   * @param new_parent New parent node index, or -1.
   */
  void set_parent(uint32_t node_idx, int32_t new_parent);

  /**
   * @brief Set the full local transform of a node and mark its subtree dirty.
   * @param node_idx Node index.
   * @param t        New local Transform.
   */
  void set_node_transform(uint32_t node_idx, const Transform &t);

  /**
   * @brief Set the local translation of a node and mark its subtree dirty.
   * @param node_idx    Node index.
   * @param translation New local translation.
   */
  void set_node_translation(uint32_t node_idx, const Math::vec3 &translation);

  /**
   * @brief Set the local rotation quaternion of a node and mark its subtree dirty.
   * @param node_idx Node index.
   * @param rotation New local quaternion (x, y, z, w).
   */
  void set_node_rotation(uint32_t node_idx, const Math::vec4 &rotation);

  /**
   * @brief Set the local scale of a node and mark its subtree dirty.
   * @param node_idx Node index.
   * @param scale    New local scale.
   */
  void set_node_scale(uint32_t node_idx, const Math::vec3 &scale);

  /**
   * @brief Mark a node and its descendants dirty so world matrices are recomputed.
   * @param node_idx Node index to mark dirty.
   */
  void mark_dirty(uint32_t node_idx);

  /**
   * @brief Traverse dirty nodes in the scene graph and update cached world matrices.
   */
  void update_transforms();

  /**
   * @brief Attach a mesh from @p asset to an existing scene node.
   * @param node_idx   Target scene node index.
   * @param asset      Source ModelAsset.
   * @param mesh_index Mesh index within @p asset.
   * @return Index of the created MeshInstance.
   */
  uint32_t attach_mesh(uint32_t node_idx, const ModelAsset &asset, uint32_t mesh_index);

  /**
   * @brief Instantiate the entire node hierarchy, meshes, and skins of @p asset.
   * @param asset       Source ModelAsset.
   * @param t           Root transform for the instantiated object.
   * @param root_parent Optional parent node index (-1 for scene root).
   * @return Handle to the instantiated SceneObject.
   */
  SceneObject instantiate_model(const ModelAsset &asset, const Transform &t = {}, int32_t root_parent = -1);

  /**
   * @brief Instantiate a named node (and optionally its children) from @p asset.
   * @param asset       Source ModelAsset.
   * @param node_name   Name of the node in @p asset.
   * @param t           Root transform.
   * @param opts        Instantiation options (recursion, parent transform inheritance).
   * @param root_parent Optional parent node index (-1 for scene root).
   * @return Handle to the instantiated SceneObject (invalid if not found).
   */
  SceneObject instantiate_node(const ModelAsset &asset, std::string_view node_name, const Transform &t = {}, const InstantiateOptions &opts = {},
                               int32_t root_parent = -1);

  /**
   * @brief Instantiate a node by index (and optionally its children) from @p asset.
   * @param asset       Source ModelAsset.
   * @param node_index  Node index in @p asset.
   * @param t           Root transform.
   * @param opts        Instantiation options (recursion, parent transform inheritance).
   * @param root_parent Optional parent node index (-1 for scene root).
   * @return Handle to the instantiated SceneObject (invalid if out of range).
   */
  SceneObject instantiate_node(const ModelAsset &asset, uint32_t node_index, const Transform &t = {}, const InstantiateOptions &opts = {},
                               int32_t root_parent = -1);

  /**
   * @brief Instantiate a single named mesh from @p asset under a new root node.
   * @param asset       Source ModelAsset.
   * @param mesh_name   Name of the mesh in @p asset.
   * @param t           Root transform.
   * @param root_parent Optional parent node index (-1 for scene root).
   * @return Handle to the instantiated SceneObject (invalid if not found).
   */
  SceneObject instantiate_mesh(const ModelAsset &asset, std::string_view mesh_name, const Transform &t = {}, int32_t root_parent = -1);

  /**
   * @brief Instantiate a single mesh by index from @p asset under a new root node.
   * @param asset       Source ModelAsset.
   * @param mesh_index  Mesh index in @p asset.
   * @param t           Root transform.
   * @param root_parent Optional parent node index (-1 for scene root).
   * @return Handle to the instantiated SceneObject (invalid if out of range).
   */
  SceneObject instantiate_mesh(const ModelAsset &asset, uint32_t mesh_index, const Transform &t = {}, int32_t root_parent = -1);

  /**
   * @brief Attach a skinned mesh from @p part_asset onto an existing @p skeleton_owner's joints.
   * @param skeleton_owner SceneObject whose nodes provide the matching joint hierarchy.
   * @param part_asset     ModelAsset containing the skinned mesh part.
   * @param mesh_name      Name of the mesh in @p part_asset.
   * @return Handle to the attached SceneObject (invalid if not found or invalid owner).
   */
  SceneObject attach_skinned_mesh(const SceneObject &skeleton_owner, const ModelAsset &part_asset, std::string_view mesh_name);

  /**
   * @brief Attach a skinned mesh by index from @p part_asset onto an existing @p skeleton_owner's joints.
   * @param skeleton_owner SceneObject whose nodes provide the matching joint hierarchy.
   * @param part_asset     ModelAsset containing the skinned mesh part.
   * @param mesh_index     Mesh index in @p part_asset.
   * @return Handle to the attached SceneObject (invalid if out of range or invalid owner).
   */
  SceneObject attach_skinned_mesh(const SceneObject &skeleton_owner, const ModelAsset &part_asset, uint32_t mesh_index);

  /**
   * @brief Advance all active object animations, evaluate bone morphs, and update transforms.
   * @param dt Elapsed time in seconds since the previous frame.
   */
  void update_animations(float dt);

  /**
   * @brief Compute final joint skinning matrices for a skinned MeshInstance.
   * @param inst         MeshInstance to evaluate.
   * @param out_matrices Output vector populated with one 4x4 matrix per joint.
   */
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

  /**
   * @brief Count the total number of visible primitive instances across all meshes.
   * @return Total primitive instance count.
   */
  uint32_t total_primitive_instances() const;

  /**
   * @brief Count the total number of cluster-instance pairs across all visible meshes.
   * @return Total cluster-instance pair count.
   */
  uint32_t total_cluster_pairs() const;

  /**
   * @brief Count the number of cluster-instance pairs belonging to a specific ModelAsset.
   * @param asset Target ModelAsset.
   * @return Cluster-instance pair count for @p asset.
   */
  uint32_t total_cluster_pairs_for_asset(const ModelAsset &asset) const;

  /**
   * @brief Write GPU InstanceData records for all visible primitive instances.
   * @param dst              Destination buffer pointer.
   * @param deformed_offsets Optional per-primitive vertex offsets for pre-deformed dynamic meshes.
   */
  void write_instance_data(GltfPipeline::InstanceData* dst, const std::vector<uint32_t>* deformed_offsets = nullptr) const;

  /**
   * @brief Write ClusterInstancePair records for all visible primitive instances.
   * @param dst Destination buffer pointer.
   */
  void write_cluster_instance_pairs(ClusterInstancePair* dst) const;

  /**
   * @brief Write ClusterInstancePair records for visible primitives belonging to @p asset.
   * @param asset Target ModelAsset.
   * @param dst   Destination buffer pointer.
   * @return Number of pairs written.
   */
  uint32_t write_cluster_instance_pairs_for_asset(const ModelAsset &asset, ClusterInstancePair* dst) const;

  /**
   * @brief Collect the unique ModelAsset pointers referenced by visible mesh instances.
   * @return Deduplicated vector of ModelAsset pointers.
   */
  std::vector<const ModelAsset*> collect_assets() const;

  /**
   * @brief Populate draw batches for non-cluster / fallback rendering.
   * @param out Output vector of DrawBatch records.
   */
  void collect_draw_batches(std::vector<DrawBatch> &out) const;

  /**
   * @brief Destroy all nodes, mesh instances, and object records in the scene.
   */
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
    std::vector<float> bone_morph_weights;
    bool has_bone_morphs = false;
  };

  /**
   * @brief Re-apply an object's active animation and bone-morph pose to its scene nodes.
   * @param rec Object record to update.
   */
  void apply_object_pose(ObjectRecord &rec);

  /**
   * @brief Instantiate a filtered subset of nodes from @p asset into a new SceneObject.
   * @param asset                   Source ModelAsset.
   * @param t                       Root transform.
   * @param root_parent             Optional parent node index (-1 for scene root).
   * @param include_node            Per-node inclusion mask matching @p asset nodes.
   * @param apply_parent_transforms Whether to bake excluded ancestor transforms into root nodes.
   * @return Handle to the instantiated SceneObject.
   */
  SceneObject instantiate_nodes_subset(const ModelAsset &asset, const Transform &t, int32_t root_parent, const std::vector<bool> &include_node,
                                       bool apply_parent_transforms);

  /**
   * @brief Recursively propagate world matrices and dirty flags down the node hierarchy.
   * @param node_idx      Current node index.
   * @param parent_world  Parent node's world matrix.
   * @param parent_normal Parent node's world normal matrix.
   * @param parent_dirty  True if any ancestor was dirty this frame.
   */
  void update_node_recursive(uint32_t node_idx, const Math::mat4 &parent_world, const Math::mat3 &parent_normal, bool parent_dirty);

  std::vector<SceneNode> m_nodes;
  std::vector<MeshInstance> m_instances;
  std::vector<ObjectRecord> m_objects;
};

} // namespace Vroum3d::Pbr

#endif
