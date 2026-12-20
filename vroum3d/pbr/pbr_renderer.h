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

  /**
   * @brief Construct a PbrRenderer bound to a DisplayInstance and PipelineResource.
   * @param instance Display instance owning the Vulkan device, swapchain, and frames in flight.
   * @param pr       Pipeline resource cache used to create graphics and compute pipelines.
   */
  PbrRenderer(Core::DisplayInstance &instance, Core::PipelineResource &pr);
  ~PbrRenderer() { destroy(); }

  /**
   * @brief Initialize renderer pipelines, shared descriptor pool, Hi-Z, shadow manager, and per-frame buffers.
   * @param max_instances     Maximum number of primitive instances per frame.
   * @param max_cluster_pairs Maximum number of cluster-instance pairs per frame.
   * @param max_lights        Maximum number of lights in the light buffer.
   */
  void init(uint32_t max_instances = 1024, uint32_t max_cluster_pairs = 65536, uint32_t max_lights = 16);

  /**
   * @brief Initialize the renderer and immediately register @p asset.
   * @param asset             Initial ModelAsset to register.
   * @param max_instances     Maximum number of primitive instances per frame.
   * @param max_cluster_pairs Maximum number of cluster-instance pairs per frame.
   * @param max_lights        Maximum number of lights in the light buffer.
   */
  void init(const ModelAsset &asset, uint32_t max_instances = 1024, uint32_t max_cluster_pairs = 65536, uint32_t max_lights = 16);

  /**
   * @brief Release all GPU resources, pipelines, descriptor pools, and registered asset states.
   */
  void destroy();

  /**
   * @brief Register a ModelAsset and allocate its GPU descriptor sets and cull/indirect buffers once.
   * @param asset ModelAsset to register.
   */
  void register_asset(const ModelAsset &asset);

  /**
   * @brief Unregister a ModelAsset and free its per-asset renderer GPU resources.
   * @param asset ModelAsset to unregister.
   */
  void unregister_asset(const ModelAsset &asset);

  /**
   * @brief Upload scene lights and ambient term for subsequent frames.
   * @param lights  List of directional/point/spot lights.
   * @param ambient Global ambient radiance.
   */
  void set_lights(const std::vector<GltfPipeline::Light> &lights, const Math::vec3 &ambient = Math::vec3(0.05f));

  /**
   * @brief Bake static shadow maps once for all lights using the current scene transforms.
   * @param scene Scene whose static geometry casts shadows.
   */
  void bake_static_shadows(PbrScene &scene);

  /**
   * @brief Record per-frame dynamic shadow map passes into @p cmd_buf before render().
   * @param cmd_buf Active command buffer.
   * @param scene   Scene to render into dynamic shadow maps.
   */
  void render_dynamic_shadows(Core::CommandBufferRef<> cmd_buf, PbrScene &scene);

  /**
   * @brief Access mutable culling configuration.
   * @return Reference to CullConfig.
   */
  CullConfig &cull_config() { return m_cull_config; }

  /**
   * @brief Access read-only culling configuration.
   * @return Const reference to CullConfig.
   */
  const CullConfig &cull_config() const { return m_cull_config; }

  /**
   * @brief Cull and render @p scene using an explicit view-projection matrix and camera position.
   * @param cmd_buf         Active command buffer.
   * @param scene           Scene to render.
   * @param view_proj       Combined view-projection matrix.
   * @param cam_pos         World-space camera position.
   * @param viewport_w      Render target width in pixels.
   * @param viewport_h      Render target height in pixels.
   * @param debug_mode      Optional shader debug visualization mode.
   * @param end_render_pass Whether to end the dynamic render pass after drawing.
   */
  void render(Core::CommandBufferRef<> cmd_buf, PbrScene &scene, const Math::mat4 &view_proj, const Math::vec3 &cam_pos, uint32_t viewport_w, uint32_t viewport_h,
              uint32_t debug_mode = 0, bool end_render_pass = true);

  /**
   * @brief Cull and render @p scene using a PerspectiveCamera (enables Hi-Z occlusion culling).
   * @param cmd_buf         Active command buffer.
   * @param scene           Scene to render.
   * @param cam             PerspectiveCamera providing view, projection, and near plane.
   * @param viewport_w      Render target width in pixels.
   * @param viewport_h      Render target height in pixels.
   * @param debug_mode      Optional shader debug visualization mode.
   * @param end_render_pass Whether to end the dynamic render pass after drawing.
   */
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
    void destroy()
    {
      deformed_offsets.clear();
      dynamic_prepared = false;
      shadow_set0 = VK_NULL_HANDLE;
      shadow_alpha_set0 = VK_NULL_HANDLE;
    }

    VkDeviceSize uniform_ofs = 0;
    VkDeviceSize light_ofs = 0;
    VkDeviceSize instance_ofs = 0;
    VkDeviceSize deform_task_ofs = 0;
    VkDeviceSize joint_matrix_ofs = 0;
    VkDeviceSize active_morph_ofs = 0;
    VkDeviceSize deformed_vertex_ofs = 0;

    std::vector<uint32_t> deformed_offsets;
    bool dynamic_prepared = false;

    VkDescriptorSet shadow_set0 = VK_NULL_HANDLE;
    VkDescriptorSet shadow_alpha_set0 = VK_NULL_HANDLE;
  };

  struct AssetFrameData
  {
    void destroy()
    {
      pbr_set0 = VK_NULL_HANDLE;
      cull_set = VK_NULL_HANDLE;
      cull_set_p2 = VK_NULL_HANDLE;
      skin_morph_set = VK_NULL_HANDLE;
      pbr_set3 = VK_NULL_HANDLE;
      shadow_set1 = VK_NULL_HANDLE;
    }

    VkDeviceSize cull_uniform_ofs = 0;
    VkDeviceSize cull_uniform_p2_ofs = 0;
    VkDeviceSize pair_ofs = 0;

    VkDeviceSize visible_draw_ofs = 0;
    VkDeviceSize draw_count_ofs = 0;
    VkDeviceSize blend_draw_count_ofs = 0;
    VkDeviceSize candidate_count_ofs = 0;
    VkDeviceSize p1_clear_size = 0;
    VkDeviceSize p2_clear_size = 0;
    VkDeviceSize indirect_draw_ofs = 0;
    VkDeviceSize blend_indirect_draw_ofs = 0;
    VkDeviceSize blend_key_ofs = 0;
    VkDeviceSize candidate_ofs = 0;

    VkDescriptorSet pbr_set0 = VK_NULL_HANDLE;
    VkDescriptorSet cull_set = VK_NULL_HANDLE;
    VkDescriptorSet cull_set_p2 = VK_NULL_HANDLE;
    VkDescriptorSet skin_morph_set = VK_NULL_HANDLE;
    VkDescriptorSet pbr_set3 = VK_NULL_HANDLE;
    VkDescriptorSet shadow_set1 = VK_NULL_HANDLE;
  };

  struct AssetData
  {
    AssetData(Core::Allocator &alloc) : host_buf(alloc), device_buf(alloc) {}

    void destroy()
    {
      for(auto &af: frames) af.destroy();
      if(host_ptr)
      {
        host_buf.unmap();
        host_ptr = nullptr;
      }
      host_buf.destroy();
      device_buf.destroy();
      desc_pool.reset();
      pbr_set1 = VK_NULL_HANDLE;
      pbr_set2 = VK_NULL_HANDLE;
    }

    Core::Buffer host_buf;
    Core::Buffer device_buf;
    char* host_ptr = nullptr;

    std::optional<Core::DescriptorPool> desc_pool;
    VkDescriptorSet pbr_set1 = VK_NULL_HANDLE;
    VkDescriptorSet pbr_set2 = VK_NULL_HANDLE;
    std::array<AssetFrameData, Core::Instance::c_frames_in_flight> frames;
  };

  /**
   * @brief Create 1x1 fallback textures/samplers and empty buffers for unbound descriptor slots.
   */
  void create_dummy_resources();

  /**
   * @brief Create the shared descriptor pool used by per-asset and per-frame descriptor sets.
   */
  void create_shared_descriptor_pool();

  /**
   * @brief Refresh shadow map image/sampler descriptors across registered assets.
   */
  void update_shadow_descriptors();

  /**
   * @brief Automatically register any ModelAssets referenced by @p scene that are not yet registered.
   * @param scene Scene to inspect for assets.
   */
  void ensure_scene_assets_registered(const PbrScene &scene);

  /**
   * @brief Build per-asset shadow draw bindings for the given frame in flight.
   * @param scene     Scene providing mesh instances.
   * @param frame_idx Frame-in-flight index.
   * @return Vector of AssetShadowBinding structs.
   */
  std::vector<ShadowMapManager::AssetShadowBinding> build_shadow_bindings(const PbrScene &scene, uint32_t frame_idx) const;

  /**
   * @brief Create or resize the Hi-Z depth pyramid image, mip views, and compute descriptor sets.
   * @param viewport_w Viewport width in pixels.
   * @param viewport_h Viewport height in pixels.
   */
  void ensure_hiz_resources(uint32_t viewport_w, uint32_t viewport_h);

  /**
   * @brief Destroy Hi-Z depth pyramid resources and descriptor sets.
   */
  void destroy_hiz_resources();

  /**
   * @brief Dispatch compute passes to downsample the depth buffer into the Hi-Z mip chain.
   * @param cmd_buf    Active command buffer.
   * @param frame_idx  Frame-in-flight index.
   * @param viewport_w Viewport width in pixels.
   * @param viewport_h Viewport height in pixels.
   */
  void build_hiz_pyramid(Core::CommandBufferRef<> cmd_buf, uint32_t frame_idx, uint32_t viewport_w, uint32_t viewport_h);

  /**
   * @brief Lazily allocate per-frame skinning/morph host and deformed vertex buffers and bind them across registered assets.
   */
  void ensure_dynamic_buffers();

  /**
   * @brief Update skin/morph and deformed vertex buffer descriptors for a single registered asset.
   * @param asset Source ModelAsset.
   * @param ad    Registered AssetData to update.
   */
  void write_dynamic_descriptors(const ModelAsset &asset, AssetData &ad);

  /**
   * @brief Evaluate CPU skinning and morph target blending into per-frame deformed vertex buffers.
   * @param cmd_buf   Active command buffer.
   * @param scene     Scene containing animated/morphed instances.
   * @param frame_idx Frame-in-flight index.
   */
  void prepare_dynamic_instances(Core::CommandBufferRef<> cmd_buf, PbrScene &scene, uint32_t frame_idx);

  /**
   * @brief Core rendering implementation shared by both public render() overloads.
   * @param cmd_buf         Active command buffer.
   * @param scene           Scene to render.
   * @param view_proj       Combined view-projection matrix.
   * @param view            View matrix (used for Hi-Z reprojection).
   * @param proj_params     Projection parameters (x_scale, y_scale, etc.).
   * @param znear           Near clip plane distance.
   * @param cam_pos         World-space camera position.
   * @param viewport_w      Render target width in pixels.
   * @param viewport_h      Render target height in pixels.
   * @param debug_mode      Shader debug visualization mode.
   * @param allow_hiz       Whether Hi-Z occlusion culling is enabled for this call.
   * @param end_render_pass Whether to end the dynamic render pass after drawing.
   */
  void render_internal(Core::CommandBufferRef<> cmd_buf, PbrScene &scene, const Math::mat4 &view_proj, const Math::mat4 &view,
                       const Math::vec4 &proj_params, float znear, const Math::vec3 &cam_pos, uint32_t viewport_w, uint32_t viewport_h, uint32_t debug_mode,
                       bool allow_hiz, bool end_render_pass);

  /**
   * @brief Compute the world-space axis-aligned bounding box enclosing all visible scene geometry.
   * @param scene Scene to measure.
   * @return Combined world-space AABB.
   */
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
  Core::Buffer m_shared_host_buf;
  Core::Buffer m_shared_dynamic_host_buf;
  Core::Buffer m_shared_deformed_buf;
  char* m_shared_host_ptr = nullptr;
  char* m_shared_dynamic_host_ptr = nullptr;
  bool m_dynamic_buffers_ready = false;
  VkDeviceSize m_buffer_align = 256;
  VkDeviceSize m_light_buf_size = 0;
  VkDeviceSize m_inst_buf_size = 0;
  VkDeviceSize m_deform_task_buf_size = 0;
  VkDeviceSize m_joint_mat_buf_size = 0;
  VkDeviceSize m_active_morph_buf_size = 0;
  VkDeviceSize m_deformed_vert_buf_size = 0;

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
