#ifndef VROUM3D_PBR_RENDERER_H_INCLUDED
#define VROUM3D_PBR_RENDERER_H_INCLUDED

#include "../compute/pipeline.h"
#include "../core/instance.h"
#include "../core/objects.h"
#include "../math/mat.hpp"
#include "../math/vec.hpp"
#include "../utility.h"
#include "geometry_types.hpp"
#include "gltf_pipeline.hpp"
#include "model_asset.h"
#include "scene.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>
#include <vulkan/vulkan_core.h>

namespace Vroum3d::Pbr
{

/**
 * Orchestrates GPU cluster culling (cluster_cull.comp) and indirect PBR rendering
 * (GltfPipeline + GltfBlendPipeline) for a ModelAsset and PbrScene.
 */
class PbrRenderer : public NonCopyable {
public:
  struct CullConfig
  {
    bool frustum_cull = true;
    bool backface_cone_cull = true;
    bool lod_cut = true;
    float lod_error_threshold = 1.0f;
    float fov_y_rad = 1.04719755f; // 60 deg
  };

  PbrRenderer(Core::DisplayInstance &instance, Core::PipelineResource &pr);
  ~PbrRenderer() { destroy(); }

  void init(const ModelAsset &asset, uint32_t max_instances = 1024, uint32_t max_cluster_pairs = 65536, uint32_t max_lights = 16);
  void destroy();

  void set_lights(const std::vector<GltfPipeline::Light> &lights, const Math::vec3 &ambient = Math::vec3(0.05f));

  CullConfig &cull_config() { return m_cull_config; }

  const CullConfig &cull_config() const { return m_cull_config; }

  void render(Core::CommandBufferRef<> cmd_buf, PbrScene &scene, const Math::mat4 &view_proj, const Math::vec3 &cam_pos, uint32_t viewport_w, uint32_t viewport_h,
              uint32_t debug_mode = 0);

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

  struct FrameData
  {
    FrameData(Core::Allocator &alloc) :
      uniform_buf(alloc), cull_uniform_buf(alloc), instance_buf(alloc), pair_buf(alloc), visible_draw_buf(alloc), draw_count_buf(alloc),
      indirect_draw_buf(alloc), blend_draw_count_buf(alloc), blend_indirect_draw_buf(alloc), blend_key_buf(alloc)
    {}

    void destroy()
    {
      uniform_buf.destroy();
      cull_uniform_buf.destroy();
      instance_buf.destroy();
      pair_buf.destroy();
      visible_draw_buf.destroy();
      draw_count_buf.destroy();
      indirect_draw_buf.destroy();
      blend_draw_count_buf.destroy();
      blend_indirect_draw_buf.destroy();
      blend_key_buf.destroy();
      cull_set = VK_NULL_HANDLE;
      pbr_set0 = VK_NULL_HANDLE;
      pbr_set3 = VK_NULL_HANDLE;
    }

    Core::Buffer uniform_buf;
    Core::Buffer cull_uniform_buf;
    Core::Buffer instance_buf;
    Core::Buffer pair_buf;
    Core::Buffer visible_draw_buf;
    Core::Buffer draw_count_buf;
    Core::Buffer indirect_draw_buf;
    Core::Buffer blend_draw_count_buf;
    Core::Buffer blend_indirect_draw_buf;
    Core::Buffer blend_key_buf;

    VkDescriptorSet cull_set = VK_NULL_HANDLE;
    VkDescriptorSet pbr_set0 = VK_NULL_HANDLE;
    VkDescriptorSet pbr_set3 = VK_NULL_HANDLE;
  };

  void create_dummy_resources();
  void create_descriptor_pool(const ModelAsset &asset);

  Core::DisplayInstance* m_instance;
  Core::PipelineResource* m_pipe_res;
  const ModelAsset* m_asset = nullptr;

  GltfPipeline m_opaque_pipe;
  GltfBlendPipeline m_blend_pipe;
  Compute::Pipeline m_cull_pipe;

  uint32_t m_max_instances = 0;
  uint32_t m_max_cluster_pairs = 0;
  uint32_t m_max_lights = 0;
  CullConfig m_cull_config;

  Core::Buffer m_light_buf;
  Core::Buffer m_dummy_candidate_count;
  Core::Buffer m_dummy_candidates;
  Core::Buffer m_dummy_hybrid_meta;

  Core::ImageAndView m_dummy_image;
  VkHandle<VkSampler> m_dummy_sampler;
  VkHandle<VkSampler> m_dummy_shadow_sampler;

  std::optional<Core::DescriptorPool> m_desc_pool;
  VkDescriptorSet m_pbr_set1 = VK_NULL_HANDLE;
  VkDescriptorSet m_pbr_set2 = VK_NULL_HANDLE;

  std::array<FrameData, Core::Instance::c_frames_in_flight> m_frames;
  std::vector<GltfPipeline::Light> m_lights;
  Math::vec3 m_ambient{0.05f, 0.05f, 0.05f};
};

} // namespace Vroum3d::Pbr

#endif
