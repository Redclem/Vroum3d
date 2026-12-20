#ifndef VROUM3D_PBR_SHADOW_MAPS_HPP_INCLUDED
#define VROUM3D_PBR_SHADOW_MAPS_HPP_INCLUDED

#include "../compute/pipeline.h"
#include "../core/objects.h"
#include "../core/update_descriptor_set.hpp"
#include "../math/vec.hpp"
#include "gltf.h"
#include "gltf_pipeline.hpp"
#include "model_asset.h"
#include "scene.h"

#include <array>
#include <cmath>
#include <vector>

namespace Vroum3d::Pbr
{

/**
 * @brief Manages shadow map images, samplers, light matrices, and shadow pass recording.
 *
 * Supports directional/orthographic shadow maps, omnidirectional point-light cubemaps,
 * static/dynamic shadow passes, and volumetric shadow baking.
 */
class ShadowMapManager {
public:
  using Light = GltfPipeline::Light;
  using vec3 = Math::vec3;
  using vec4 = Math::vec4;
  using uvec3 = Math::uvec3;
  using mat4 = Math::mat4;

  using AABB = Math::AABB;

  static constexpr uint32_t c_field_shadowmap_side = 1024;
  static constexpr uint32_t c_cubemap_shadowmap_side = 256;
  static constexpr VkFormat c_shadowmap_format = VK_FORMAT_D32_SFLOAT;
  static constexpr VkFormat c_vol_shadowmap_format = VK_FORMAT_R16G16_SFLOAT;

  std::vector<Light> lights;
  std::vector<Core::ImageAndView> shadowmaps;
  std::vector<std::array<VkImageView, 6>> cubemap_face_views;
  VkHandle<VkSampler> compare_sampler; // Hardware PCF comparison sampler (renderer)

  // TODO : remove vol_sampler
  VkHandle<VkSampler> vol_sampler; // Nearest non-comparison sampler for (d_first, d_opaque) volumetric shadow maps

  /**
   * @brief Create a default set of sample lights for testing or fallback scenes.
   * @return Vector of default Light definitions.
   */
  static std::vector<Light> default_lights()
  {
    std::vector<Light> res;
    res.push_back(Light({0.0f, 3.0f, 0.0f}, 1, vec3(30)));
    res.push_back(Light({-5.0f, 3.0f, 0.0f}, 1, vec3(30)));
    res.push_back(Light({5.0f, 3.0f, 0.0f}, 1, vec3(30)));
    res.push_back(Light({0.0f, -1.0f, 0.0f}, 0, vec3(10)));
    return res;
  }

  /**
   * @brief Create the hardware PCF comparison sampler and volumetric nearest sampler.
   * @param dev Vulkan logical device.
   */
  void create_samplers(VkDevice dev)
  {
    using namespace Vroum3d;
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                           nullptr,
                           0,
                           VK_FILTER_LINEAR,
                           VK_FILTER_LINEAR,
                           VK_SAMPLER_MIPMAP_MODE_LINEAR,
                           VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                           VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                           VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                           0.0f,
                           VK_FALSE,
                           0.0f,
                           VK_TRUE,
                           VK_COMPARE_OP_LESS_OR_EQUAL,
                           0.0f,
                           0.0f,
                           VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,
                           VK_FALSE};

    vk_check(vkCreateSampler(dev, &si, nullptr, &compare_sampler));

    si.magFilter = VK_FILTER_NEAREST;
    si.minFilter = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.compareEnable = VK_FALSE;
    si.compareOp = VK_COMPARE_OP_NEVER;
    vk_check(vkCreateSampler(dev, &si, nullptr, &vol_sampler));
  }

  /**
   * @brief Populate the GPU LightStorage buffer and compute light-space view-projection matrices.
   * @param lights_ptr Mapped destination LightStorage struct.
   * @param scene_aabb World-space AABB of the scene (used to fit directional shadow frustums).
   * @param ambient    Global ambient radiance.
   */
  void setup_lights(GltfPipeline::LightStorage* lights_ptr, const AABB &scene_aabb, const vec3 &ambient = vec3(0))
  {
    using namespace Math;

    lights_ptr->ambient = ambient;
    lights_ptr->n_lights = uint32_t(lights.size());

    auto* out_light = &lights_ptr->lights[0];
    for(auto &light: lights)
    {
      auto &cur_light = (*out_light++);
      cur_light = light;

      if(light.is_point)
      {
        cur_light.transform = mat4::identity();
        cur_light.texel_size = 2.0f / c_cubemap_shadowmap_side;
      }
      else
      {
        auto &dir = light.position_direction;
        dir /= dir.norm();
        cur_light.position_direction = dir;

        vec3 tan = (std::abs(dir.x) > 0.9f) ? vec3(0, 1, 0) : vec3(1, 0, 0);
        tan -= dir.dot(tan) * dir;
        tan /= tan.norm();

        vec3 cotan = cross(dir, tan);

        cur_light.transform = mat4(ortho_transform(tan, cotan));

        AABB light_aabb;
        for(const auto &corner: scene_aabb.corners()) { light_aabb.merge_in(vec3(cur_light.transform * vec4(corner.x, corner.y, corner.z, 1.0f))); }

        const float px_size = 1.0f / c_field_shadowmap_side;
        const float border_factor = 1.0f - 2.0f * px_size;

        cur_light.transform = translate(-light_aabb.min) * cur_light.transform;
        cur_light.transform = translate(vec3(px_size, px_size, 0.0f)) * mat4(scale(vec3(border_factor, border_factor, 1.0f) * (1.0f / (light_aabb.max - light_aabb.min))))
                              * cur_light.transform;

        cur_light.texel_size = (light_aabb.max - light_aabb.min).max_coord() / c_field_shadowmap_side;
      }
    }
  }

  /**
   * @brief Bake static shadow maps for all configured lights using a legacy GltfLoader scene.
   * @param inst          Core Vulkan instance.
   * @param pr            Pipeline resource cache.
   * @param cmd_pool      Command pool for one-shot recording.
   * @param gltf_loader   Loaded glTF asset providing geometry and materials.
   * @param lights_buffer GPU buffer containing LightStorage data.
   */
  void bake(Core::Instance &inst, Core::PipelineResource &pr, Core::CommandPool &cmd_pool, GltfLoader &gltf_loader, Core::Buffer &lights_buffer)
  {
    using namespace Vroum3d;
    using namespace Core;

    ShadowPipeline<false> shadow_pipe(pr);
    ShadowPipeline<true> shadow_pipe_alpha(pr);

    DescriptorPool tmp_pool(inst, 8, {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1 << 16}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16}, {VK_DESCRIPTOR_TYPE_SAMPLER, 1 << 16}});

    shadowmaps.clear();
    shadowmaps.reserve(lights.size());

    CommandBuffer cmd_buf(inst, cmd_pool);
    cmd_buf.begin_primary();

    std::array<VkDescriptorSet, 4> shadow_ds_alpha;
    std::array<VkDescriptorSet, 2> shadow_ds;
    tmp_pool.allocate_descriptor_sets(shadow_pipe_alpha.descriptor_set_layouts(), shadow_ds_alpha);
    tmp_pool.allocate_descriptor_sets(shadow_pipe.descriptor_set_layouts(), shadow_ds);

    struct ShadowDraw
    {
      const GltfLoader::Primitive* prim;
      uint32_t first_index;
    };

    std::vector<ShadowDraw> prim_no_alpha, prim_alpha;
    uint32_t total_shadow_indices = 0;

    for(const auto &msh: gltf_loader.meshes())
      for(const auto &prim: msh.primitives)
      {
        if(gltf_loader.material(prim.material_index).alpha_mode != GltfLoader::Material::AlphaMode::OPAQUE)
          prim_alpha.push_back({&prim, total_shadow_indices});
        else
          prim_no_alpha.push_back({&prim, total_shadow_indices});

        total_shadow_indices += prim.n_index;
      }

    Buffer shadow_idx_staging(inst);
    Buffer shadow_idx_buf(inst);

    if(total_shadow_indices > 0)
    {
      const VkDeviceSize shadow_idx_bytes = VkDeviceSize(total_shadow_indices) * GltfLoader::c_index_size;

      shadow_idx_staging.create_buffer(shadow_idx_bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
      shadow_idx_buf.create_buffer(shadow_idx_bytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

      auto* shadow_dst = reinterpret_cast<GltfLoader::index_t*>(shadow_idx_staging.map());

      ShadowIndexStats shadow_stats{};
      ShadowIndexStats* stats_ptr = nullptr;
      if constexpr(c_enable_geometry_opt_stats)
      {
        stats_ptr = &shadow_stats;
      }

      for(const auto &sd: prim_no_alpha) { sd.prim->geometry.export_shadow_indices(shadow_dst + sd.first_index, false, 0, stats_ptr); }
      for(const auto &sd: prim_alpha) { sd.prim->geometry.export_shadow_indices(shadow_dst + sd.first_index, true, 0, stats_ptr); }

      shadow_idx_staging.flush_unmap();

      if constexpr(c_enable_geometry_opt_stats)
      {
        if(gltf_loader.process_config().log_optimization_stats)
        {
          GeometryProcessor::print_shadow_index_stats(shadow_stats, "Shadow maps", prim_no_alpha.size() + prim_alpha.size());
        }
      }

      VkBufferCopy shadow_copy{0, 0, shadow_idx_bytes};
      cmd_buf.cmd(vkCmdCopyBuffer, shadow_idx_staging, shadow_idx_buf, 1, &shadow_copy);

      VkBufferMemoryBarrier2 shadow_idx_bmb{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
                                            nullptr,
                                            VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                            VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                            VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT,
                                            VK_ACCESS_2_INDEX_READ_BIT,
                                            VK_QUEUE_FAMILY_IGNORED,
                                            VK_QUEUE_FAMILY_IGNORED,
                                            shadow_idx_buf,
                                            0,
                                            shadow_idx_bytes};
      VkDependencyInfo shadow_copy_di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 1, &shadow_idx_bmb, 0, nullptr};
      cmd_buf.cmd(vkCmdPipelineBarrier2, &shadow_copy_di);
    }

    auto draw_shadow = [&](const ShadowDraw &sd) { vkCmdDrawIndexed(cmd_buf, sd.prim->n_index, 1, sd.first_index, sd.prim->first_vertex, sd.prim->prim_index); };

    std::vector<VkImageView> tmp_views;

    {
      using namespace UpdateDescriptorSet;
      update_descriptor_sets(inst.device(), WriteBuffers<>({shadow_ds_alpha[0], 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{lights_buffer, 0, VK_WHOLE_SIZE}}));
      gltf_loader.write_samplers_set(shadow_ds_alpha[1], 0);
      gltf_loader.write_texture_set(shadow_ds_alpha[2], 0);
      gltf_loader.write_storage_set(shadow_ds_alpha[3]);

      update_descriptor_sets(inst.device(), WriteBuffers<>({shadow_ds[0], 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{lights_buffer, 0, VK_WHOLE_SIZE}}));
      gltf_loader.write_storage_set(shadow_ds[1]);
    }

    std::array<VkImageMemoryBarrier2, 2> imbs{{{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                nullptr,
                                                VK_PIPELINE_STAGE_2_NONE,
                                                0,
                                                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                                                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
                                                VK_IMAGE_LAYOUT_UNDEFINED,
                                                VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                                VK_QUEUE_FAMILY_IGNORED,
                                                VK_QUEUE_FAMILY_IGNORED,
                                                VK_NULL_HANDLE,
                                                {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}},
                                               {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                nullptr,
                                                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                                                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
                                                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                                VK_ACCESS_2_SHADER_READ_BIT,
                                                VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                                VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                                                VK_QUEUE_FAMILY_IGNORED,
                                                VK_QUEUE_FAMILY_IGNORED,
                                                VK_NULL_HANDLE,
                                                {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}}}};

    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, 1, &imbs[0]};

    struct ShadowPC
    {
      uint32_t light, face;
    } pc;

    uint32_t i_light(0);
    for(const auto &light: lights)
    {
      auto &smap = shadowmaps.emplace_back(inst);

      if(light.is_point)
      {
        smap.create_image(VK_IMAGE_TYPE_2D, c_shadowmap_format, {c_cubemap_shadowmap_side, c_cubemap_shadowmap_side, 1},
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                          1, 6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
        smap.create_view(VK_IMAGE_VIEW_TYPE_CUBE, c_shadowmap_format, vkutil::components_id, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 6});

        std::array<VkImageMemoryBarrier2, 2> imbs_clear{{{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                          nullptr,
                                                          VK_PIPELINE_STAGE_2_NONE,
                                                          0,
                                                          VK_PIPELINE_STAGE_2_CLEAR_BIT,
                                                          VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                                          VK_IMAGE_LAYOUT_UNDEFINED,
                                                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                                          VK_QUEUE_FAMILY_IGNORED,
                                                          VK_QUEUE_FAMILY_IGNORED,
                                                          smap,
                                                          {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 6}},
                                                         {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                          nullptr,
                                                          VK_PIPELINE_STAGE_2_CLEAR_BIT,
                                                          VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                                          VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                                                          VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                                          VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                                          VK_QUEUE_FAMILY_IGNORED,
                                                          VK_QUEUE_FAMILY_IGNORED,
                                                          smap,
                                                          {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 6}}}};

        di.pImageMemoryBarriers = &imbs_clear[0];
        cmd_buf.cmd(vkCmdPipelineBarrier2, &di);

        VkImageSubresourceRange range{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 6};
        VkClearDepthStencilValue clear_val;
        clear_val.depth = 1.0f;
        cmd_buf.cmd(vkCmdClearDepthStencilImage, smap, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear_val, 1, &range);

        di.pImageMemoryBarriers = &imbs_clear[1];
        cmd_buf.cmd(vkCmdPipelineBarrier2, &di);

        imbs[1].image = smap;
        imbs[1].subresourceRange.layerCount = 6;

        for(uint32_t face(0); face != 6; ++face)
        {
          VkImageView view;
          VkImageViewCreateInfo ivci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,  nullptr, 0, smap, VK_IMAGE_VIEW_TYPE_2D_ARRAY, c_shadowmap_format, vkutil::components_id,
                                     {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, face, 1}};
          vk_check(vkCreateImageView(inst.device(), &ivci, nullptr, &view));
          tmp_views.push_back(view);

          VkRenderingAttachmentInfo depth;
          depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
          depth.imageView = view;
          depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
          depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
          depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
          depth.clearValue.depthStencil = {1.0f, 0};

          VkRenderingInfo ri;
          ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
          ri.renderArea = {{0, 0}, {c_cubemap_shadowmap_side, c_cubemap_shadowmap_side}};
          ri.layerCount = 1;
          ri.pDepthAttachment = &depth;

          vkCmdBeginRendering(cmd_buf, &ri);
          vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe.pipeline());

          VkViewport vp{0, 0, float(c_cubemap_shadowmap_side), float(c_cubemap_shadowmap_side), 0.0f, 1.0f};
          VkRect2D scis{{0, 0}, {c_cubemap_shadowmap_side, c_cubemap_shadowmap_side}};
          vkCmdSetViewport(cmd_buf, 0, 1, &vp);
          vkCmdSetScissor(cmd_buf, 0, 1, &scis);

          pc = {i_light, face};
          cmd_buf.cmd(vkCmdPushConstants, shadow_pipe.layout(), VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
          vkCmdBindDescriptorSets(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe.layout(), 0, uint32_t(shadow_ds.size()), shadow_ds.data(), 0, nullptr);

          if(total_shadow_indices > 0)
          {
            vkCmdBindVertexBuffers(cmd_buf, 0, 1, &gltf_loader.buffer(), &gltf_loader.vertex_offset());
            vkCmdBindIndexBuffer(cmd_buf, shadow_idx_buf, 0, GltfLoader::Primitive::c_index_type);

            for(const auto &sd: prim_no_alpha) draw_shadow(sd);

            cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe_alpha.pipeline());
            vkCmdBindDescriptorSets(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe_alpha.layout(), 0, uint32_t(shadow_ds_alpha.size()), shadow_ds_alpha.data(), 0,
                                    nullptr);
            for(const auto &sd: prim_alpha) draw_shadow(sd);
          }

          vkCmdEndRendering(cmd_buf);
        }

        di.pImageMemoryBarriers = &imbs[1];
        cmd_buf.cmd(vkCmdPipelineBarrier2, &di);
      }
      else
      {
        smap.create_image_and_view(VK_IMAGE_TYPE_2D, c_shadowmap_format, {c_field_shadowmap_side, c_field_shadowmap_side, 1},
                                   VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 1, 1, 0, vkutil::components_id, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1});

        VkRenderingAttachmentInfo depth;
        depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depth.imageView = smap.view();
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = {1.0f, 0};

        VkRenderingInfo ri;
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {c_field_shadowmap_side, c_field_shadowmap_side}};
        ri.layerCount = 1;
        ri.pDepthAttachment = &depth;

        imbs[0].image = smap.image();
        imbs[1].image = smap.image();
        imbs[0].subresourceRange.layerCount = 1;
        imbs[1].subresourceRange.layerCount = 1;
        di.pImageMemoryBarriers = &imbs[0];
        cmd_buf.cmd(vkCmdPipelineBarrier2, &di);

        vkCmdBeginRendering(cmd_buf, &ri);
        vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe.pipeline());

        VkViewport vp{0, 0, float(c_field_shadowmap_side), float(c_field_shadowmap_side), 0.0f, 1.0f};
        VkRect2D scis{{0, 0}, {c_field_shadowmap_side, c_field_shadowmap_side}};
        vkCmdSetViewport(cmd_buf, 0, 1, &vp);
        vkCmdSetScissor(cmd_buf, 0, 1, &scis);

        pc = {i_light, 0};
        cmd_buf.cmd(vkCmdPushConstants, shadow_pipe.layout(), VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
        vkCmdBindDescriptorSets(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe.layout(), 0, uint32_t(shadow_ds.size()), shadow_ds.data(), 0, nullptr);

        if(total_shadow_indices > 0)
        {
          vkCmdBindVertexBuffers(cmd_buf, 0, 1, &gltf_loader.buffer(), &gltf_loader.vertex_offset());
          vkCmdBindIndexBuffer(cmd_buf, shadow_idx_buf, 0, GltfLoader::Primitive::c_index_type);

          for(const auto &sd: prim_no_alpha) draw_shadow(sd);

          cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe_alpha.pipeline());
          vkCmdBindDescriptorSets(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe_alpha.layout(), 0, uint32_t(shadow_ds_alpha.size()), shadow_ds_alpha.data(), 0,
                                  nullptr);
          for(const auto &sd: prim_alpha) draw_shadow(sd);
        }

        vkCmdEndRendering(cmd_buf);
        di.pImageMemoryBarriers = &imbs[1];
        cmd_buf.cmd(vkCmdPipelineBarrier2, &di);
      }

      ++i_light;
    }

    cmd_buf.end();
    inst.quick_submit(cmd_buf, inst.graphics_queue());

    for(auto view: tmp_views) vkDestroyImageView(inst.device(), view, nullptr);
  }

  /**
   * @brief Bake volumetric shadow maps via compute raymarching for all configured lights.
   * @param inst            Core Vulkan instance.
   * @param pr              Pipeline resource cache.
   * @param cmd_pool        Command pool for one-shot recording.
   * @param lights_buffer   GPU buffer containing LightStorage data.
   * @param props1_view     First volumetric property 3D image view.
   * @param props2_view     Second volumetric property 3D image view.
   * @param props3_view     Third volumetric property 3D image view.
   * @param vol_tex_sampler Sampler for volumetric property textures.
   * @param vol_aabb        World-space bounding box of the volume.
   * @param vol_extent      3D voxel resolution of the volume.
   */
  void bake_volumetric(Core::Instance &inst, Core::PipelineResource &pr, Core::CommandPool &cmd_pool, Core::Buffer &lights_buffer, VkImageView props1_view,
                       VkImageView props2_view, VkImageView props3_view, VkSampler vol_tex_sampler, const AABB &vol_aabb, VkExtent3D vol_extent)
  {
    using namespace Vroum3d;
    using namespace Core;

    Compute::Pipeline bake_pipe(pr, Compute::PipelineInformation(pr, "bake_vol_shadow.comp.spv"));

    const uint32_t max_dispatches = uint32_t(lights.size()) * 6u + 1u;
    DescriptorPool tmp_pool(inst, max_dispatches,
                            {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, max_dispatches},
                             {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 3u * max_dispatches},
                             {VK_DESCRIPTOR_TYPE_SAMPLER, max_dispatches},
                             {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, max_dispatches}});

    shadowmaps.clear();
    shadowmaps.reserve(lights.size());

    CommandBuffer cmd_buf(inst, cmd_pool);
    cmd_buf.begin_primary();

    struct BakeVolShadowPC
    {
      vec3 vol_min;
      uint32_t u_light;
      vec3 vol_max;
      uint32_t u_face;
      uvec3 vol_extent;
      uint32_t smap_side;
    };

    std::vector<VkImageView> tmp_views;

    cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_COMPUTE, bake_pipe.pipeline());

    uint32_t i_light = 0;
    for(const auto &light: lights)
    {
      auto &smap = shadowmaps.emplace_back(inst);
      const uint32_t side = light.is_point ? c_cubemap_shadowmap_side : c_field_shadowmap_side;
      const uint32_t layers = light.is_point ? 6u : 1u;

      if(light.is_point)
      {
        smap.create_image(VK_IMAGE_TYPE_2D, c_vol_shadowmap_format, {side, side, 1}, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 1, 6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
        smap.create_view(VK_IMAGE_VIEW_TYPE_CUBE, c_vol_shadowmap_format, vkutil::components_id, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 6});
      }
      else
      {
        smap.create_image_and_view(VK_IMAGE_TYPE_2D, c_vol_shadowmap_format, {side, side, 1}, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 1, 1, 0, vkutil::components_id, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1});
      }

      VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
      VkImageMemoryBarrier2 to_gen{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                   nullptr,
                                   VK_PIPELINE_STAGE_2_NONE,
                                   0,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                   VK_IMAGE_LAYOUT_UNDEFINED,
                                   VK_IMAGE_LAYOUT_GENERAL,
                                   VK_QUEUE_FAMILY_IGNORED,
                                   VK_QUEUE_FAMILY_IGNORED,
                                   smap,
                                   range};
      VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, 1, &to_gen};
      cmd_buf.cmd(vkCmdPipelineBarrier2, &di);

      for(uint32_t face = 0; face < layers; ++face)
      {
        VkImageView out_view = smap.view();
        if(light.is_point)
        {
          VkImageViewCreateInfo ivci{
            VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,  nullptr, 0, smap.image(), VK_IMAGE_VIEW_TYPE_2D, c_vol_shadowmap_format, vkutil::components_id,
            {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, face, 1}};
          vk_check(vkCreateImageView(inst.device(), &ivci, nullptr, &out_view));
          tmp_views.push_back(out_view);
        }

        VkDescriptorSet ds = tmp_pool.allocate_descriptor_set(bake_pipe.descriptor_set_layout(0));
        {
          using namespace UpdateDescriptorSet;
          update_descriptor_sets(inst.device(), WriteBuffers<>({ds, 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{lights_buffer, 0, VK_WHOLE_SIZE}}),
                                 WriteImages<>({ds, 1, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, {{props3_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}}),
                                 WriteImages<>({ds, 2, 0}, VK_DESCRIPTOR_TYPE_SAMPLER, {{vol_tex_sampler}}),
                                 WriteImages<>({ds, 3, 0}, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, {{out_view, VK_IMAGE_LAYOUT_GENERAL}}),
                                 WriteImages<>({ds, 4, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, {{props1_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}}),
                                 WriteImages<>({ds, 5, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, {{props2_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}}));
        }

        BakeVolShadowPC pc{vol_aabb.min, i_light, vol_aabb.max, face, uvec3(vol_extent.width, vol_extent.height, vol_extent.depth), side};
        cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_COMPUTE, bake_pipe.layout(), 0, 1, &ds, 0, nullptr);
        cmd_buf.cmd(vkCmdPushConstants, bake_pipe.layout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        cmd_buf.cmd(vkCmdDispatch, (side + 7u) / 8u, (side + 7u) / 8u, 1);
      }

      VkImageMemoryBarrier2 to_read{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                    nullptr,
                                    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                    VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                    VK_IMAGE_LAYOUT_GENERAL,
                                    VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                                    VK_QUEUE_FAMILY_IGNORED,
                                    VK_QUEUE_FAMILY_IGNORED,
                                    smap,
                                    range};
      di.pImageMemoryBarriers = &to_read;
      cmd_buf.cmd(vkCmdPipelineBarrier2, &di);

      ++i_light;
    }

    cmd_buf.end();
    inst.quick_submit(cmd_buf, inst.graphics_queue());

    for(auto view: tmp_views) vkDestroyImageView(inst.device(), view, nullptr);
  }

  std::vector<Core::UpdateDescriptorSet::DescriptorImageInfo> image_infos() const
  {
    std::vector<Core::UpdateDescriptorSet::DescriptorImageInfo> dim;
    dim.reserve(shadowmaps.size());
    for(const auto &elem: shadowmaps) { dim.emplace_back(elem.view(), VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL); }
    return dim;
  }

  /**
   * @brief Destroy all shadow map images, cubemap face views, and samplers.
   * @param dev Vulkan logical device.
   */
  void destroy(VkDevice dev)
  {
    for(auto &faces: cubemap_face_views)
      for(auto v: faces)
        if(v != VK_NULL_HANDLE)
          vkDestroyImageView(dev, v, nullptr);
    cubemap_face_views.clear();
    compare_sampler.destroy_with([&](auto s) { vkDestroySampler(dev, s, nullptr); });
    vol_sampler.destroy_with([&](auto s) { vkDestroySampler(dev, s, nullptr); });
    shadowmaps.clear();
  }

  /**
   * @brief Allocate shadow map images/views and per-face cubemap views for all configured lights.
   * @param inst Core Vulkan instance used to allocate images.
   */
  void prepare_shadowmaps(Core::Instance &inst)
  {
    for(auto &faces: cubemap_face_views)
      for(auto v: faces)
        if(v != VK_NULL_HANDLE)
          vkDestroyImageView(inst.device(), v, nullptr);
    cubemap_face_views.clear();
    shadowmaps.clear();
    shadowmaps.reserve(lights.size());
    cubemap_face_views.resize(lights.size(), {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE});

    for(std::size_t i = 0; i < lights.size(); ++i)
    {
      auto &smap = shadowmaps.emplace_back(inst);
      if(lights[i].is_point)
      {
        smap.create_image(VK_IMAGE_TYPE_2D, c_shadowmap_format, {c_cubemap_shadowmap_side, c_cubemap_shadowmap_side, 1},
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 1, 6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
        smap.create_view(VK_IMAGE_VIEW_TYPE_CUBE, c_shadowmap_format, vkutil::components_id, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 6});

        for(uint32_t face = 0; face < 6; ++face)
        {
          VkImageViewCreateInfo ivci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                     nullptr,
                                     0,
                                     smap.image(),
                                     VK_IMAGE_VIEW_TYPE_2D_ARRAY,
                                     c_shadowmap_format,
                                     vkutil::components_id,
                                     {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, face, 1}};
          vk_check(vkCreateImageView(inst.device(), &ivci, nullptr, &cubemap_face_views[i][face]));
        }
      }
      else
      {
        smap.create_image_and_view(VK_IMAGE_TYPE_2D, c_shadowmap_format, {c_field_shadowmap_side, c_field_shadowmap_side, 1},
                                   VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 1, 1, 0, vkutil::components_id, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1});
      }
    }
  }

  /**
   * @brief Per-ModelAsset descriptor sets bound during opaque and alpha-tested shadow passes.
   */
  struct AssetShadowBinding
  {
    const ModelAsset* asset = nullptr;
    std::array<VkDescriptorSet, 2> shadow_ds{};
    std::array<VkDescriptorSet, 4> shadow_ds_alpha{};
  };

  /**
   * @brief Record shadow map rendering passes for one or more ModelAssets in a PbrScene into any CommandBuffer.
   *
   * Usable once at initialization for static shadows, or every frame for dynamic shadows.
   *
   * @param cmd_buf           Target command buffer.
   * @param shadow_pipe       Opaque shadow pipeline.
   * @param shadow_pipe_alpha Alpha-tested shadow pipeline.
   * @param asset_bindings    Per-asset shadow descriptor set bindings.
   * @param scene             PbrScene containing visible mesh instances.
   */
  void record_shadow_passes(Core::CommandBufferRef<> cmd_buf, ShadowPipeline<false> &shadow_pipe, ShadowPipeline<true> &shadow_pipe_alpha,
                            const std::vector<AssetShadowBinding> &asset_bindings, const PbrScene &scene)
  {
    struct ShadowDraw
    {
      uint32_t index_count;
      uint32_t first_index;
      int32_t vertex_offset;
      uint32_t instance_id;
    };

    struct PerAssetDraws
    {
      const AssetShadowBinding* binding = nullptr;
      std::vector<ShadowDraw> prim_no_alpha;
      std::vector<ShadowDraw> prim_alpha;
    };

    std::vector<PerAssetDraws> per_asset(asset_bindings.size());
    for(std::size_t i = 0; i < asset_bindings.size(); ++i)
      per_asset[i].binding = &asset_bindings[i];

    auto find_asset_idx = [&](const ModelAsset* a) -> int32_t {
      for(std::size_t i = 0; i < asset_bindings.size(); ++i)
        if(asset_bindings[i].asset == a)
          return int32_t(i);
      return -1;
    };

    uint32_t inst_cursor = 0;
    for(const auto &inst_obj: scene.mesh_instances())
    {
      if(!inst_obj.visible || !inst_obj.asset)
        continue;
      const auto &prims = inst_obj.asset->meshes()[inst_obj.mesh_index].primitives;
      int32_t a_idx = find_asset_idx(inst_obj.asset);
      for(const auto &prim: prims)
      {
        if(a_idx >= 0)
        {
          ShadowDraw sd{prim.n_index, uint32_t(prim.first_index), int32_t(prim.first_vertex), inst_cursor};
          if(prim.alpha_mode != 0u)
            per_asset[a_idx].prim_alpha.push_back(sd);
          else
            per_asset[a_idx].prim_no_alpha.push_back(sd);
        }
        ++inst_cursor;
      }
    }

    struct ShadowPC
    {
      uint32_t light, face;
    } pc;

    auto emit_shadow_draws = [&](uint32_t i_light, uint32_t face) {
      pc = {i_light, face};
      for(const auto &pa: per_asset)
      {
        if(pa.prim_no_alpha.empty() && pa.prim_alpha.empty())
          continue;

        const ModelAsset &asset = *pa.binding->asset;
        VkBuffer buf = asset.buffer();
        VkDeviceSize vofs = asset.vertex_offset();
        cmd_buf.cmd(vkCmdBindVertexBuffers, 0, 1, &buf, &vofs);
        cmd_buf.cmd(vkCmdBindIndexBuffer, buf, asset.index_offset(), GltfPipeline::c_index_type);

        if(!pa.prim_no_alpha.empty())
        {
          cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe.pipeline());
          cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe.layout(), 0,
                      uint32_t(pa.binding->shadow_ds.size()), pa.binding->shadow_ds.data(), 0, nullptr);
          cmd_buf.cmd(vkCmdPushConstants, shadow_pipe.layout(), VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
          for(const auto &sd: pa.prim_no_alpha)
            cmd_buf.cmd(vkCmdDrawIndexed, sd.index_count, 1u, sd.first_index, sd.vertex_offset, sd.instance_id);
        }

        if(!pa.prim_alpha.empty())
        {
          cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe_alpha.pipeline());
          cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipe_alpha.layout(), 0,
                      uint32_t(pa.binding->shadow_ds_alpha.size()), pa.binding->shadow_ds_alpha.data(), 0, nullptr);
          cmd_buf.cmd(vkCmdPushConstants, shadow_pipe_alpha.layout(), VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
          for(const auto &sd: pa.prim_alpha)
            cmd_buf.cmd(vkCmdDrawIndexed, sd.index_count, 1u, sd.first_index, sd.vertex_offset, sd.instance_id);
        }
      }
    };

    for(uint32_t i_light = 0; i_light < uint32_t(lights.size()); ++i_light)
    {
      auto &smap = shadowmaps[i_light];
      const uint32_t layers = lights[i_light].is_point ? 6u : 1u;
      const uint32_t side = lights[i_light].is_point ? c_cubemap_shadowmap_side : c_field_shadowmap_side;

      VkImageMemoryBarrier2 to_depth{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                      nullptr,
                                      VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                      VK_ACCESS_2_SHADER_READ_BIT,
                                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
                                      VK_IMAGE_LAYOUT_UNDEFINED,
                                      VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                      VK_QUEUE_FAMILY_IGNORED,
                                      VK_QUEUE_FAMILY_IGNORED,
                                      smap.image(),
                                      {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, layers}};
      VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, 1, &to_depth};
      cmd_buf.cmd(vkCmdPipelineBarrier2, &di);

      for(uint32_t face = 0; face < layers; ++face)
      {
        VkImageView view = lights[i_light].is_point ? cubemap_face_views[i_light][face] : smap.view();

        VkRenderingAttachmentInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depth.imageView = view;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = {1.0f, 0};

        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, {side, side}};
        ri.layerCount = 1;
        ri.pDepthAttachment = &depth;

        cmd_buf.cmd(vkCmdBeginRendering, &ri);

        VkViewport vp{0.0f, 0.0f, float(side), float(side), 0.0f, 1.0f};
        VkRect2D scis{{0, 0}, {side, side}};
        cmd_buf.cmd(vkCmdSetViewport, 0, 1, &vp);
        cmd_buf.cmd(vkCmdSetScissor, 0, 1, &scis);

        emit_shadow_draws(i_light, face);

        cmd_buf.cmd(vkCmdEndRendering);
      }

      VkImageMemoryBarrier2 to_read{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                    nullptr,
                                    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                    VK_ACCESS_2_SHADER_READ_BIT,
                                    VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                    VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                                    VK_QUEUE_FAMILY_IGNORED,
                                    VK_QUEUE_FAMILY_IGNORED,
                                    smap.image(),
                                    {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, layers}};
      di.pImageMemoryBarriers = &to_read;
      cmd_buf.cmd(vkCmdPipelineBarrier2, &di);
    }
  }
};

} // namespace Vroum3d::Pbr

#endif
