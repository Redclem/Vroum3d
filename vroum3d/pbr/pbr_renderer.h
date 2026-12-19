#ifndef VROUM3D_PBR_RENDERER_H_INCLUDED
#define VROUM3D_PBR_RENDERER_H_INCLUDED

#include "../compute/pipeline.h"
#include "../core/instance.h"
#include "../core/objects.h"
#include "../math/camera.hpp"
#include "../math/mat.hpp"
#include "../math/vec.hpp"
#include "../utility.h"
#include "geometry_types.hpp"
#include "gltf_pipeline.hpp"
#include "model_asset.h"
#include "scene.h"
#include "shadow_maps.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>
#include <vulkan/vulkan_core.h>

namespace Vroum3d::Pbr
{

/**
 * Orchestrates GPU cluster culling (cluster_cull.comp), 2-phase Hi-Z occlusion culling
 * (hiz_reduce.comp), shadow passes, and indirect PBR rendering across one or more ModelAssets.
 */
class PbrRenderer : public NonCopyable {
public:
  struct CullConfig
  {
    bool frustum_cull = true;
    bool backface_cone_cull = true;
    bool lod_cut = true;
    bool hiz_cull = true;
    float lod_error_threshold = 1.0f;
    float fov_y_rad = 1.04719755f; // 60 deg
  };

  PbrRenderer(Core::DisplayInstance &instance, Core::PipelineResource &pr);
  ~PbrRenderer() { destroy(); }

  void init(uint32_t max_instances = 1024, uint32_t max_cluster_pairs = 65536, uint32_t max_lights = 16);
  void init(const ModelAsset &asset, uint32_t max_instances = 1024, uint32_t max_cluster_pairs = 65536, uint32_t max_lights = 16);
  void destroy();

  /** Register a ModelAsset and allocate its GPU descriptor sets and cull/indirect buffers once. */
  void register_asset(const ModelAsset &asset);
  void unregister_asset(const ModelAsset &asset);

  void set_lights(const std::vector<GltfPipeline::Light> &lights, const Math::vec3 &ambient = Math::vec3(0.05f));

  /** Bake static shadow maps once for all lights using the current scene transforms. */
  void bake_static_shadows(PbrScene &scene);

  /** Record per-frame dynamic shadow map passes into cmd_buf before render(). */
  void render_dynamic_shadows(Core::CommandBufferRef<> cmd_buf, PbrScene &scene);

  CullConfig &cull_config() { return m_cull_config; }

  const CullConfig &cull_config() const { return m_cull_config; }

  void render(Core::CommandBufferRef<> cmd_buf, PbrScene &scene, const Math::mat4 &view_proj, const Math::vec3 &cam_pos, uint32_t viewport_w, uint32_t viewport_h,
              uint32_t debug_mode = 0, bool end_render_pass = true);

  void render(Core::CommandBufferRef<> cmd_buf, PbrScene &scene, const Math::PerspectiveCamera &cam, uint32_t viewport_w, uint32_t viewport_h,
              uint32_t debug_mode = 0, bool end_render_pass = true);

private:
  struct CullUniform
  {
    Math::vec4 frustum_planes[6];
    Math::mat4 hiz_view = Math::mat4::identity();
    Math::vec4 proj_params{1.0f, 1.0f, 0.0f, 0.0f};
    Math::vec3 cam_pos{0.0f, 0.0f, 0.0f};
    float lod_scale = 1.0f;
    uint32_t cluster_count = 0;
    uint32_t flags = 0;
    float lod_error_threshold = 1.0f;
    float znear = 0.1f;
    uint32_t hiz_width = 1;
    uint32_t hiz_height = 1;
    uint32_t hiz_miplevels = 1;
    uint32_t phase = 0;
  };

  static_assert(sizeof(CullUniform) == 224);

  struct DeformTask
  {
    uint32_t rest_vertex_offset = 0;
    uint32_t deformed_vertex_offset = 0;
    uint32_t vertex_count = 0;
    uint32_t skin_vertex_offset = 0;
    uint32_t joint_matrix_offset = 0;
    uint32_t morph_delta_offset = 0;
    uint32_t active_morph_offset = 0;
    uint32_t active_morph_count = 0;
  };

  static_assert(sizeof(DeformTask) == 32);

  struct ActiveMorph
  {
    uint32_t target_index = 0;
    float weight = 0.0f;
  };

  static_assert(sizeof(ActiveMorph) == 8);

  struct FrameData
  {
    FrameData(Core::Allocator &alloc) :
      uniform_buf(alloc), light_buf(alloc), instance_buf(alloc), deform_task_buf(alloc), joint_matrix_buf(alloc), active_morph_buf(alloc),
      deformed_vertex_buf(alloc)
    {}

    void destroy()
    {
      uniform_buf.destroy();
      light_buf.destroy();
      instance_buf.destroy();
      deform_task_buf.destroy();
      joint_matrix_buf.destroy();
      active_morph_buf.destroy();
      deformed_vertex_buf.destroy();
      deformed_offsets.clear();
      dynamic_prepared = false;
      shadow_set0 = VK_NULL_HANDLE;
      shadow_alpha_set0 = VK_NULL_HANDLE;
    }

    Core::Buffer uniform_buf;
    Core::Buffer light_buf;
    Core::Buffer instance_buf;
    Core::Buffer deform_task_buf;
    Core::Buffer joint_matrix_buf;
    Core::Buffer active_morph_buf;
    Core::Buffer deformed_vertex_buf;

    std::vector<uint32_t> deformed_offsets;
    bool dynamic_prepared = false;

    VkDescriptorSet shadow_set0 = VK_NULL_HANDLE;
    VkDescriptorSet shadow_alpha_set0 = VK_NULL_HANDLE;
  };

  struct AssetFrameData
  {
    AssetFrameData(Core::Allocator &alloc) :
      cull_uniform_buf(alloc), cull_uniform_p2_buf(alloc), pair_buf(alloc), visible_draw_buf(alloc), draw_count_buf(alloc),
      indirect_draw_buf(alloc), blend_draw_count_buf(alloc), blend_indirect_draw_buf(alloc), blend_key_buf(alloc),
      candidate_count_buf(alloc), candidate_buf(alloc)
    {}

    void destroy()
    {
      cull_uniform_buf.destroy();
      cull_uniform_p2_buf.destroy();
      pair_buf.destroy();
      visible_draw_buf.destroy();
      draw_count_buf.destroy();
      indirect_draw_buf.destroy();
      blend_draw_count_buf.destroy();
      blend_indirect_draw_buf.destroy();
      blend_key_buf.destroy();
      candidate_count_buf.destroy();
      candidate_buf.destroy();
      pbr_set0 = VK_NULL_HANDLE;
      cull_set = VK_NULL_HANDLE;
      cull_set_p2 = VK_NULL_HANDLE;
      skin_morph_set = VK_NULL_HANDLE;
      pbr_set3 = VK_NULL_HANDLE;
      shadow_set1 = VK_NULL_HANDLE;
    }

    Core::Buffer cull_uniform_buf;
    Core::Buffer cull_uniform_p2_buf;
    Core::Buffer pair_buf;
    Core::Buffer visible_draw_buf;
    Core::Buffer draw_count_buf;
    Core::Buffer indirect_draw_buf;
    Core::Buffer blend_draw_count_buf;
    Core::Buffer blend_indirect_draw_buf;
    Core::Buffer blend_key_buf;
    Core::Buffer candidate_count_buf;
    Core::Buffer candidate_buf;

    VkDescriptorSet pbr_set0 = VK_NULL_HANDLE;
    VkDescriptorSet cull_set = VK_NULL_HANDLE;
    VkDescriptorSet cull_set_p2 = VK_NULL_HANDLE;
    VkDescriptorSet skin_morph_set = VK_NULL_HANDLE;
    VkDescriptorSet pbr_set3 = VK_NULL_HANDLE;
    VkDescriptorSet shadow_set1 = VK_NULL_HANDLE;
  };

  struct AssetData
  {
    AssetData(Core::Allocator &alloc) : frames{AssetFrameData(alloc), AssetFrameData(alloc)} {}

    void destroy()
    {
      for(auto &af: frames) af.destroy();
      desc_pool.reset();
      pbr_set1 = VK_NULL_HANDLE;
      pbr_set2 = VK_NULL_HANDLE;
    }

    std::optional<Core::DescriptorPool> desc_pool;
    VkDescriptorSet pbr_set1 = VK_NULL_HANDLE;
    VkDescriptorSet pbr_set2 = VK_NULL_HANDLE;
    std::array<AssetFrameData, Core::Instance::c_frames_in_flight> frames;
  };

  void create_dummy_resources();
  void create_shared_descriptor_pool();
  void update_shadow_descriptors();
  void ensure_scene_assets_registered(const PbrScene &scene);
  std::vector<ShadowMapManager::AssetShadowBinding> build_shadow_bindings(const PbrScene &scene, uint32_t frame_idx) const;
  void ensure_hiz_resources(uint32_t viewport_w, uint32_t viewport_h);
  void destroy_hiz_resources();
  void build_hiz_pyramid(Core::CommandBufferRef<> cmd_buf, uint32_t frame_idx, uint32_t viewport_w, uint32_t viewport_h);
  void prepare_dynamic_instances(Core::CommandBufferRef<> cmd_buf, PbrScene &scene, uint32_t frame_idx);
  void render_internal(Core::CommandBufferRef<> cmd_buf, PbrScene &scene, const Math::mat4 &view_proj, const Math::mat4 &view,
                       const Math::vec4 &proj_params, float znear, const Math::vec3 &cam_pos, uint32_t viewport_w, uint32_t viewport_h, uint32_t debug_mode,
                       bool allow_hiz, bool end_render_pass);
  Math::AABB compute_scene_aabb(const PbrScene &scene) const;

  Core::DisplayInstance* m_instance;
  Core::PipelineResource* m_pipe_res;
  bool m_initialized = false;

  GltfPipeline m_opaque_pipe;
  GltfBlendPipeline m_blend_pipe;
  Compute::Pipeline m_cull_pipe;
  Compute::Pipeline m_hiz_pipe;
  Compute::Pipeline m_skin_morph_pipe;
  ShadowPipeline<false> m_shadow_pipe;
  ShadowPipeline<true> m_shadow_pipe_alpha;
  ShadowMapManager m_shadow_mgr;
  bool m_shadows_bound = false;

  uint32_t m_max_instances = 0;
  uint32_t m_max_cluster_pairs = 0;
  uint32_t m_max_lights = 0;
  CullConfig m_cull_config;

  Core::Buffer m_dummy_ssbo;

  Core::ImageAndView m_dummy_image;
  VkHandle<VkSampler> m_dummy_sampler;
  VkHandle<VkSampler> m_dummy_shadow_sampler;

  Core::ImageAndView m_hiz_image;
  std::vector<VkImageView> m_hiz_mip_views;
  std::optional<Core::DescriptorPool> m_hiz_pool;
  std::array<VkDescriptorSet, Core::Instance::c_frames_in_flight> m_hiz_mip0_sets{};
  std::array<VkImageView, Core::Instance::c_frames_in_flight> m_bound_depth_views{};
  std::vector<VkDescriptorSet> m_hiz_mip_sets;
  uint32_t m_hiz_w = 0;
  uint32_t m_hiz_h = 0;
  uint32_t m_hiz_mips = 0;
  bool m_hiz_valid = false;
  Math::mat4 m_prev_hiz_view = Math::mat4::identity();
  Math::vec4 m_prev_proj_params{1.0f, 1.0f, 0.0f, 0.0f};
  float m_prev_znear = 0.1f;

  std::optional<Core::DescriptorPool> m_desc_pool;
  std::array<FrameData, Core::Instance::c_frames_in_flight> m_frames;
  std::unordered_map<const ModelAsset*, AssetData> m_assets;
  std::vector<GltfPipeline::Light> m_lights;
  Math::vec3 m_ambient{0.05f, 0.05f, 0.05f};
};

} // namespace Vroum3d::Pbr

#endif
