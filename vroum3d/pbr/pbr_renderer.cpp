#include "pbr_renderer.h"

#include "../core/update_descriptor_set.hpp"
#include "../core/vkutil.h"
#include "shadow_maps.hpp"

#include <algorithm>
#include <bit>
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
  m_hiz_pipe(pr, Compute::PipelineInformation(pr, "hiz_reduce.comp.spv")),
  m_skin_morph_pipe(pr, Compute::PipelineInformation(pr, "skin_morph.comp.spv")), m_shadow_pipe(pr), m_shadow_pipe_alpha(pr),
  m_dummy_ssbo(instance), m_shared_host_buf(instance), m_shared_dynamic_host_buf(instance), m_shared_deformed_buf(instance), m_dummy_image(instance),
  m_hiz_image(instance)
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

void PbrRenderer::create_shared_descriptor_pool()
{
  const uint32_t n_frames = Instance::c_frames_in_flight;
  const uint32_t max_sets = n_frames * 2;

  std::vector<VkDescriptorPoolSize> pool_sizes{
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, n_frames * 2},
  };

  m_desc_pool.emplace(*m_instance, max_sets, pool_sizes);
}

void PbrRenderer::init(uint32_t max_instances, uint32_t max_cluster_pairs, uint32_t max_lights)
{
  destroy();

  m_max_instances = max_instances;
  m_max_cluster_pairs = max_cluster_pairs;
  m_max_lights = max_lights;

  create_dummy_resources();
  create_shared_descriptor_pool();

  VkPhysicalDeviceProperties dev_props{};
  vkGetPhysicalDeviceProperties(m_instance->pdev(), &dev_props);
  m_buffer_align = std::max<VkDeviceSize>({16u, dev_props.limits.minStorageBufferOffsetAlignment, dev_props.limits.minUniformBufferOffsetAlignment});
  auto align_up = [this](VkDeviceSize sz) -> VkDeviceSize { return (sz + m_buffer_align - 1) & ~(m_buffer_align - 1); };

  m_light_buf_size = sizeof(uint32_t) + sizeof(vec3) + std::max(1u, max_lights) * sizeof(GltfPipeline::Light);

  m_dummy_ssbo.create_buffer(64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

  m_inst_buf_size = std::max(1u, max_instances) * sizeof(GltfPipeline::InstanceData);
  m_deform_task_buf_size = 4096 * sizeof(DeformTask);
  m_joint_mat_buf_size = 4096 * sizeof(mat4);
  m_active_morph_buf_size = 8192 * sizeof(ActiveMorph);
  m_deformed_vert_buf_size = 65536 * sizeof(PackedVertex);

  VkDeviceSize host_cursor = 0;
  for(auto &f: m_frames)
  {
    f.uniform_ofs = host_cursor;
    host_cursor += align_up(sizeof(GltfPipeline::Uniform));

    f.light_ofs = host_cursor;
    host_cursor += align_up(m_light_buf_size);

    f.instance_ofs = host_cursor;
    host_cursor += align_up(m_inst_buf_size);

    f.dynamic_prepared = false;
  }

  m_shared_host_buf.create_buffer(host_cursor, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_buffer_align);
  m_shared_host_ptr = m_shared_host_buf.map();
  m_dynamic_buffers_ready = false;

  for(auto &f: m_frames)
  {
    f.shadow_set0 = m_desc_pool->allocate_descriptor_set(m_shadow_pipe.descriptor_set_layout(0));
    f.shadow_alpha_set0 = m_desc_pool->allocate_descriptor_set(m_shadow_pipe_alpha.descriptor_set_layout(0));

    using namespace UpdateDescriptorSet;
    update_descriptor_sets(
      m_instance->device(),
      WriteBuffers<>({f.shadow_set0, 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_shared_host_buf.buffer(), f.light_ofs, m_light_buf_size}}),
      WriteBuffers<>({f.shadow_alpha_set0, 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_shared_host_buf.buffer(), f.light_ofs, m_light_buf_size}}));
  }

  set_lights(m_lights, m_ambient);

  m_shadow_mgr.create_samplers(m_instance->device());
  m_shadows_bound = false;
  m_initialized = true;
}

void PbrRenderer::init(const ModelAsset &asset, uint32_t max_instances, uint32_t max_cluster_pairs, uint32_t max_lights)
{
  init(max_instances, max_cluster_pairs, max_lights);
  register_asset(asset);
}

void PbrRenderer::register_asset(const ModelAsset &asset)
{
  if(!m_initialized || m_assets.contains(&asset))
    return;

  auto [it, inserted] = m_assets.try_emplace(&asset, *m_instance);
  AssetData &ad = it->second;

  const uint32_t n_frames = Instance::c_frames_in_flight;
  const uint32_t max_sets = n_frames * 6 + 2;
  const uint32_t n_images = std::max(1u, uint32_t(asset.images().size()));
  const uint32_t n_samplers = std::max(1u, uint32_t(asset.samplers().size()));
  const uint32_t n_smaps = std::max(1u, uint32_t(m_lights.size()));

  std::vector<VkDescriptorPoolSize> pool_sizes{
    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, n_frames * 3},
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, n_frames * 42},
    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, (1 << 18) + n_frames * n_smaps},
    {VK_DESCRIPTOR_TYPE_SAMPLER, 1 << 18},
  };
  ad.desc_pool.emplace(*m_instance, max_sets, pool_sizes);

  std::array<VkDescriptorSetLayout, 2> tex_layouts{m_opaque_pipe.descriptor_set_layout(1), m_opaque_pipe.descriptor_set_layout(2)};
  std::array<uint32_t, 2> counts{n_samplers, n_images};
  std::array<VkDescriptorSet, 2> tex_sets{};
  ad.desc_pool->allocate_descriptor_sets(tex_layouts, tex_sets, counts);
  ad.pbr_set1 = tex_sets[0];
  ad.pbr_set2 = tex_sets[1];

  if(!asset.samplers().empty())
    asset.write_samplers_set(ad.pbr_set1, 0);
  if(!asset.images().empty())
    asset.write_texture_set(ad.pbr_set2, 0);

  const VkDeviceSize pair_size = std::max(1u, m_max_cluster_pairs) * sizeof(ClusterInstancePair);
  const VkDeviceSize vis_size = std::max(1u, m_max_cluster_pairs * 2) * sizeof(GltfPipeline::VisibleDraw);
  const VkDeviceSize indirect_size = std::max(1u, m_max_cluster_pairs) * sizeof(VkDrawIndexedIndirectCommand);
  const VkDeviceSize key_size = std::max(1u, m_max_cluster_pairs) * sizeof(uint32_t);
  const VkDeviceSize cand_size = std::max(1u, m_max_cluster_pairs) * sizeof(uint32_t);

  VkImageView hiz_view = m_hiz_image.image() != VK_NULL_HANDLE ? m_hiz_image.view() : m_dummy_image.view();
  auto align_up = [this](VkDeviceSize sz) -> VkDeviceSize { return (sz + m_buffer_align - 1) & ~(m_buffer_align - 1); };

  VkDeviceSize asset_host_cursor = 0;
  VkDeviceSize asset_dev_cursor = 0;
  for(uint32_t frame = 0; frame < n_frames; ++frame)
  {
    auto &af = ad.frames[frame];

    af.cull_uniform_ofs = asset_host_cursor;
    asset_host_cursor += align_up(sizeof(CullUniform));
    af.cull_uniform_p2_ofs = asset_host_cursor;
    asset_host_cursor += align_up(sizeof(CullUniform));
    af.pair_ofs = asset_host_cursor;
    asset_host_cursor += align_up(pair_size);

    af.draw_count_ofs = asset_dev_cursor;
    asset_dev_cursor += align_up(sizeof(uint32_t));
    af.blend_draw_count_ofs = asset_dev_cursor;
    asset_dev_cursor += align_up(sizeof(uint32_t));
    af.candidate_count_ofs = asset_dev_cursor;
    asset_dev_cursor += align_up(sizeof(uint32_t));
    af.p1_clear_size = af.candidate_count_ofs + sizeof(uint32_t) - af.draw_count_ofs;
    af.p2_clear_size = af.blend_draw_count_ofs + sizeof(uint32_t) - af.draw_count_ofs;

    af.visible_draw_ofs = asset_dev_cursor;
    asset_dev_cursor += align_up(vis_size);
    af.indirect_draw_ofs = asset_dev_cursor;
    asset_dev_cursor += align_up(indirect_size);
    af.blend_indirect_draw_ofs = asset_dev_cursor;
    asset_dev_cursor += align_up(indirect_size);
    af.blend_key_ofs = asset_dev_cursor;
    asset_dev_cursor += align_up(key_size);
    af.candidate_ofs = asset_dev_cursor;
    asset_dev_cursor += align_up(cand_size);
  }

  ad.host_buf.create_buffer(asset_host_cursor, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_buffer_align);
  ad.host_ptr = ad.host_buf.map();
  ad.device_buf.create_buffer(asset_dev_cursor,
                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_buffer_align);

  using namespace UpdateDescriptorSet;

  for(uint32_t frame = 0; frame < n_frames; ++frame)
  {
    auto &f = m_frames[frame];
    auto &af = ad.frames[frame];

    af.pbr_set0 = ad.desc_pool->allocate_descriptor_set(m_opaque_pipe.descriptor_set_layout(0), n_smaps);
    af.cull_set = ad.desc_pool->allocate_descriptor_set(m_cull_pipe.descriptor_set_layout(0));
    af.cull_set_p2 = ad.desc_pool->allocate_descriptor_set(m_cull_pipe.descriptor_set_layout(0));
    af.skin_morph_set = ad.desc_pool->allocate_descriptor_set(m_skin_morph_pipe.descriptor_set_layout(0));
    af.pbr_set3 = ad.desc_pool->allocate_descriptor_set(m_opaque_pipe.descriptor_set_layout(3));
    af.shadow_set1 = ad.desc_pool->allocate_descriptor_set(m_shadow_pipe.descriptor_set_layout(1));

    auto write_cull_set = [&](VkDescriptorSet ds, VkDeviceSize uniform_ofs) {
      update_descriptor_sets(
        m_instance->device(), WriteBuffers<>({ds, 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_shared_host_buf.buffer(), f.instance_ofs, m_inst_buf_size}}),
        WriteBuffers<>({ds, 1, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{asset.buffer(), asset.cluster_offset(), VK_WHOLE_SIZE}}),
        WriteBuffers<>({ds, 2, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{ad.device_buf.buffer(), af.draw_count_ofs, sizeof(uint32_t)}}),
        WriteBuffers<>({ds, 3, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{ad.device_buf.buffer(), af.indirect_draw_ofs, indirect_size}}),
        WriteBuffers<>({ds, 4, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{ad.device_buf.buffer(), af.visible_draw_ofs, vis_size}}),
        WriteBuffers<>({ds, 5, 0}, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, {{ad.host_buf.buffer(), uniform_ofs, sizeof(CullUniform)}}),
        WriteImages<>({ds, 6, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, {{VK_NULL_HANDLE, hiz_view, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}}),
        WriteImages<>({ds, 7, 0}, VK_DESCRIPTOR_TYPE_SAMPLER, {{m_dummy_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}}),
        WriteBuffers<>({ds, 8, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{ad.device_buf.buffer(), af.candidate_count_ofs, sizeof(uint32_t)}}),
        WriteBuffers<>({ds, 9, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{ad.device_buf.buffer(), af.candidate_ofs, cand_size}}),
        WriteBuffers<>({ds, 10, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{ad.device_buf.buffer(), af.blend_draw_count_ofs, sizeof(uint32_t)}}),
        WriteBuffers<>({ds, 11, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{ad.device_buf.buffer(), af.blend_indirect_draw_ofs, indirect_size}}),
        WriteBuffers<>({ds, 12, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{ad.device_buf.buffer(), af.blend_key_ofs, key_size}}),
        WriteBuffers<>({ds, 13, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{ad.host_buf.buffer(), af.pair_ofs, pair_size}}));
    };

    write_cull_set(af.cull_set, af.cull_uniform_ofs);
    write_cull_set(af.cull_set_p2, af.cull_uniform_p2_ofs);

    auto shadow_infos = m_shadow_mgr.image_infos();
    const bool has_shadows = m_shadows_bound && !shadow_infos.empty();
    VkSampler shadow_sampler = has_shadows ? m_shadow_mgr.compare_sampler : m_dummy_shadow_sampler;
    std::vector<DescriptorImageInfo> default_shadow_infos{{VK_NULL_HANDLE, m_dummy_image.view(), VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}};
    const auto &smap_infos = has_shadows ? shadow_infos : default_shadow_infos;

    VkBuffer skin_buf = asset.has_skinning() ? VkBuffer(asset.buffer()) : m_dummy_ssbo.buffer();
    VkDeviceSize skin_ofs = asset.has_skinning() ? asset.skin_offset() : 0;
    VkBuffer morph_buf = asset.has_morphs() ? VkBuffer(asset.buffer()) : m_dummy_ssbo.buffer();
    VkDeviceSize morph_ofs = asset.has_morphs() ? asset.morph_offset() : 0;

    update_descriptor_sets(
      m_instance->device(),
      WriteBuffers<>({af.pbr_set0, 0, 0}, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, {{m_shared_host_buf.buffer(), f.uniform_ofs, sizeof(GltfPipeline::Uniform)}}),
      WriteBuffers<>({af.pbr_set0, 1, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_shared_host_buf.buffer(), f.light_ofs, m_light_buf_size}}),
      WriteImages<>({af.pbr_set0, 2, 0}, VK_DESCRIPTOR_TYPE_SAMPLER, {{shadow_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}}),
      WriteImages<>({af.pbr_set0, 3, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, smap_infos),
      WriteBuffers<>({af.pbr_set0, 4, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{ad.device_buf.buffer(), af.visible_draw_ofs, vis_size}}),
      WriteBuffers<>({af.skin_morph_set, 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{asset.buffer(), asset.vertex_offset(), VK_WHOLE_SIZE}}),
      WriteBuffers<>({af.skin_morph_set, 1, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{skin_buf, skin_ofs, VK_WHOLE_SIZE}}),
      WriteBuffers<>({af.skin_morph_set, 2, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{morph_buf, morph_ofs, VK_WHOLE_SIZE}}),
      WriteBuffers<>({af.pbr_set3, 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_shared_host_buf.buffer(), f.instance_ofs, m_inst_buf_size}}),
      WriteBuffers<>({af.pbr_set3, 1, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{asset.buffer(), asset.material_offset(), VK_WHOLE_SIZE}}),
      WriteBuffers<>({af.shadow_set1, 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_shared_host_buf.buffer(), f.instance_ofs, m_inst_buf_size}}),
      WriteBuffers<>({af.shadow_set1, 1, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{asset.buffer(), asset.material_offset(), VK_WHOLE_SIZE}}));
  }
  write_dynamic_descriptors(asset, ad);
}

void PbrRenderer::write_dynamic_descriptors(const ModelAsset &asset, AssetData &ad)
{
  (void)asset;
  using namespace UpdateDescriptorSet;
  const uint32_t n_frames = Instance::c_frames_in_flight;
  for(uint32_t frame = 0; frame < n_frames; ++frame)
  {
    const auto &f = m_frames[frame];
    auto &af = ad.frames[frame];

    VkBuffer dyn_host_buf = m_dynamic_buffers_ready ? m_shared_dynamic_host_buf.buffer() : m_dummy_ssbo.buffer();
    VkBuffer deformed_buf = m_dynamic_buffers_ready ? m_shared_deformed_buf.buffer() : m_dummy_ssbo.buffer();
    VkDeviceSize task_ofs = m_dynamic_buffers_ready ? f.deform_task_ofs : 0;
    VkDeviceSize task_sz = m_dynamic_buffers_ready ? m_deform_task_buf_size : 64;
    VkDeviceSize joint_ofs = m_dynamic_buffers_ready ? f.joint_matrix_ofs : 0;
    VkDeviceSize joint_sz = m_dynamic_buffers_ready ? m_joint_mat_buf_size : 64;
    VkDeviceSize morph_ofs = m_dynamic_buffers_ready ? f.active_morph_ofs : 0;
    VkDeviceSize morph_sz = m_dynamic_buffers_ready ? m_active_morph_buf_size : 64;
    VkDeviceSize def_ofs = m_dynamic_buffers_ready ? f.deformed_vertex_ofs : 0;
    VkDeviceSize def_sz = m_dynamic_buffers_ready ? m_deformed_vert_buf_size : 64;

    update_descriptor_sets(
      m_instance->device(),
      WriteBuffers<>({af.skin_morph_set, 3, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{dyn_host_buf, task_ofs, task_sz}}),
      WriteBuffers<>({af.skin_morph_set, 4, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{dyn_host_buf, joint_ofs, joint_sz}}),
      WriteBuffers<>({af.skin_morph_set, 5, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{dyn_host_buf, morph_ofs, morph_sz}}),
      WriteBuffers<>({af.skin_morph_set, 6, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{deformed_buf, def_ofs, def_sz}}),
      WriteBuffers<>({af.pbr_set3, 2, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{deformed_buf, def_ofs, def_sz}}),
      WriteBuffers<>({af.shadow_set1, 2, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{deformed_buf, def_ofs, def_sz}}));
  }
}

void PbrRenderer::ensure_dynamic_buffers()
{
  if(m_dynamic_buffers_ready)
    return;

  auto align_up = [this](VkDeviceSize sz) -> VkDeviceSize { return (sz + m_buffer_align - 1) & ~(m_buffer_align - 1); };
  VkDeviceSize dyn_host_cursor = 0;
  VkDeviceSize deformed_cursor = 0;
  for(auto &f: m_frames)
  {
    f.deform_task_ofs = dyn_host_cursor;
    dyn_host_cursor += align_up(m_deform_task_buf_size);

    f.joint_matrix_ofs = dyn_host_cursor;
    dyn_host_cursor += align_up(m_joint_mat_buf_size);

    f.active_morph_ofs = dyn_host_cursor;
    dyn_host_cursor += align_up(m_active_morph_buf_size);

    f.deformed_vertex_ofs = deformed_cursor;
    deformed_cursor += align_up(m_deformed_vert_buf_size);
  }

  m_shared_dynamic_host_buf.create_buffer(dyn_host_cursor, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_buffer_align);
  m_shared_dynamic_host_ptr = m_shared_dynamic_host_buf.map();
  m_shared_deformed_buf.create_buffer(deformed_cursor, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_buffer_align);
  m_dynamic_buffers_ready = true;

  for(auto &[asset, ad]: m_assets) write_dynamic_descriptors(*asset, ad);
}

void PbrRenderer::unregister_asset(const ModelAsset &asset)
{
  auto it = m_assets.find(&asset);
  if(it == m_assets.end())
    return;

  m_instance->wait_renders_done();
  it->second.destroy();
  m_assets.erase(it);
}

void PbrRenderer::ensure_scene_assets_registered(const PbrScene &scene)
{
  for(const ModelAsset* asset: scene.collect_assets())
    if(asset)
      register_asset(*asset);
}

std::vector<ShadowMapManager::AssetShadowBinding> PbrRenderer::build_shadow_bindings(const PbrScene &scene, uint32_t frame_idx) const
{
  std::vector<ShadowMapManager::AssetShadowBinding> bindings;
  const auto &f = m_frames[frame_idx];
  for(const ModelAsset* asset: scene.collect_assets())
  {
    auto it = m_assets.find(asset);
    if(it == m_assets.end())
      continue;
    const auto &ad = it->second;
    const auto &af = ad.frames[frame_idx];
    ShadowMapManager::AssetShadowBinding b;
    b.asset = asset;
    b.shadow_ds = {f.shadow_set0, af.shadow_set1};
    b.shadow_ds_alpha = {f.shadow_alpha_set0, ad.pbr_set1, ad.pbr_set2, af.pbr_set3};
    bindings.push_back(b);
  }
  return bindings;
}

void PbrRenderer::destroy()
{
  if(!m_instance || !m_initialized)
    return;

  m_instance->wait_renders_done();

  for(auto &[_, ad]: m_assets) ad.destroy();
  m_assets.clear();

  for(auto &f: m_frames) f.destroy();

  if(m_shared_host_ptr)
  {
    m_shared_host_buf.unmap();
    m_shared_host_ptr = nullptr;
  }
  m_shared_host_buf.destroy();
  if(m_shared_dynamic_host_ptr)
  {
    m_shared_dynamic_host_buf.unmap();
    m_shared_dynamic_host_ptr = nullptr;
  }
  m_shared_dynamic_host_buf.destroy();
  m_shared_deformed_buf.destroy();
  m_dynamic_buffers_ready = false;

  m_desc_pool.reset();
  destroy_hiz_resources();
  m_shadow_mgr.destroy(m_instance->device());
  m_shadows_bound = false;
  m_dummy_shadow_sampler.destroy_with([&](VkSampler s) { vkDestroySampler(m_instance->device(), s, nullptr); });
  m_dummy_sampler.destroy_with([&](VkSampler s) { vkDestroySampler(m_instance->device(), s, nullptr); });
  m_dummy_image.destroy();

  m_dummy_ssbo.destroy();
  m_initialized = false;
}

void PbrRenderer::set_lights(const std::vector<GltfPipeline::Light> &lights, const vec3 &ambient)
{
  m_lights = lights;
  m_ambient = ambient;

  const uint32_t n = std::min(uint32_t(m_lights.size()), m_max_lights);
  if(!m_shared_host_ptr)
    return;
  for(auto &f: m_frames)
  {
    auto* ls = reinterpret_cast<GltfPipeline::LightStorage*>(m_shared_host_ptr + f.light_ofs);
    ls->n_lights = n;
    ls->ambient = m_ambient;
    for(uint32_t i = 0; i < n; ++i) ls->lights[i] = m_lights[i];
    m_shared_host_buf.flush(f.light_ofs, m_light_buf_size);
  }
}

AABB PbrRenderer::compute_scene_aabb(const PbrScene &scene) const
{
  AABB res;
  for(const auto &inst_obj: scene.mesh_instances())
  {
    if(!inst_obj.visible || !inst_obj.asset)
      continue;
    const auto &mesh_aabb = inst_obj.asset->meshes()[inst_obj.mesh_index].aabb;
    const auto &world = scene.node(inst_obj.node_index).world_matrix;
    for(const auto &c: mesh_aabb.corners())
    {
      vec4 wc = world * vec4(c.x, c.y, c.z, 1.0f);
      res.merge_in(vec3(wc.x, wc.y, wc.z));
    }
  }
  return res;
}

void PbrRenderer::update_shadow_descriptors()
{
  auto infos = m_shadow_mgr.image_infos();
  if(infos.empty())
    return;

  using namespace UpdateDescriptorSet;
  for(auto &[_, ad]: m_assets)
  {
    for(auto &af: ad.frames)
    {
      update_descriptor_sets(
        m_instance->device(),
        WriteImages<>({af.pbr_set0, 2, 0}, VK_DESCRIPTOR_TYPE_SAMPLER, {{m_shadow_mgr.compare_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}}),
        WriteImages<>({af.pbr_set0, 3, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, infos));
    }
  }
  m_shadows_bound = true;
}

void PbrRenderer::bake_static_shadows(PbrScene &scene)
{
  if(!m_initialized || m_lights.empty())
    return;

  ensure_scene_assets_registered(scene);
  scene.update_transforms();
  AABB scene_aabb = compute_scene_aabb(scene);

  m_shadow_mgr.lights = m_lights;
  for(auto &f_item: m_frames)
  {
    auto* ls = reinterpret_cast<GltfPipeline::LightStorage*>(m_shared_host_ptr + f_item.light_ofs);
    m_shadow_mgr.setup_lights(ls, scene_aabb, m_ambient);
    m_shared_host_buf.flush(f_item.light_ofs, m_light_buf_size);
  }

  m_shadow_mgr.prepare_shadowmaps(*m_instance);

  auto &f = m_frames[0];
  const uint32_t n_inst = std::min(scene.total_primitive_instances(), m_max_instances);
  if(n_inst > 0)
  {
    auto* inst_dst = reinterpret_cast<GltfPipeline::InstanceData*>(m_shared_host_ptr + f.instance_ofs);
    scene.write_instance_data(inst_dst);
    m_shared_host_buf.flush(f.instance_ofs, VkDeviceSize(n_inst) * sizeof(GltfPipeline::InstanceData));
  }

  auto bindings = build_shadow_bindings(scene, 0);
  if(!bindings.empty())
  {
    CommandPool pool(*m_instance, m_instance->graphic_queue_index());
    CommandBuffer cmd(*m_instance, pool);
    cmd.begin_primary();
    m_shadow_mgr.record_shadow_passes(cmd, m_shadow_pipe, m_shadow_pipe_alpha, bindings, scene);
    cmd.end();
    m_instance->quick_submit(cmd.cmd_buf(), m_instance->graphics_queue());
  }

  update_shadow_descriptors();
}

void PbrRenderer::render_dynamic_shadows(CommandBufferRef<> cmd_buf, PbrScene &scene)
{
  if(!m_initialized || m_lights.empty())
    return;

  ensure_scene_assets_registered(scene);
  scene.update_transforms();
  AABB scene_aabb = compute_scene_aabb(scene);

  m_shadow_mgr.lights = m_lights;
  if(!m_shadows_bound)
  {
    m_shadow_mgr.prepare_shadowmaps(*m_instance);
    update_shadow_descriptors();
  }

  const uint32_t frame_idx = m_instance->next_frame();
  auto &f = m_frames[frame_idx];

  {
    auto* ls = reinterpret_cast<GltfPipeline::LightStorage*>(m_shared_host_ptr + f.light_ofs);
    m_shadow_mgr.setup_lights(ls, scene_aabb, m_ambient);
    m_shared_host_buf.flush(f.light_ofs, m_light_buf_size);
  }

  prepare_dynamic_instances(cmd_buf, scene, frame_idx);

  const uint32_t n_inst = std::min(scene.total_primitive_instances(), m_max_instances);
  if(n_inst > 0)
  {
    auto* inst_dst = reinterpret_cast<GltfPipeline::InstanceData*>(m_shared_host_ptr + f.instance_ofs);
    scene.write_instance_data(inst_dst, &f.deformed_offsets);
    m_shared_host_buf.flush(f.instance_ofs, VkDeviceSize(n_inst) * sizeof(GltfPipeline::InstanceData));
  }

  auto bindings = build_shadow_bindings(scene, frame_idx);
  if(!bindings.empty())
    m_shadow_mgr.record_shadow_passes(cmd_buf, m_shadow_pipe, m_shadow_pipe_alpha, bindings, scene);
}

void PbrRenderer::destroy_hiz_resources()
{
  for(VkImageView v: m_hiz_mip_views)
    if(v != VK_NULL_HANDLE)
      vkDestroyImageView(m_instance->device(), v, nullptr);
  m_hiz_mip_views.clear();
  m_hiz_mip_sets.clear();
  m_hiz_mip0_sets.fill(VK_NULL_HANDLE);
  m_bound_depth_views.fill(VK_NULL_HANDLE);
  m_hiz_pool.reset();
  m_hiz_image.destroy();
  m_hiz_w = 0;
  m_hiz_h = 0;
  m_hiz_mips = 0;
  m_hiz_valid = false;
}

void PbrRenderer::ensure_hiz_resources(uint32_t viewport_w, uint32_t viewport_h)
{
  const uint32_t target_w = std::max(1u, std::bit_floor(viewport_w));
  const uint32_t target_h = std::max(1u, std::bit_floor(viewport_h));

  if(m_hiz_w == target_w && m_hiz_h == target_h && m_hiz_image.image() != VK_NULL_HANDLE)
  {
    bool depth_changed = false;
    for(uint32_t frame = 0; frame < Instance::c_frames_in_flight; ++frame)
    {
      if(m_bound_depth_views[frame] != m_instance->depth_view(frame))
      {
        depth_changed = true;
        break;
      }
    }
    if(depth_changed)
    {
      m_instance->wait_renders_done();
      using namespace UpdateDescriptorSet;
      for(uint32_t frame = 0; frame < Instance::c_frames_in_flight; ++frame)
      {
        VkImageView dv = m_instance->depth_view(frame);
        m_bound_depth_views[frame] = dv;
        if(dv != VK_NULL_HANDLE)
        {
          update_descriptor_sets(
            m_instance->device(),
            WriteImages<>({m_hiz_mip0_sets[frame], 0, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, {{VK_NULL_HANDLE, dv, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}}));
        }
      }
      m_hiz_valid = false;
    }
    return;
  }

  m_instance->wait_renders_done();
  destroy_hiz_resources();

  m_hiz_w = target_w;
  m_hiz_h = target_h;
  m_hiz_mips = std::max(1u, uint32_t(std::bit_width(std::max(m_hiz_w, m_hiz_h))));

  m_hiz_image.create_image_and_view(VK_IMAGE_TYPE_2D, VK_FORMAT_R32_SFLOAT, {m_hiz_w, m_hiz_h, 1},
                                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_hiz_mips, 1, 0,
                                    vkutil::components_id, {VK_IMAGE_ASPECT_COLOR_BIT, 0, m_hiz_mips, 0, 1});

  {
    CommandBuffer cmd(*m_instance, m_instance->transfer_pool());
    cmd.begin_primary();
    VkImageMemoryBarrier2 imb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                              nullptr,
                              VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
                              0,
                              VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                              VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                              0,
                              0,
                              m_hiz_image.image(),
                              {VK_IMAGE_ASPECT_COLOR_BIT, 0, m_hiz_mips, 0, 1}};
    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, 1, &imb};
    cmd.cmd(vkCmdPipelineBarrier2, &di);
    cmd.end();
    m_instance->quick_submit(cmd.cmd_buf());
  }

  m_hiz_mip_views.resize(m_hiz_mips, VK_NULL_HANDLE);
  for(uint32_t m = 0; m < m_hiz_mips; ++m)
  {
    VkImageViewCreateInfo ivci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                               nullptr,
                               0,
                               m_hiz_image.image(),
                               VK_IMAGE_VIEW_TYPE_2D,
                               VK_FORMAT_R32_SFLOAT,
                               vkutil::components_id,
                               {VK_IMAGE_ASPECT_COLOR_BIT, m, 1, 0, 1}};
    vk_check(vkCreateImageView(m_instance->device(), &ivci, nullptr, &m_hiz_mip_views[m]));
  }

  const uint32_t n_frames = Instance::c_frames_in_flight;
  const uint32_t total_sets = n_frames + (m_hiz_mips > 1 ? m_hiz_mips - 1 : 0);
  std::vector<VkDescriptorPoolSize> sizes{
    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, total_sets},
    {VK_DESCRIPTOR_TYPE_SAMPLER, total_sets},
    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, total_sets},
  };
  m_hiz_pool.emplace(*m_instance, total_sets, sizes);

  VkDescriptorSetLayout hiz_layout = m_hiz_pipe.descriptor_set_layout(0);
  using namespace UpdateDescriptorSet;

  for(uint32_t frame = 0; frame < n_frames; ++frame)
  {
    m_hiz_mip0_sets[frame] = m_hiz_pool->allocate_descriptor_set(hiz_layout);
    m_bound_depth_views[frame] = m_instance->depth_view(frame);
    update_descriptor_sets(
      m_instance->device(),
      WriteImages<>({m_hiz_mip0_sets[frame], 0, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                    {{VK_NULL_HANDLE, m_bound_depth_views[frame], VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}}),
      WriteImages<>({m_hiz_mip0_sets[frame], 1, 0}, VK_DESCRIPTOR_TYPE_SAMPLER, {{m_dummy_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}}),
      WriteImages<>({m_hiz_mip0_sets[frame], 2, 0}, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                    {{VK_NULL_HANDLE, m_hiz_mip_views[0], VK_IMAGE_LAYOUT_GENERAL}}));
  }

  m_hiz_mip_sets.resize(m_hiz_mips > 1 ? m_hiz_mips - 1 : 0);
  for(uint32_t m = 1; m < m_hiz_mips; ++m)
  {
    m_hiz_mip_sets[m - 1] = m_hiz_pool->allocate_descriptor_set(hiz_layout);
    update_descriptor_sets(
      m_instance->device(),
      WriteImages<>({m_hiz_mip_sets[m - 1], 0, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                    {{VK_NULL_HANDLE, m_hiz_mip_views[m - 1], VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}}),
      WriteImages<>({m_hiz_mip_sets[m - 1], 1, 0}, VK_DESCRIPTOR_TYPE_SAMPLER, {{m_dummy_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}}),
      WriteImages<>({m_hiz_mip_sets[m - 1], 2, 0}, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                    {{VK_NULL_HANDLE, m_hiz_mip_views[m], VK_IMAGE_LAYOUT_GENERAL}}));
  }

  for(auto &[_, ad]: m_assets)
  {
    for(auto &af: ad.frames)
    {
      update_descriptor_sets(
        m_instance->device(),
        WriteImages<>({af.cull_set, 6, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, {{VK_NULL_HANDLE, m_hiz_image.view(), VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}}),
        WriteImages<>({af.cull_set_p2, 6, 0}, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                      {{VK_NULL_HANDLE, m_hiz_image.view(), VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}}));
    }
  }
}

void PbrRenderer::build_hiz_pyramid(CommandBufferRef<> cmd_buf, uint32_t frame_idx, uint32_t viewport_w, uint32_t viewport_h)
{
  std::array<VkImageMemoryBarrier2, 2> pre_barriers{{{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                      nullptr,
                                                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                                                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                                      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                                      VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                                      VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                                                      VK_QUEUE_FAMILY_IGNORED,
                                                      VK_QUEUE_FAMILY_IGNORED,
                                                      m_instance->depth_image(),
                                                      {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}},
                                                     {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                      nullptr,
                                                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                                      0,
                                                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                                      VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                                      VK_IMAGE_LAYOUT_UNDEFINED,
                                                      VK_IMAGE_LAYOUT_GENERAL,
                                                      VK_QUEUE_FAMILY_IGNORED,
                                                      VK_QUEUE_FAMILY_IGNORED,
                                                      m_hiz_image.image(),
                                                      {VK_IMAGE_ASPECT_COLOR_BIT, 0, m_hiz_mips, 0, 1}}}};
  VkDependencyInfo di_pre{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, uint32_t(pre_barriers.size()), pre_barriers.data()};
  cmd_buf.cmd(vkCmdPipelineBarrier2, &di_pre);

  struct HizPC
  {
    uint32_t src_w, src_h;
    uint32_t dst_w, dst_h;
    uint32_t is_mip0;
  };

  cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_COMPUTE, m_hiz_pipe.pipeline());

  {
    HizPC pc{viewport_w, viewport_h, m_hiz_w, m_hiz_h, 1u};
    cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_COMPUTE, m_hiz_pipe.layout(), 0, 1, &m_hiz_mip0_sets[frame_idx], 0, nullptr);
    cmd_buf.cmd(vkCmdPushConstants, m_hiz_pipe.layout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    cmd_buf.cmd(vkCmdDispatch, (m_hiz_w + 7u) / 8u, (m_hiz_h + 7u) / 8u, 1u);
  }

  uint32_t src_w = m_hiz_w, src_h = m_hiz_h;
  for(uint32_t m = 1; m < m_hiz_mips; ++m)
  {
    VkImageMemoryBarrier2 mip_barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                      nullptr,
                                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                      VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                      VK_IMAGE_LAYOUT_GENERAL,
                                      VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                                      VK_QUEUE_FAMILY_IGNORED,
                                      VK_QUEUE_FAMILY_IGNORED,
                                      m_hiz_image.image(),
                                      {VK_IMAGE_ASPECT_COLOR_BIT, m - 1, 1, 0, 1}};
    VkDependencyInfo di_mip{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, 1, &mip_barrier};
    cmd_buf.cmd(vkCmdPipelineBarrier2, &di_mip);

    uint32_t dst_w = std::max(1u, src_w >> 1);
    uint32_t dst_h = std::max(1u, src_h >> 1);
    HizPC pc{src_w, src_h, dst_w, dst_h, 0u};
    cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_COMPUTE, m_hiz_pipe.layout(), 0, 1, &m_hiz_mip_sets[m - 1], 0, nullptr);
    cmd_buf.cmd(vkCmdPushConstants, m_hiz_pipe.layout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    cmd_buf.cmd(vkCmdDispatch, (dst_w + 7u) / 8u, (dst_h + 7u) / 8u, 1u);

    src_w = dst_w;
    src_h = dst_h;
  }

  std::array<VkImageMemoryBarrier2, 2> post_barriers{{{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                       nullptr,
                                                       VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                                       VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                                       VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                                       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                                       VK_IMAGE_LAYOUT_GENERAL,
                                                       VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                                                       VK_QUEUE_FAMILY_IGNORED,
                                                       VK_QUEUE_FAMILY_IGNORED,
                                                       m_hiz_image.image(),
                                                       {VK_IMAGE_ASPECT_COLOR_BIT, m_hiz_mips - 1, 1, 0, 1}},
                                                      {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                       nullptr,
                                                       VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                                       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                                       VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                                                       VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                                       VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                                                       VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                                       VK_QUEUE_FAMILY_IGNORED,
                                                       VK_QUEUE_FAMILY_IGNORED,
                                                       m_instance->depth_image(),
                                                       {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}}}};
  VkDependencyInfo di_post{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, uint32_t(post_barriers.size()), post_barriers.data()};
  cmd_buf.cmd(vkCmdPipelineBarrier2, &di_post);
}

void PbrRenderer::prepare_dynamic_instances(CommandBufferRef<> cmd_buf, PbrScene &scene, uint32_t frame_idx)
{
  auto &f = m_frames[frame_idx];
  if(f.dynamic_prepared)
    return;

  f.deformed_offsets.clear();
  std::vector<DeformTask> tasks;
  std::vector<const ModelAsset*> task_assets;
  std::vector<mat4> joint_matrices;
  std::vector<ActiveMorph> active_morphs;
  std::vector<mat4> tmp_joints;
  uint32_t deformed_vertex_cursor = 0;

  for(const auto &inst: scene.mesh_instances())
  {
    if(!inst.visible || !inst.asset)
      continue;

    const auto &prims = inst.asset->meshes()[inst.mesh_index].primitives;
    const bool has_skin_inst = inst.skin_index >= 0 && !inst.skin_nodes.empty();
    const bool has_morph_weights = !inst.morph_weights.empty();

    uint32_t joint_offset = 0;
    if(has_skin_inst)
    {
      scene.compute_skin_matrices(inst, tmp_joints);
      joint_offset = uint32_t(joint_matrices.size());
      joint_matrices.insert(joint_matrices.end(), tmp_joints.begin(), tmp_joints.end());
    }

    uint32_t morph_offset = uint32_t(active_morphs.size());
    uint32_t morph_count = 0;
    if(has_morph_weights)
    {
      for(uint32_t t = 0; t < uint32_t(inst.morph_weights.size()); ++t)
      {
        const float w = inst.morph_weights[t];
        if(std::abs(w) > 1e-5f)
        {
          active_morphs.push_back({t, w});
          ++morph_count;
        }
      }
    }

    for(const auto &prim: prims)
    {
      const bool prim_skin = has_skin_inst && prim.has_skin;
      const bool prim_morph = morph_count > 0 && prim.n_morph_targets > 0;
      if(!prim_skin && !prim_morph)
      {
        f.deformed_offsets.push_back(0xFFFFFFFFu);
        continue;
      }

      if(deformed_vertex_cursor + prim.n_vertex > 65536u || tasks.size() >= 4096u || joint_matrices.size() > 4096u || active_morphs.size() > 8192u)
      {
        f.deformed_offsets.push_back(0xFFFFFFFFu);
        continue;
      }

      DeformTask task;
      task.rest_vertex_offset = uint32_t(prim.first_vertex);
      task.deformed_vertex_offset = deformed_vertex_cursor;
      task.vertex_count = prim.n_vertex;
      task.skin_vertex_offset = prim_skin ? prim.skin_vertex_offset : 0xFFFFFFFFu;
      task.joint_matrix_offset = prim_skin ? joint_offset : 0u;
      task.morph_delta_offset = prim_morph ? prim.morph_delta_offset : 0u;
      task.active_morph_offset = prim_morph ? morph_offset : 0u;
      task.active_morph_count = prim_morph ? morph_count : 0u;

      f.deformed_offsets.push_back(deformed_vertex_cursor);
      deformed_vertex_cursor += prim.n_vertex;
      tasks.push_back(task);
      task_assets.push_back(inst.asset);
    }
  }

  if(tasks.empty())
  {
    f.dynamic_prepared = true;
    return;
  }

  ensure_dynamic_buffers();

  {
    const VkDeviceSize tasks_bytes = VkDeviceSize(tasks.size()) * sizeof(DeformTask);
    auto* dst = reinterpret_cast<DeformTask*>(m_shared_dynamic_host_ptr + f.deform_task_ofs);
    std::memcpy(dst, tasks.data(), tasks_bytes);
    m_shared_dynamic_host_buf.flush(f.deform_task_ofs, tasks_bytes);
  }
  if(!joint_matrices.empty())
  {
    const VkDeviceSize joints_bytes = VkDeviceSize(joint_matrices.size()) * sizeof(mat4);
    auto* dst = reinterpret_cast<mat4*>(m_shared_dynamic_host_ptr + f.joint_matrix_ofs);
    std::memcpy(dst, joint_matrices.data(), joints_bytes);
    m_shared_dynamic_host_buf.flush(f.joint_matrix_ofs, joints_bytes);
  }
  if(!active_morphs.empty())
  {
    const VkDeviceSize morphs_bytes = VkDeviceSize(active_morphs.size()) * sizeof(ActiveMorph);
    auto* dst = reinterpret_cast<ActiveMorph*>(m_shared_dynamic_host_ptr + f.active_morph_ofs);
    std::memcpy(dst, active_morphs.data(), morphs_bytes);
    m_shared_dynamic_host_buf.flush(f.active_morph_ofs, morphs_bytes);
  }

  cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_COMPUTE, m_skin_morph_pipe.pipeline());
  for(uint32_t i = 0; i < uint32_t(tasks.size()); ++i)
  {
    auto it = m_assets.find(task_assets[i]);
    if(it == m_assets.end())
      continue;
    auto &af = it->second.frames[frame_idx];
    cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_COMPUTE, m_skin_morph_pipe.layout(), 0, 1, &af.skin_morph_set, 0, nullptr);
    cmd_buf.cmd(vkCmdPushConstants, m_skin_morph_pipe.layout(), VK_SHADER_STAGE_COMPUTE_BIT, 0u, uint32_t(sizeof(uint32_t)), &i);
    cmd_buf.cmd(vkCmdDispatch, (tasks[i].vertex_count + 63u) / 64u, 1u, 1u);
  }

  VkMemoryBarrier2 skin_to_vert{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                nullptr,
                                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                VK_ACCESS_2_SHADER_WRITE_BIT,
                                VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
                                VK_ACCESS_2_SHADER_READ_BIT};
  VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 1, &skin_to_vert, 0, nullptr, 0, nullptr};
  cmd_buf.cmd(vkCmdPipelineBarrier2, &di);

  f.dynamic_prepared = true;
}

void PbrRenderer::render(CommandBufferRef<> cmd_buf, PbrScene &scene, const mat4 &view_proj, const vec3 &cam_pos, uint32_t viewport_w, uint32_t viewport_h,
                         uint32_t debug_mode, bool end_render_pass)
{
  render_internal(cmd_buf, scene, view_proj, mat4::identity(), vec4(1.0f, 1.0f, 0.0f, 0.0f), 0.1f, cam_pos, viewport_w, viewport_h, debug_mode, false,
                  end_render_pass);
}

void PbrRenderer::render(CommandBufferRef<> cmd_buf, PbrScene &scene, const PerspectiveCamera &cam, uint32_t viewport_w, uint32_t viewport_h,
                         uint32_t debug_mode, bool end_render_pass)
{
  m_cull_config.fov_y_rad = cam.fov_y();
  mat4 view = cam.get_matrix();
  mat4 proj = cam.proj_matrix();
  vec4 proj_params(proj.at(0, 0), proj.at(1, 1), proj.at(2, 2), proj.at(2, 3));
  render_internal(cmd_buf, scene, proj * view, view, proj_params, cam.znear(), cam.position(), viewport_w, viewport_h, debug_mode, m_cull_config.hiz_cull,
                  end_render_pass);
}

void PbrRenderer::render_internal(CommandBufferRef<> cmd_buf, PbrScene &scene, const mat4 &view_proj, const mat4 &view, const vec4 &proj_params,
                                  float znear, const vec3 &cam_pos, uint32_t viewport_w, uint32_t viewport_h, uint32_t debug_mode, bool allow_hiz,
                                  bool end_render_pass)
{
  if(!m_initialized || viewport_w == 0 || viewport_h == 0)
    return;

  ensure_scene_assets_registered(scene);

  if(allow_hiz)
    ensure_hiz_resources(viewport_w, viewport_h);

  const bool run_hiz_cull = allow_hiz && m_hiz_valid;

  scene.update_transforms();

  const uint32_t n_inst = std::min(scene.total_primitive_instances(), m_max_instances);
  const uint32_t frame_idx = m_instance->next_frame();
  auto &f = m_frames[frame_idx];
  prepare_dynamic_instances(cmd_buf, scene, frame_idx);

  // Upload shared Uniform & InstanceData
  {
    auto* u = reinterpret_cast<GltfPipeline::Uniform*>(m_shared_host_ptr + f.uniform_ofs);
    u->transform = view_proj;
    u->cam_pos = cam_pos;
    u->debug_mode = debug_mode;
    m_shared_host_buf.flush(f.uniform_ofs, sizeof(GltfPipeline::Uniform));
  }

  if(n_inst > 0)
  {
    auto* inst_dst = reinterpret_cast<GltfPipeline::InstanceData*>(m_shared_host_ptr + f.instance_ofs);
    scene.write_instance_data(inst_dst, &f.deformed_offsets);
    m_shared_host_buf.flush(f.instance_ofs, VkDeviceSize(n_inst) * sizeof(GltfPipeline::InstanceData));
  }

  struct ActiveAsset
  {
    const ModelAsset* asset = nullptr;
    AssetData* data = nullptr;
    uint32_t n_pairs = 0;
  };

  std::vector<ActiveAsset> active_assets;
  for(const ModelAsset* asset: scene.collect_assets())
  {
    auto it = m_assets.find(asset);
    if(it == m_assets.end())
      continue;
    auto &ad = it->second;
    auto &af = ad.frames[frame_idx];
    uint32_t n_pairs = std::min(scene.total_cluster_pairs_for_asset(*asset), m_max_cluster_pairs);
    if(n_pairs > 0)
    {
      auto* pair_dst = reinterpret_cast<ClusterInstancePair*>(ad.host_ptr + af.pair_ofs);
      scene.write_cluster_instance_pairs_for_asset(*asset, pair_dst);
      ad.host_buf.flush(af.pair_ofs, VkDeviceSize(n_pairs) * sizeof(ClusterInstancePair));
      active_assets.push_back({asset, &ad, n_pairs});
    }
  }

  const uint32_t base_flags = (m_cull_config.frustum_cull ? 1u : 0u) | (m_cull_config.backface_cone_cull ? 2u : 0u) | (m_cull_config.lod_cut ? 4u : 0u);
  const float lod_scale = float(viewport_h) / (2.0f * std::tan(m_cull_config.fov_y_rad * 0.5f));

  for(const auto &aa: active_assets)
  {
    auto &ad = *aa.data;
    auto &af = ad.frames[frame_idx];
    {
      auto* cu = reinterpret_cast<CullUniform*>(ad.host_ptr + af.cull_uniform_ofs);
      extract_frustum_planes_reverse_z(view_proj, cu->frustum_planes);
      cu->hiz_view = m_prev_hiz_view;
      cu->proj_params = m_prev_proj_params;
      cu->cam_pos = cam_pos;
      cu->lod_scale = lod_scale;
      cu->cluster_count = aa.n_pairs;
      cu->flags = base_flags | (run_hiz_cull ? (8u | 16u) : 0u);
      cu->lod_error_threshold = m_cull_config.lod_error_threshold;
      cu->znear = m_prev_znear;
      cu->hiz_width = m_hiz_w;
      cu->hiz_height = m_hiz_h;
      cu->hiz_miplevels = m_hiz_mips;
      cu->phase = 0u;
      ad.host_buf.flush(af.cull_uniform_ofs, sizeof(CullUniform));
    }

    if(run_hiz_cull)
    {
      auto* cu2 = reinterpret_cast<CullUniform*>(ad.host_ptr + af.cull_uniform_p2_ofs);
      extract_frustum_planes_reverse_z(view_proj, cu2->frustum_planes);
      cu2->hiz_view = view;
      cu2->proj_params = proj_params;
      cu2->cam_pos = cam_pos;
      cu2->lod_scale = lod_scale;
      cu2->cluster_count = aa.n_pairs;
      cu2->flags = base_flags | 8u;
      cu2->lod_error_threshold = m_cull_config.lod_error_threshold;
      cu2->znear = znear;
      cu2->hiz_width = m_hiz_w;
      cu2->hiz_height = m_hiz_h;
      cu2->hiz_miplevels = m_hiz_mips;
      cu2->phase = 1u;
      ad.host_buf.flush(af.cull_uniform_p2_ofs, sizeof(CullUniform));
    }
  }

  VkMemoryBarrier2 fill_to_cull{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,     nullptr,
                                VK_PIPELINE_STAGE_2_TRANSFER_BIT,       VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT};
  VkDependencyInfo di_cull{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 1, &fill_to_cull, 0, nullptr, 0, nullptr};

  VkMemoryBarrier2 cull_to_draw{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                nullptr,
                                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                VK_ACCESS_2_SHADER_WRITE_BIT,
                                VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
                                VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_SHADER_READ_BIT};
  VkDependencyInfo di_draw{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 1, &cull_to_draw, 0, nullptr, 0, nullptr};

  if(!active_assets.empty())
  {
    for(const auto &aa: active_assets)
    {
      auto &af = aa.data->frames[frame_idx];
      cmd_buf.cmd(vkCmdFillBuffer, aa.data->device_buf.buffer(), af.draw_count_ofs, af.p1_clear_size, 0);
    }
    cmd_buf.cmd(vkCmdPipelineBarrier2, &di_cull);

    cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_COMPUTE, m_cull_pipe.pipeline());
    for(const auto &aa: active_assets)
    {
      auto &af = aa.data->frames[frame_idx];
      cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_COMPUTE, m_cull_pipe.layout(), 0, 1, &af.cull_set, 0, nullptr);
      cmd_buf.cmd(vkCmdDispatch, (aa.n_pairs + 63u) / 64u, 1u, 1u);
    }
    cmd_buf.cmd(vkCmdPipelineBarrier2, &di_draw);
  }

  auto record_draws = [&]() {
    VkViewport vp{0.0f, 0.0f, float(viewport_w), float(viewport_h), 0.0f, 1.0f};
    VkRect2D scissor{{0, 0}, {viewport_w, viewport_h}};
    cmd_buf.cmd(vkCmdSetViewport, 0, 1, &vp);
    cmd_buf.cmd(vkCmdSetScissor, 0, 1, &scissor);

    for(const auto &aa: active_assets)
    {
      auto &ad = *aa.data;
      auto &af = ad.frames[frame_idx];
      std::array<VkDescriptorSet, 4> sets{af.pbr_set0, ad.pbr_set1, ad.pbr_set2, af.pbr_set3};
      VkBuffer buf = aa.asset->buffer();
      VkDeviceSize vofs = aa.asset->vertex_offset();

      cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_GRAPHICS, m_opaque_pipe.pipeline());
      cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_GRAPHICS, m_opaque_pipe.layout(), 0, uint32_t(sets.size()), sets.data(), 0, nullptr);
      cmd_buf.cmd(vkCmdBindVertexBuffers, 0, 1, &buf, &vofs);
      cmd_buf.cmd(vkCmdBindIndexBuffer, buf, aa.asset->cluster_index_offset(), VK_INDEX_TYPE_UINT32);
      cmd_buf.cmd(vkCmdDrawIndexedIndirectCount, ad.device_buf.buffer(), af.indirect_draw_ofs, ad.device_buf.buffer(), af.draw_count_ofs, aa.n_pairs,
                  uint32_t(sizeof(VkDrawIndexedIndirectCommand)));

      cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_GRAPHICS, m_blend_pipe.pipeline());
      cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_GRAPHICS, m_blend_pipe.layout(), 0, uint32_t(sets.size()), sets.data(), 0, nullptr);
      cmd_buf.cmd(vkCmdDrawIndexedIndirectCount, ad.device_buf.buffer(), af.blend_indirect_draw_ofs, ad.device_buf.buffer(), af.blend_draw_count_ofs, aa.n_pairs,
                  uint32_t(sizeof(VkDrawIndexedIndirectCommand)));
    }
  };

  const VkAttachmentStoreOp phase1_depth_store = allow_hiz ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
  cmd_buf.begin_rendering(*m_instance, false, {{0.0f, 0.0f, 0.0f, 1.0f}}, 0.0f, phase1_depth_store, false);
  if(!active_assets.empty())
    record_draws();

  if(allow_hiz)
  {
    cmd_buf.end_rendering(*m_instance, !run_hiz_cull && end_render_pass);
    build_hiz_pyramid(cmd_buf, frame_idx, viewport_w, viewport_h);
    if(!run_hiz_cull && !end_render_pass)
      cmd_buf.begin_rendering(*m_instance, false, {{0.0f, 0.0f, 0.0f, 1.0f}}, 0.0f, VK_ATTACHMENT_STORE_OP_DONT_CARE, true);
  }
  else if(end_render_pass)
  {
    cmd_buf.end_rendering(*m_instance, true);
  }

  if(run_hiz_cull)
  {
    if(!active_assets.empty())
    {
      VkMemoryBarrier2 draw_to_p2{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                  nullptr,
                                  VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
                                  VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_SHADER_READ_BIT,
                                  VK_PIPELINE_STAGE_2_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                  VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_WRITE_BIT};
      VkDependencyInfo di_p2{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 1, &draw_to_p2, 0, nullptr, 0, nullptr};
      cmd_buf.cmd(vkCmdPipelineBarrier2, &di_p2);

      for(const auto &aa: active_assets)
      {
        auto &af = aa.data->frames[frame_idx];
        cmd_buf.cmd(vkCmdFillBuffer, aa.data->device_buf.buffer(), af.draw_count_ofs, af.p2_clear_size, 0);
      }
      cmd_buf.cmd(vkCmdPipelineBarrier2, &di_cull);

      cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_COMPUTE, m_cull_pipe.pipeline());
      for(const auto &aa: active_assets)
      {
        auto &af = aa.data->frames[frame_idx];
        cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_COMPUTE, m_cull_pipe.layout(), 0, 1, &af.cull_set_p2, 0, nullptr);
        cmd_buf.cmd(vkCmdDispatch, (aa.n_pairs + 63u) / 64u, 1u, 1u);
      }
      cmd_buf.cmd(vkCmdPipelineBarrier2, &di_draw);
    }

    cmd_buf.begin_rendering(*m_instance, false, {{0.0f, 0.0f, 0.0f, 1.0f}}, 0.0f, VK_ATTACHMENT_STORE_OP_DONT_CARE, true);
    if(!active_assets.empty())
      record_draws();
    if(end_render_pass)
      cmd_buf.end_rendering(*m_instance, true);
  }

  if(allow_hiz)
  {
    m_prev_hiz_view = view;
    m_prev_proj_params = proj_params;
    m_prev_znear = znear;
    m_hiz_valid = true;
  }

  f.dynamic_prepared = false;
}
