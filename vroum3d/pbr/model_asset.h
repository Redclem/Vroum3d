#ifndef VROUM3D_PBR_MODEL_ASSET_H_INCLUDED
#define VROUM3D_PBR_MODEL_ASSET_H_INCLUDED

#include "../collision/collision_world.h"
#include "../collision/shapes.h"
#include "../core/instance.h"
#include "../math/geometry.h"
#include "../math/mat.hpp"
#include "../math/vec.hpp"
#include "../utility.h"
#include "animation.h"
#include "geometry_types.hpp"
#include "gltf.h"
#include "gltf_pipeline.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <vulkan/vulkan_core.h>

namespace Vroum3d::Pbr
{

/**
 * Owns all GPU resources and CPU metadata for a single loaded glTF model/scene.
 * Meshes are stored in local space so nodes and runtime MeshInstances can share geometry.
 */
class ModelAsset : public NonCopyable {
  friend class GltfLoader;

public:
  using vec3 = Math::vec3;
  using vec4 = Math::vec4;
  using mat3 = Math::mat3;
  using mat4 = Math::mat4;
  using AABB = Math::AABB;

  struct GpuImage
  {
    VkHandle<VkImage> image;
    VkHandle<VkImageView> view;
    Core::Allocator::OwnedMemory mem;
    uint32_t set_index = 0;
    int w = 0, h = 0;
    uint32_t miplevels = 1;
  };

  struct PrimitiveDesc
  {
    VkDeviceSize first_index = 0;
    VkDeviceSize first_vertex = 0;
    uint32_t n_index = 0;
    uint32_t n_vertex = 0;
    uint32_t material_index = 0;
    uint32_t alpha_mode = 0;
    AABB aabb;

    uint32_t first_cluster = 0;
    uint32_t cluster_count = 0;
    uint32_t cluster_first_index = 0;
    uint32_t cluster_index_count = 0;

    bool has_skin = false;
    uint32_t skin_vertex_offset = 0; // offset in SkinVertex elements
    uint32_t n_morph_targets = 0;
    uint32_t morph_delta_offset = 0; // offset in MorphDelta elements (target t, vertex v -> offset + t * n_vertex + v)
  };

  struct MeshDesc
  {
    std::string name;
    std::vector<PrimitiveDesc> primitives;
    std::vector<float> default_weights;
    std::vector<std::string> morph_target_names;
    AABB aabb;

    int32_t find_morph_target(std::string_view target_name) const;
  };

  struct NodeDesc
  {
    std::string name;
    vec3 translation{0.0f, 0.0f, 0.0f};
    vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
    vec3 scale{1.0f, 1.0f, 1.0f};
    mat4 local_matrix = mat4::identity();
    mat3 local_normal_matrix = mat3::identity();
    bool has_matrix = false;
    int32_t parent = -1;
    int32_t mesh_index = -1;
    int32_t skin_index = -1;
    bool collision_only = false;
    std::vector<float> weights;
    std::vector<uint32_t> children;
  };

  struct CollisionMeshDesc
  {
    std::string name;
    std::vector<Collision::Triangle> triangles;
  };

  ModelAsset() = default;
  ModelAsset(ModelAsset &&other) noexcept;
  ModelAsset &operator=(ModelAsset &&other) noexcept;
  ~ModelAsset() { destroy(); }

  /** @brief Convenience loader: parses, processes in local space, uploads to GPU, and returns a ModelAsset. */
  static ModelAsset load(Core::Instance &instance, const char* file_pth, GeometryProcessConfig config = {});

  /** @brief Release all owned Vulkan buffers, images, samplers, and CPU metadata. */
  void destroy();

  /** @brief Return true if this ModelAsset holds uploaded GPU resources. */
  bool valid() const { return m_instance != nullptr; }

  /** @brief Return the unified GPU buffer containing materials, vertices, indices, clusters, skinning, and morphs. */
  const VkHandle<VkBuffer> &buffer() const { return m_buffer; }

  /** @brief Return byte offset of MaterialData[] inside buffer(). */
  VkDeviceSize material_offset() const { return m_material_offset; }

  /** @brief Return byte offset of PackedVertex[] inside buffer(). */
  VkDeviceSize vertex_offset() const { return m_vertex_offset; }

  /** @brief Return byte offset of raw index_t[] inside buffer(). */
  VkDeviceSize index_offset() const { return m_index_offset; }

  /** @brief Return byte offset of cluster-reordered index_t[] inside buffer(). */
  VkDeviceSize cluster_index_offset() const { return m_cluster_index_offset; }

  /** @brief Return byte offset of GpuCluster[] inside buffer(). */
  VkDeviceSize cluster_offset() const { return m_cluster_offset; }

  /** @brief Return byte offset of SkinVertex[] inside buffer(). */
  VkDeviceSize skin_offset() const { return m_skin_offset; }

  /** @brief Return byte offset of MorphDelta[] inside buffer(). */
  VkDeviceSize morph_offset() const { return m_morph_offset; }

  /** @brief Return true if this asset contains skeletal skinning data. */
  bool has_skinning() const { return !m_skins.empty() && m_n_skin_vertices > 0; }

  /** @brief Return true if this asset contains morph target deltas. */
  bool has_morphs() const { return m_n_morph_deltas > 0; }

  uint32_t n_clusters() const { return m_n_clusters; }

  uint32_t n_cluster_indices() const { return m_n_cluster_indices; }

  const std::vector<GpuImage> &images() const { return m_images; }

  const std::vector<VkHandle<VkSampler>> &samplers() const { return m_samplers; }

  const std::vector<GltfLoader::Material> &materials() const { return m_materials; }

  const std::vector<MeshDesc> &meshes() const { return m_meshes; }

  const std::vector<NodeDesc> &nodes() const { return m_nodes; }

  const std::vector<SkinDesc> &skins() const { return m_skins; }

  const std::vector<AnimationClip> &animations() const { return m_animations; }

  const std::vector<BoneMorphClip> &bone_morphs() const { return m_bone_morphs; }

  /** @brief Find a mesh index by name, or -1 if not found. */
  int32_t find_mesh(std::string_view name) const;
  /** @brief Find a node index by name, or -1 if not found. */
  int32_t find_node(std::string_view name) const;
  /** @brief Find an animation clip index by name, or -1 if not found. */
  int32_t find_animation(std::string_view name) const;
  /** @brief Find an extracted bone morph index by name, or -1 if not found. */
  int32_t find_bone_morph(std::string_view name) const;

  /** @brief Register a pre-built BoneMorphClip on this asset. */
  void add_bone_morph(BoneMorphClip clip) { m_bone_morphs.push_back(std::move(clip)); }

  /** @brief Extract and register a BoneMorphClip from @p animation_index at @p sample_time. */
  std::size_t add_bone_morph_from_animation(std::size_t animation_index, float sample_time = 0.0f);
  /** @brief Find a morph target index by name on @p mesh_index, or -1 if not found. */
  int32_t find_morph_target(std::string_view name, uint32_t mesh_index = 0) const;

  const std::vector<GltfPipeline::Light> &lights() const { return m_lights; }

  const std::vector<CollisionMeshDesc> &collision_meshes() const { return m_collision_meshes; }

  const std::vector<GltfLoader::CameraInfo> &cameras() const { return m_cameras; }

  const AABB &aabb() const { return m_aabb; }

  /** @brief Write texture image views into descriptor set @p ds at @p binding. */
  void write_texture_set(VkDescriptorSet ds, uint32_t binding) const;
  /** @brief Write samplers into descriptor set @p ds at @p binding. */
  void write_samplers_set(VkDescriptorSet ds, uint32_t binding) const;
  /** @brief Write the material storage buffer descriptor into @p ds at @p binding. */
  void write_material_buffer(VkDescriptorSet ds, uint32_t binding) const;

private:
  Core::Instance* m_instance = nullptr;
  VkHandle<VkBuffer> m_buffer;
  Core::Allocator::OwnedMemory m_buffer_mem;

  VkDeviceSize m_material_offset = 0;
  VkDeviceSize m_vertex_offset = 0;
  VkDeviceSize m_index_offset = 0;
  VkDeviceSize m_cluster_index_offset = 0;
  VkDeviceSize m_cluster_offset = 0;
  VkDeviceSize m_skin_offset = 0;
  VkDeviceSize m_morph_offset = 0;
  uint32_t m_n_clusters = 0;
  uint32_t m_n_cluster_indices = 0;
  uint32_t m_n_skin_vertices = 0;
  uint32_t m_n_morph_deltas = 0;

  std::vector<GpuImage> m_images;
  std::vector<VkHandle<VkSampler>> m_samplers;
  std::vector<GltfLoader::Material> m_materials;
  std::vector<MeshDesc> m_meshes;
  std::vector<NodeDesc> m_nodes;
  std::vector<SkinDesc> m_skins;
  std::vector<AnimationClip> m_animations;
  std::vector<BoneMorphClip> m_bone_morphs;
  std::vector<GltfPipeline::Light> m_lights;
  std::vector<CollisionMeshDesc> m_collision_meshes;
  std::vector<GltfLoader::CameraInfo> m_cameras;
  AABB m_aabb;
};

/** Registers all COL_ collision meshes from @p asset into @p world, transformed by @p world_transform. */
std::vector<Collision::ColliderId> add_collision_meshes(Collision::CollisionWorld &world, const ModelAsset &asset,
                                                        const Math::mat4 &world_transform = Math::mat4::identity(), std::uint32_t layer = 1,
                                                        std::uint64_t user_data = 0);

} // namespace Vroum3d::Pbr

#endif
