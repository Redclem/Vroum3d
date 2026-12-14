#include "pbr_renderer.h"

#include "../core/update_descriptor_set.hpp"
#include "../core/vkutil.h"
#include "shadow_maps.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace Vroum3d::Core;
using namespace Vroum3d::Math;
using namespace Vroum3d::Pbr;

namespace
{

vec4 normalize_plane(const vec4 &p)
{
  float len = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
  return len > 1e-8f ? p / len : p;
}

void extract_frustum_planes_reverse_z(const mat4 &m, vec4 planes[6])
{
  auto row = [&](int r) { return vec4(m.at(r, 0), m.at(r, 1), m.at(r, 2), m.at(r, 3)); };
  vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);

  planes[0] = normalize_plane(r3 + r0); // Left
  planes[1] = normalize_plane(r3 - r0); // Right
  planes[2] = normalize_plane(r3 + r1); // Bottom
  planes[3] = normalize_plane(r3 - r1); // Top
  planes[4] = normalize_plane(r3 - r2); // Near (Reverse-Z)
  planes[5] = normalize_plane(r2);      // Far (Reverse-Z)
}

} // namespace

PbrRenderer::PbrRenderer(DisplayInstance &instance, PipelineResource &pr) :
  m_instance(&instance), m_pipe_res(&pr), m_opaque_pipe(pr), m_blend_pipe(pr), m_cull_pipe(pr, Compute::PipelineInformation(pr, "cluster_cull.comp.spv")),
  m_light_buf(instance), m_dummy_candidate_count(instance), m_dummy_candidates(instance), m_dummy_hybrid_meta(instance), m_dummy_image(instance),
  m_frames{FrameData(instance), FrameData(instance)}
{
  m_lights = ShadowMapManager::default_lights();
}

void PbrRenderer::create_dummy_resources()
{
  m_dummy_image.create_image_and_view(VK_IMAGE_TYPE_2D, VK_FORMAT_R32_SFLOAT, {1, 1, 1}, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

  CommandBuffer cmd(*m_instance, m_instance->transfer_pool());
  cmd.begin_primary();
  VkImageMemoryBarrier2 imb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                            nullptr,
                            VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
                            0,
                            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                            VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                            0,
                            0,
                            m_dummy_image.image(),
                            {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, 1, &imb};
  cmd.cmd(vkCmdPipelineBarrier2, &di);
  cmd.end();
  m_instance->quick_submit(cmd.cmd_buf());

  VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                          nullptr,
                          0,
                          VK_FILTER_NEAREST,
                          VK_FILTER_NEAREST,
                          VK_SAMPLER_MIPMAP_MODE_NEAREST,
                          VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                          VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                          VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                          0.0f,
                          VK_FALSE,
                          0.0f,
                          VK_FALSE,
                          VK_COMPARE_OP_NEVER,
                          0.0f,
                          0.0f,
                          VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,
                          VK_FALSE};
  vk_check(vkCreateSampler(m_instance->device(), &sci, nullptr, &m_dummy_sampler));

  sci.compareEnable = VK_TRUE;
  sci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
  vk_check(vkCreateSampler(m_instance->device(), &sci, nullptr, &m_dummy_shadow_sampler));
}

void PbrRenderer::create_descriptor_pool(const ModelAsset &asset)
{
  const uint32_t n_frames = Instance::c_frames_in_flight;
  const uint32_t max_sets = n_frames * 3 + 2;

  const uint32_t n_images = std::max(1u, uint32_t(asset.images().size()));
  const uint32_t n_samplers = std::max(1u, uint32_t(asset.samplers().size()));

  std::vector<VkDescriptorPoolSize> pool_sizes{
    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, n_frames * 2},
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, n_frames * 15},
    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1 << 18},
    {VK_DESCRIPTOR_TYPE_SAMPLER, 1 << 18},
  };

  m_desc_pool.emplace(*m_instance, max_sets, pool_sizes);

  // Allocate set 1 (samplers) & set 2 (textures) for PBR pipeline
  std::array<VkDescriptorSetLayout, 2> tex_layouts{m_opaque_pipe.descriptor_set_layout(1), m_opaque_pipe.descriptor_set_layout(2)};
  std::array<uint32_t, 2> counts{n_samplers, n_images};
  std::array<VkDescriptorSet, 2> tex_sets{};
  m_desc_pool->allocate_descriptor_sets(tex_layouts, tex_sets, counts);
  m_pbr_set1 = tex_sets[0];
  m_pbr_set2 = tex_sets[1];

  if(!asset.samplers().empty())
    asset.write_samplers_set(m_pbr_set1, 0);
  if(!asset.images().empty())
    asset.write_texture_set(m_pbr_set2, 0);
}

void PbrRenderer::init(const ModelAsset &asset, uint32_t max_instances, uint32_t max_cluster_pairs, uint32_t max_lights)
{
  destroy();

  m_asset = &asset;
  m_max_instances = max_instances;
  m_max_cluster_pairs = max_cluster_pairs;
  m_max_lights = max_lights;

  create_dummy_resources();
  create_descriptor_pool(asset);

  const VkDeviceSize light_buf_size = sizeof(uint32_t) + sizeof(vec3) + std::max(1u, max_lights) * sizeof(GltfPipeline::Light);
  m_light_buf.create_buffer(light_buf_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

  m_dummy_candidate_count.create_buffer(sizeof(uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  m_dummy_candidates.create_buffer(sizeof(uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  m_dummy_hybrid_meta.create_buffer(32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

  set_lights(m_lights, m_ambient);

  const VkDeviceSize inst_size = std::max(1u, max_instances) * sizeof(GltfPipeline::InstanceData);
  const VkDeviceSize pair_size = std::max(1u, max_cluster_pairs) * sizeof(ClusterInstancePair);
  const VkDeviceSize vis_size = std::max(1u, max_cluster_pairs * 2) * sizeof(GltfPipeline::VisibleDraw);
  const VkDeviceSize indirect_size = std::max(1u, max_cluster_pairs) * sizeof(VkDrawIndexedIndirectCommand);
  const VkDeviceSize key_size = std::max(1u, max_cluster_pairs) * sizeof(uint32_t);

  for(auto &f: m_frames)
  {
    f.uniform_buf.create_buffer(sizeof(GltfPipeline::Uniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    f.cull_uniform_buf.create_buffer(sizeof(CullUniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    f.instance_buf.create_buffer(inst_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    f.pair_buf.create_buffer(pair_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    f.visible_draw_buf.create_buffer(vis_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    f.draw_count_buf.create_buffer(sizeof(uint32_t),
                                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    f.indirect_draw_buf.create_buffer(indirect_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    f.blend_draw_count_buf.create_buffer(sizeof(uint32_t),
                                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    f.blend_indirect_draw_buf.create_buffer(indirect_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                                            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    f.blend_key_buf.create_buffer(key_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    // Allocate descriptor sets via DescriptorPool
    f.cull_set = m_desc_pool->allocate_descriptor_set(m_cull_pipe.descriptor_set_layout(0));
    f.pbr_set0 = m_desc_pool->allocate_descriptor_set(m_opaque_pipe.descriptor_set_layout(0), 1u);
    f.pbr_set3 = m_desc_pool->allocate_descriptor_set(m_opaque_pipe.descriptor_set_layout(3));

    using namespace UpdateDescriptorSet;

    // Update compute cull descriptor set (set = 0)
    update_descriptor_sets(
      m_instance->device(), WriteBuffers<>({f.cull_set, 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{f.instance_buf.buffer(), 0, VK_WHOLE_SIZE}}),
      WriteBuffers<>({f.cull_set, 1, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{asset.buffer(), asset.cluster_offset(), VK_WHOLE_SIZE}}),
      WriteBuffers<>({f.cull_set, 2, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{f.draw_count_buf.buffer(), 0, sizeof(uint32_t)}}),
      WriteBuffers<>({f.cull_set, 3, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{f.indirect_draw_buf.buffer(), 0, VK_WHOLE_SIZE}}),
      WriteBuffers<>({f.cull_set, 4, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{f.visible_draw_buf.buffer(), 0, VK_WHOLE_SIZE}}),
      WriteBuffers<>({f.cull_set, 5, 0}, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, {{f.cull_uniform_buf.buffer(), 0, sizeof(CullUniform)}}),
      WriteImages<>({f.cull_set, 6, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, {{VK_NULL_HANDLE, m_dummy_image.view(), VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}}),
      WriteImages<>({f.cull_set, 7, 0}, VK_DESCRIPTOR_TYPE_SAMPLER, {{m_dummy_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}}),
      WriteBuffers<>({f.cull_set, 8, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_dummy_candidate_count.buffer(), 0, sizeof(uint32_t)}}),
      WriteBuffers<>({f.cull_set, 9, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_dummy_candidates.buffer(), 0, VK_WHOLE_SIZE}}),
      WriteBuffers<>({f.cull_set, 10, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{f.blend_draw_count_buf.buffer(), 0, sizeof(uint32_t)}}),
      WriteBuffers<>({f.cull_set, 11, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{f.blend_indirect_draw_buf.buffer(), 0, VK_WHOLE_SIZE}}),
      WriteBuffers<>({f.cull_set, 12, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{f.blend_key_buf.buffer(), 0, VK_WHOLE_SIZE}}),
      WriteBuffers<>({f.cull_set, 13, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_dummy_hybrid_meta.buffer(), 0, VK_WHOLE_SIZE}}),
      WriteBuffers<>({f.cull_set, 14, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{f.pair_buf.buffer(), 0, VK_WHOLE_SIZE}}));

    // Update PBR set 0 (uniform, lights, shadow sampler/image, visible_draws)
    update_descriptor_sets(
      m_instance->device(), WriteBuffers<>({f.pbr_set0, 0, 0}, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, {{f.uniform_buf.buffer(), 0, sizeof(GltfPipeline::Uniform)}}),
      WriteBuffers<>({f.pbr_set0, 1, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_light_buf.buffer(), 0, VK_WHOLE_SIZE}}),
      WriteImages<>({f.pbr_set0, 2, 0}, VK_DESCRIPTOR_TYPE_SAMPLER, {{m_dummy_shadow_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}}),
      WriteImages<>({f.pbr_set0, 3, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, {{VK_NULL_HANDLE, m_dummy_image.view(), VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}}),
      WriteBuffers<>({f.pbr_set0, 4, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{f.visible_draw_buf.buffer(), 0, VK_WHOLE_SIZE}}));

    // Update PBR set 3 (instances, materials)
    update_descriptor_sets(m_instance->device(), WriteBuffers<>({f.pbr_set3, 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{f.instance_buf.buffer(), 0, VK_WHOLE_SIZE}}),
                           WriteBuffers<>({f.pbr_set3, 1, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{asset.buffer(), asset.material_offset(), VK_WHOLE_SIZE}}));
  }
}

void PbrRenderer::destroy()
{
  if(!m_instance)
    return;

  m_instance->wait_renders_done();

  for(auto &f: m_frames) f.destroy();

  m_desc_pool.reset();
  m_dummy_shadow_sampler.destroy_with([&](VkSampler s) { vkDestroySampler(m_instance->device(), s, nullptr); });
  m_dummy_sampler.destroy_with([&](VkSampler s) { vkDestroySampler(m_instance->device(), s, nullptr); });
  m_dummy_image.destroy();

  m_dummy_hybrid_meta.destroy();
  m_dummy_candidates.destroy();
  m_dummy_candidate_count.destroy();
  m_light_buf.destroy();

  m_pbr_set1 = VK_NULL_HANDLE;
  m_pbr_set2 = VK_NULL_HANDLE;
  m_asset = nullptr;
}

void PbrRenderer::set_lights(const std::vector<GltfPipeline::Light> &lights, const vec3 &ambient)
{
  m_lights = lights;
  m_ambient = ambient;

  if(!m_light_buf.buffer())
    return;

  auto* ls = reinterpret_cast<GltfPipeline::LightStorage*>(m_light_buf.map());
  const uint32_t n = std::min(uint32_t(m_lights.size()), m_max_lights);
  ls->n_lights = n;
  ls->ambient = m_ambient;
  for(uint32_t i = 0; i < n; ++i) ls->lights[i] = m_lights[i];
  m_light_buf.flush_unmap();
}

void PbrRenderer::render(CommandBufferRef<> cmd_buf, PbrScene &scene, const mat4 &view_proj, const vec3 &cam_pos, uint32_t viewport_w, uint32_t viewport_h,
                         uint32_t debug_mode)
{
  if(!m_asset)
    return;

  scene.update_transforms();

  const uint32_t n_inst = std::min(scene.total_primitive_instances(), m_max_instances);
  const uint32_t n_pairs = std::min(scene.total_cluster_pairs(), m_max_cluster_pairs);

  auto &f = m_frames[m_instance->next_frame()];

  // Upload Uniform
  {
    auto* u = reinterpret_cast<GltfPipeline::Uniform*>(f.uniform_buf.map());
    u->transform = view_proj;
    u->cam_pos = cam_pos;
    u->debug_mode = debug_mode;
    f.uniform_buf.flush_unmap();
  }

  // Upload InstanceData & ClusterInstancePair
  if(n_inst > 0)
  {
    auto* inst_dst = reinterpret_cast<GltfPipeline::InstanceData*>(f.instance_buf.map());
    scene.write_instance_data(inst_dst);
    f.instance_buf.flush_unmap();
  }
  if(n_pairs > 0)
  {
    auto* pair_dst = reinterpret_cast<ClusterInstancePair*>(f.pair_buf.map());
    scene.write_cluster_instance_pairs(pair_dst);
    f.pair_buf.flush_unmap();
  }

  // Upload CullUniform
  {
    auto* cu = reinterpret_cast<CullUniform*>(f.cull_uniform_buf.map());
    extract_frustum_planes_reverse_z(view_proj, cu->frustum_planes);
    cu->cam_pos = cam_pos;
    cu->lod_scale = float(viewport_h) / (2.0f * std::tan(m_cull_config.fov_y_rad * 0.5f));
    cu->cluster_count = n_pairs;
    cu->flags = (m_cull_config.frustum_cull ? 1u : 0u) | (m_cull_config.backface_cone_cull ? 2u : 0u) | (m_cull_config.lod_cut ? 4u : 0u);
    cu->lod_error_threshold = m_cull_config.lod_error_threshold;
    cu->phase = 0u;
    f.cull_uniform_buf.flush_unmap();
  }

  // Clear indirect draw counts
  cmd_buf.cmd(vkCmdFillBuffer, f.draw_count_buf.buffer(), 0, sizeof(uint32_t), 0);
  cmd_buf.cmd(vkCmdFillBuffer, f.blend_draw_count_buf.buffer(), 0, sizeof(uint32_t), 0);

  VkMemoryBarrier2 fill_to_cull{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,     nullptr,
                                VK_PIPELINE_STAGE_2_TRANSFER_BIT,       VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT};
  VkDependencyInfo di_cull{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 1, &fill_to_cull, 0, nullptr, 0, nullptr};
  cmd_buf.cmd(vkCmdPipelineBarrier2, &di_cull);

  if(n_pairs > 0)
  {
    cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_COMPUTE, m_cull_pipe.pipeline());
    cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_COMPUTE, m_cull_pipe.layout(), 0, 1, &f.cull_set, 0, nullptr);
    cmd_buf.cmd(vkCmdDispatch, (n_pairs + 63u) / 64u, 1u, 1u);
  }

  VkMemoryBarrier2 cull_to_draw{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                nullptr,
                                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                VK_ACCESS_2_SHADER_WRITE_BIT,
                                VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
                                VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_SHADER_READ_BIT};
  VkDependencyInfo di_draw{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 1, &cull_to_draw, 0, nullptr, 0, nullptr};
  cmd_buf.cmd(vkCmdPipelineBarrier2, &di_draw);

  const auto &bg = GltfPipeline::c_background_color;
  cmd_buf.begin_rendering(*m_instance, false, VkClearColorValue{{bg.x, bg.y, bg.z, bg.w}}, 0.0f);

  VkViewport vp{0.0f, 0.0f, float(viewport_w), float(viewport_h), 0.0f, 1.0f};
  VkRect2D scissor{{0, 0}, {viewport_w, viewport_h}};
  cmd_buf.cmd(vkCmdSetViewport, 0, 1, &vp);
  cmd_buf.cmd(vkCmdSetScissor, 0, 1, &scissor);

  if(n_pairs > 0)
  {
    std::array<VkDescriptorSet, 4> sets{f.pbr_set0, m_pbr_set1, m_pbr_set2, f.pbr_set3};
    VkBuffer vbuf = m_asset->buffer();
    VkDeviceSize vofs = m_asset->vertex_offset();

    cmd_buf.cmd(vkCmdBindVertexBuffers, 0, 1, &vbuf, &vofs);
    cmd_buf.cmd(vkCmdBindIndexBuffer, vbuf, m_asset->cluster_index_offset(), GltfPipeline::c_index_type);

    // Opaque & alpha-masked pass
    cmd_buf.bind_graphics_pipeline(*m_instance, m_opaque_pipe.pipeline());
    cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_GRAPHICS, m_opaque_pipe.layout(), 0, uint32_t(sets.size()), sets.data(), 0, nullptr);
    cmd_buf.cmd(vkCmdDrawIndexedIndirectCount, f.indirect_draw_buf.buffer(), 0, f.draw_count_buf.buffer(), 0, n_pairs, sizeof(VkDrawIndexedIndirectCommand));

    // Alpha-blended pass
    cmd_buf.bind_graphics_pipeline(*m_instance, m_blend_pipe.pipeline());
    cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_GRAPHICS, m_blend_pipe.layout(), 0, uint32_t(sets.size()), sets.data(), 0, nullptr);
    cmd_buf.cmd(vkCmdDrawIndexedIndirectCount, f.blend_indirect_draw_buf.buffer(), 0, f.blend_draw_count_buf.buffer(), 0, n_pairs, sizeof(VkDrawIndexedIndirectCommand));
  }

  cmd_buf.end_rendering(*m_instance);
}
