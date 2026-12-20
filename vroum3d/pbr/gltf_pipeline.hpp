#ifndef VROUM3D_PBR_GLTF_PIPELINE_HPP_INCLUDED
#define VROUM3D_PBR_GLTF_PIPELINE_HPP_INCLUDED

#include "../core/instance_info.hpp"
#include "../core/pipeline.h"
#include "../core/pipeline_info.h"
#include "../math/mat.hpp"
#include "../math/vec.hpp"
#include "geometry_types.hpp"
#include "vulkan/vulkan_core.h"

#include <cstdint>

namespace Vroum3d::Pbr
{

/** @brief InstanceInfo specialization enabling PBR indirect/scalar/demote features and sampled depth. */
template<typename BaseInstanceInfo = Core::DisplayInstanceInfo<>>
struct InstanceInfo : BaseInstanceInfo
{
  using base_ii_t = BaseInstanceInfo;
  using base_ii_t::base_ii_t;

  using base_ii_t::m_Features2, base_ii_t::m_Vulkan12Features, base_ii_t::m_Vulkan13Features, base_ii_t::add_device_pnext;

  InstanceInfo() {}

  /** @brief Request VK_IMAGE_USAGE_SAMPLED_BIT on depth attachments for Hi-Z reduction. */
  VkImageUsageFlags depth_image_additional_usage() const { return VK_IMAGE_USAGE_SAMPLED_BIT; }

  /** @brief Score a physical device, rejecting GPUs missing required PBR/indirect features. */
  int64_t rate_physical_device(VkPhysicalDevice pdev)
  {
    auto score = base_ii_t::rate_physical_device(pdev);

    if(m_Features2.features.multiDrawIndirect != VK_TRUE)
      return -1;
    if(m_Features2.features.drawIndirectFirstInstance != VK_TRUE)
      return -1;
    if(m_Vulkan12Features.scalarBlockLayout != VK_TRUE)
      return -1;
    if(m_Vulkan12Features.drawIndirectCount != VK_TRUE)
      return -1;
    if(m_Vulkan13Features.shaderDemoteToHelperInvocation != VK_TRUE)
      return -1;

    return score;
  }

  /** @brief Populate VkDevice pNext feature structs for PBR rendering. */
  void build_device_pnext()
  {
    base_ii_t::build_device_pnext();
    m_Vulkan12Features.scalarBlockLayout = VK_TRUE;
    m_Vulkan12Features.drawIndirectCount = VK_TRUE;
    m_Vulkan13Features.shaderDemoteToHelperInvocation = VK_TRUE;

    m_Features2 = {};
    m_Features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    m_Features2.features.multiDrawIndirect = VK_TRUE;
    m_Features2.features.drawIndirectFirstInstance = VK_TRUE;
    add_device_pnext(&m_Features2);
  }
};

struct GltfPipelineInfo;

/** @brief Opaque/alpha-mask PBR graphics pipeline and shared GPU struct layouts. */
class GltfPipeline : public Vroum3d::Core::Pipeline {
public:
  using vec3 = Vroum3d::Math::vec3;
  using vec4 = Vroum3d::Math::vec4;
  using vec2 = Vroum3d::Math::vec2;
  using mat3 = Vroum3d::Math::mat3;
  using mat4 = Vroum3d::Math::mat4;

  struct Uniform
  {
    mat4 transform;
    vec3 cam_pos;
    uint32_t debug_mode = 0;

    uint _[12];
  };

  static_assert(sizeof(Uniform) == 128);

  struct VisibleDraw
  {
    uint32_t instance_id;
    uint32_t cluster_id;
    uint32_t lod_level;
  };

  static_assert(sizeof(VisibleDraw) == 12);

  struct MaterialData
  {
    vec4 color;
    int32_t normal_tex, color_tex, mr_tex;
    int32_t normal_samp, color_samp, mr_samp;
    float metallic, roughness;
    uint32_t alpha_mode;
    float alpha_cutoff;
  };

  static_assert(sizeof(MaterialData) == 56);

  struct Light
  {
    mat4 transform;
    vec3 position_direction;
    uint is_point;
    vec3 power;
    float texel_size; // Extent in world space of shadow map texel along axis where it is the largest
    float znear = 0.1f, zfar = 100.0f;

    Light(const vec3 &pos_dir, bool _is_point, const vec3 &_power) : position_direction(pos_dir), is_point(_is_point ? 1 : 0), power(_power) {}
  };

  static_assert(sizeof(Light) == 104);

  struct InstanceData
  {
    mat4 transform = mat4::identity();
    mat3 normal_transform = mat3::identity();
    uint material_index = 0;
    uint32_t deformed_vertex_offset = 0xFFFFFFFFu;
    uint32_t rest_vertex_offset = 0;
  };

  static_assert(sizeof(InstanceData) == 112);

  struct LightStorage
  {
    uint n_lights;
    vec3 ambient;
    Light lights[];
  };

  using Vertex = PackedVertex;

  static constexpr vec4 c_background_color{0.0f, 0.0f, 0.0f, 1.0f};

  static constexpr uint32_t c_position_size = sizeof(vec3);
  static constexpr uint32_t c_uv_size = sizeof(vec2);
  static constexpr uint32_t c_normal_size = 4;
  static constexpr uint32_t c_tangent_size = 4;
  static constexpr uint32_t c_vertex_size = c_position_size + c_uv_size + c_normal_size + c_tangent_size;

  static constexpr VkIndexType c_index_type = VK_INDEX_TYPE_UINT32;
  using index_t = std::uint32_t;
  static constexpr uint32_t c_index_size = 4;

  using PipelineResource = Vroum3d::Core::PipelineResource;

  template<bool Blend = false>
  struct PipelineInfoT : Vroum3d::Core::RenderPipelineInformation
  {
    PipelineInfoT(PipelineResource &pr) :
      RenderPipelineInformation(pr, "pbr.vert.spv", "pbr.frag.spv", {{c_vertex_size}},
                                {{0, 0}, {0, c_position_size}, {0, c_position_size + c_uv_size}, {0, c_position_size + c_uv_size + c_normal_size}})
    {
      m_attributes[2].format = VK_FORMAT_A2B10G10R10_SNORM_PACK32;
      m_attributes[3].format = VK_FORMAT_A2B10G10R10_SNORM_PACK32;
    }

    VkCompareOp depth_compare_op() const { return VK_COMPARE_OP_GREATER_OR_EQUAL; }

    VkBool32 depth_write_enable() const { return Blend ? VK_FALSE : VK_TRUE; }

    std::array<VkPipelineColorBlendAttachmentState, 1> blend_attachment_states() const
    {
      if constexpr(Blend)
      {
        return {{{VK_TRUE, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                  VK_BLEND_OP_ADD, VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT}}};
      }
      else
      {
        VkPipelineColorBlendAttachmentState bas{};
        bas.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        return {bas};
      }
    }
  };

  using PipelineInfo = PipelineInfoT<false>;

  GltfPipeline(PipelineResource &pr) : Pipeline(pr, PipelineInfo(pr)) {}
};

/** @brief Alpha-blended PBR graphics pipeline (depth writes disabled). */
class GltfBlendPipeline : public Vroum3d::Core::Pipeline {
public:
  GltfBlendPipeline(Vroum3d::Core::PipelineResource &pr) : Pipeline(pr, GltfPipeline::PipelineInfoT<true>(pr)) {}
};

template<bool Alpha = false>
struct ShadowPipelineInfo : Vroum3d::Core::GraphicsPipelineInformation
{
  ShadowPipelineInfo(Vroum3d::Core::PipelineResource &pr) : Vroum3d::Core::GraphicsPipelineInformation(pr, "shadow.vert.spv", {{GltfPipeline::c_vertex_size}}, {{0, 0}})
  {}

  auto rendering_info() const
  {
    return VkPipelineRenderingCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, nullptr, 0, 0, nullptr, VK_FORMAT_D32_SFLOAT, VK_FORMAT_UNDEFINED};
  }

  VkCompareOp depth_compare_op() const { return VK_COMPARE_OP_LESS_OR_EQUAL; }
};

template<>
struct ShadowPipelineInfo<true> : Vroum3d::Core::RenderPipelineInformation
{
  ShadowPipelineInfo(Vroum3d::Core::PipelineResource &pr) :
    Vroum3d::Core::RenderPipelineInformation(pr, "shadow_uv.vert.spv", "shadow.frag.spv", {{GltfPipeline::c_vertex_size}}, {{0, 0}, {0, GltfPipeline::c_position_size}})
  {}

  auto rendering_info() const
  {
    return VkPipelineRenderingCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, nullptr, 0, 0, nullptr, VK_FORMAT_D32_SFLOAT, VK_FORMAT_UNDEFINED};
  }

  VkCompareOp depth_compare_op() const { return VK_COMPARE_OP_LESS_OR_EQUAL; }

  std::array<VkPipelineColorBlendAttachmentState, 1> blend_attachment_states() const { return {}; }
};

/** @brief Depth-only shadow map rendering pipeline (optionally alpha-tested when @p Alpha is true). */
template<bool Alpha = false>
class ShadowPipeline : public Vroum3d::Core::Pipeline {
public:
  using Light = GltfPipeline::Light;

  ShadowPipeline(Vroum3d::Core::PipelineResource &pr) : Vroum3d::Core::Pipeline(pr, ShadowPipelineInfo<Alpha>(pr)) {}
};

} // namespace Vroum3d::Pbr

#endif
