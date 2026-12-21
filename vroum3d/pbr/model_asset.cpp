#include "model_asset.h"

#include "../core/update_descriptor_set.hpp"

#include <algorithm>
#include <utility>

using namespace Vroum3d::Core;
using namespace Vroum3d::Pbr;

ModelAsset::ModelAsset(ModelAsset &&other) noexcept :
  m_instance(std::exchange(other.m_instance, nullptr)), m_buffer(std::move(other.m_buffer)), m_buffer_mem(std::move(other.m_buffer_mem)),
  m_material_offset(std::exchange(other.m_material_offset, 0)), m_vertex_offset(std::exchange(other.m_vertex_offset, 0)),
  m_index_offset(std::exchange(other.m_index_offset, 0)), m_cluster_index_offset(std::exchange(other.m_cluster_index_offset, 0)),
  m_cluster_offset(std::exchange(other.m_cluster_offset, 0)), m_skin_offset(std::exchange(other.m_skin_offset, 0)),
  m_morph_offset(std::exchange(other.m_morph_offset, 0)), m_n_clusters(std::exchange(other.m_n_clusters, 0)),
  m_n_cluster_indices(std::exchange(other.m_n_cluster_indices, 0)), m_n_skin_vertices(std::exchange(other.m_n_skin_vertices, 0)),
  m_n_morph_deltas(std::exchange(other.m_n_morph_deltas, 0)), m_images(std::move(other.m_images)), m_samplers(std::move(other.m_samplers)),
  m_materials(std::move(other.m_materials)), m_meshes(std::move(other.m_meshes)), m_nodes(std::move(other.m_nodes)),
  m_skins(std::move(other.m_skins)), m_animations(std::move(other.m_animations)), m_bone_morphs(std::move(other.m_bone_morphs)),
  m_lights(std::move(other.m_lights)), m_collision_meshes(std::move(other.m_collision_meshes)),
  m_cameras(std::move(other.m_cameras)), m_aabb(other.m_aabb)
{
  other.m_aabb = AABB();
}

ModelAsset &ModelAsset::operator=(ModelAsset &&other) noexcept
{
  if(this != &other)
  {
    destroy();
    m_instance = std::exchange(other.m_instance, nullptr);
    m_buffer = std::move(other.m_buffer);
    m_buffer_mem = std::move(other.m_buffer_mem);
    m_material_offset = std::exchange(other.m_material_offset, 0);
    m_vertex_offset = std::exchange(other.m_vertex_offset, 0);
    m_index_offset = std::exchange(other.m_index_offset, 0);
    m_cluster_index_offset = std::exchange(other.m_cluster_index_offset, 0);
    m_cluster_offset = std::exchange(other.m_cluster_offset, 0);
    m_skin_offset = std::exchange(other.m_skin_offset, 0);
    m_morph_offset = std::exchange(other.m_morph_offset, 0);
    m_n_clusters = std::exchange(other.m_n_clusters, 0);
    m_n_cluster_indices = std::exchange(other.m_n_cluster_indices, 0);
    m_n_skin_vertices = std::exchange(other.m_n_skin_vertices, 0);
    m_n_morph_deltas = std::exchange(other.m_n_morph_deltas, 0);
    m_images = std::move(other.m_images);
    m_samplers = std::move(other.m_samplers);
    m_materials = std::move(other.m_materials);
    m_meshes = std::move(other.m_meshes);
    m_nodes = std::move(other.m_nodes);
    m_skins = std::move(other.m_skins);
    m_animations = std::move(other.m_animations);
    m_bone_morphs = std::move(other.m_bone_morphs);
    m_lights = std::move(other.m_lights);
    m_collision_meshes = std::move(other.m_collision_meshes);
    m_cameras = std::move(other.m_cameras);
    m_aabb = other.m_aabb;
    other.m_aabb = AABB();
  }
  return *this;
}

void ModelAsset::destroy()
{
  if(!m_instance)
    return;

  m_buffer.destroy_with([&](auto buf) { vkDestroyBuffer(m_instance->device(), buf, nullptr); });
  m_instance->free(m_buffer_mem);

  for(auto &samp: m_samplers)
    samp.destroy_with([&](auto s) { vkDestroySampler(m_instance->device(), s, nullptr); });

  for(auto &img: m_images)
  {
    img.view.destroy_with([&](auto v) { vkDestroyImageView(m_instance->device(), v, nullptr); });
    img.image.destroy_with([&](auto i) { vkDestroyImage(m_instance->device(), i, nullptr); });
    m_instance->free(img.mem);
  }

  m_images.clear();
  m_samplers.clear();
  m_materials.clear();
  m_meshes.clear();
  m_nodes.clear();
  m_skins.clear();
  m_animations.clear();
  m_bone_morphs.clear();
  m_lights.clear();
  m_collision_meshes.clear();
  m_cameras.clear();
  m_material_offset = 0;
  m_vertex_offset = 0;
  m_index_offset = 0;
  m_cluster_index_offset = 0;
  m_cluster_offset = 0;
  m_skin_offset = 0;
  m_morph_offset = 0;
  m_n_clusters = 0;
  m_n_cluster_indices = 0;
  m_n_skin_vertices = 0;
  m_n_morph_deltas = 0;
  m_aabb = AABB();
  m_instance = nullptr;
}

ModelAsset ModelAsset::load(Core::Instance &instance, const char* file_pth, GeometryProcessConfig config)
{
  config.apply_transforms = false;
  GltfLoader loader(instance, false);
  loader.set_process_config(config);
  loader.load_meshes(file_pth);
  loader.upload();
  return loader.release_to_model_asset();
}

void ModelAsset::write_texture_set(VkDescriptorSet ds, uint32_t binding) const
{
  if(!m_instance || m_images.empty())
    return;

  std::vector<VkDescriptorImageInfo> infos(m_images.size());
  std::transform(m_images.begin(), m_images.end(), infos.begin(),
                 [](const GpuImage &img) -> VkDescriptorImageInfo { return {VK_NULL_HANDLE, img.view, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}; });

  VkWriteDescriptorSet wds{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr,      ds,      binding, 0, uint32_t(infos.size()),
                           VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,       infos.data(), nullptr, nullptr};

  vkUpdateDescriptorSets(m_instance->device(), 1, &wds, 0, nullptr);
}

void ModelAsset::write_samplers_set(VkDescriptorSet ds, uint32_t binding) const
{
  if(!m_instance || m_samplers.empty())
    return;

  std::vector<VkDescriptorImageInfo> infos(m_samplers.size());
  std::transform(m_samplers.begin(), m_samplers.end(), infos.begin(),
                 [](const VkHandle<VkSampler> &s) -> VkDescriptorImageInfo { return {s, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}; });

  VkWriteDescriptorSet wds{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr,      ds,      binding, 0, uint32_t(infos.size()),
                           VK_DESCRIPTOR_TYPE_SAMPLER,             infos.data(), nullptr, nullptr};

  vkUpdateDescriptorSets(m_instance->device(), 1, &wds, 0, nullptr);
}

void ModelAsset::write_material_buffer(VkDescriptorSet ds, uint32_t binding) const
{
  if(!m_instance || !m_buffer)
    return;

  using namespace UpdateDescriptorSet;
  update_descriptor_sets(m_instance->device(), WriteBuffers<>({ds, binding, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_buffer, m_material_offset, VK_WHOLE_SIZE}}));
}

int32_t ModelAsset::find_mesh(std::string_view name) const
{
  for(std::size_t i = 0; i < m_meshes.size(); ++i)
    if(m_meshes[i].name == name)
      return int32_t(i);
  return -1;
}

int32_t ModelAsset::find_node(std::string_view name) const
{
  for(std::size_t i = 0; i < m_nodes.size(); ++i)
    if(m_nodes[i].name == name)
      return int32_t(i);
  return -1;
}

int32_t ModelAsset::MeshDesc::find_morph_target(std::string_view target_name) const
{
  for(std::size_t i = 0; i < morph_target_names.size(); ++i)
    if(morph_target_names[i] == target_name)
      return int32_t(i);
  return -1;
}

int32_t ModelAsset::find_morph_target(std::string_view name, uint32_t mesh_index) const
{
  if(mesh_index >= m_meshes.size())
    return -1;
  return m_meshes[mesh_index].find_morph_target(name);
}

int32_t ModelAsset::find_animation(std::string_view name) const
{
  for(std::size_t i = 0; i < m_animations.size(); ++i)
    if(m_animations[i].name == name)
      return int32_t(i);
  return -1;
}

int32_t ModelAsset::find_bone_morph(std::string_view name) const
{
  for(std::size_t i = 0; i < m_bone_morphs.size(); ++i)
    if(m_bone_morphs[i].name == name)
      return int32_t(i);
  return -1;
}

std::size_t ModelAsset::add_bone_morph_from_animation(std::size_t animation_index, float sample_time)
{
  const std::size_t idx = m_bone_morphs.size();
  m_bone_morphs.push_back(extract_bone_morph(m_animations.at(animation_index), *this, sample_time));
  return idx;
}

ModelAsset GltfLoader::release_to_model_asset()
{
  ModelAsset asset;
  asset.m_instance = m_instance;
  asset.m_buffer = std::move(m_buffer);
  asset.m_buffer_mem = std::move(m_buffer_mem);
  asset.m_material_offset = m_material_offset;
  asset.m_vertex_offset = m_vertex_offset;
  asset.m_index_offset = m_index_offset;
  asset.m_cluster_index_offset = m_cluster_index_offset;
  asset.m_cluster_offset = m_cluster_offset;
  asset.m_skin_offset = m_skin_offset;
  asset.m_morph_offset = m_morph_offset;
  asset.m_n_clusters = m_n_clusters;
  asset.m_n_cluster_indices = m_n_cluster_indices;
  asset.m_n_skin_vertices = m_n_skin_vertices;
  asset.m_n_morph_deltas = m_n_morph_deltas;
  asset.m_aabb = m_aabb;
  asset.m_skins = std::move(m_skins);
  asset.m_animations = std::move(m_animations);
  asset.m_lights = std::move(m_lights);
  asset.m_collision_meshes.reserve(m_collision_meshes.size());
  for(auto &cm: m_collision_meshes)
  {
    ModelAsset::CollisionMeshDesc dst;
    dst.name = std::move(cm.name);
    dst.triangles = std::move(cm.triangles);
    asset.m_collision_meshes.push_back(std::move(dst));
  }
  m_collision_meshes.clear();
  asset.m_cameras = std::move(m_cameras);
  asset.m_materials = std::move(m_materials);

  asset.m_images.reserve(m_images.size());
  for(auto &img: m_images)
  {
    ModelAsset::GpuImage gi;
    gi.image = std::move(img.image);
    gi.view = std::move(img.view);
    gi.mem = std::move(img.mem);
    gi.set_index = img.set_index;
    gi.w = img.w;
    gi.h = img.h;
    gi.miplevels = img.miplevels;
    asset.m_images.push_back(std::move(gi));
  }

  asset.m_samplers.reserve(m_samplers.size());
  for(auto &samp: m_samplers)
    asset.m_samplers.push_back(std::move(samp.sampler));

  uint32_t cluster_cursor = 0;
  uint32_t cluster_idx_cursor = 0;
  asset.m_meshes.reserve(m_meshes.size());
  for(const auto &mesh: m_meshes)
  {
    ModelAsset::MeshDesc md;
    md.name = mesh.name;
    md.default_weights = mesh.default_weights;
    md.morph_target_names = mesh.morph_target_names;
    md.aabb = mesh.aabb;
    md.primitives.reserve(mesh.primitives.size());
    for(const auto &prim: mesh.primitives)
    {
      ModelAsset::PrimitiveDesc pd;
      pd.first_index = prim.first_index;
      pd.first_vertex = prim.first_vertex;
      pd.n_index = prim.n_index;
      pd.n_vertex = prim.n_vertex;
      pd.material_index = prim.material_index;
      pd.alpha_mode = prim.material_index < asset.m_materials.size() ? static_cast<uint32_t>(asset.m_materials[prim.material_index].alpha_mode) : 0u;
      pd.aabb = prim.aabb;
      pd.first_cluster = cluster_cursor;
      pd.cluster_count = prim.geometry.cluster_count();
      pd.cluster_first_index = cluster_idx_cursor;
      pd.cluster_index_count = prim.geometry.cluster_index_count();
      pd.has_skin = prim.has_skin;
      pd.skin_vertex_offset = prim.skin_vertex_offset;
      pd.n_morph_targets = prim.n_morph_targets;
      pd.morph_delta_offset = prim.morph_delta_offset;
      cluster_cursor += pd.cluster_count;
      cluster_idx_cursor += pd.cluster_index_count;
      md.primitives.push_back(pd);
    }
    asset.m_meshes.push_back(std::move(md));
  }

  asset.m_nodes.reserve(m_nodes.size());
  for(auto &node: m_nodes)
  {
    ModelAsset::NodeDesc nd;
    nd.name = std::move(node.name);
    nd.translation = node.translation;
    nd.rotation = node.rotation;
    nd.scale = node.scale;
    nd.local_matrix = node.local_matrix;
    nd.local_normal_matrix = node.local_normal_matrix;
    nd.has_matrix = node.has_matrix;
    nd.parent = node.parent;
    nd.mesh_index = node.mesh_index;
    nd.skin_index = node.skin_index;
    nd.collision_only = node.collision_only;
    nd.weights = std::move(node.weights);
    nd.children = std::move(node.children);
    asset.m_nodes.push_back(std::move(nd));
  }

  for(const auto &clip: asset.m_animations)
  {
    if(clip.name.starts_with("BM_"))
      asset.m_bone_morphs.push_back(extract_bone_morph(clip, asset, 0.0f));
  }

  m_images.clear();
  m_samplers.clear();
  m_textures.clear();
  m_meshes.clear();
  m_nodes.clear();
  m_skins.clear();
  m_animations.clear();
  m_primitive_data.reset();
  m_primitive_data_size = 0;
  m_material_offset = 0;
  m_vertex_offset = 0;
  m_index_offset = 0;
  m_cluster_index_offset = 0;
  m_cluster_offset = 0;
  m_skin_offset = 0;
  m_morph_offset = 0;
  m_n_clusters = 0;
  m_n_cluster_indices = 0;
  m_n_skin_vertices = 0;
  m_n_morph_deltas = 0;
  m_aabb = AABB();

  return asset;
}

std::vector<Vroum3d::Collision::ColliderId> Vroum3d::Pbr::add_collision_meshes(Collision::CollisionWorld &world, const ModelAsset &asset,
                                                                               const Math::mat4 &world_transform, std::uint32_t layer,
                                                                               std::uint64_t user_data)
{
  std::vector<Collision::ColliderId> ids;
  ids.reserve(asset.collision_meshes().size());
  for(const auto &cm: asset.collision_meshes())
  {
    std::vector<Collision::Triangle> tris;
    tris.reserve(cm.triangles.size());
    for(const auto &t: cm.triangles)
    {
      const Math::vec4 wa = world_transform * Math::vec4(t.a.x, t.a.y, t.a.z, 1.0f);
      const Math::vec4 wb = world_transform * Math::vec4(t.b.x, t.b.y, t.b.z, 1.0f);
      const Math::vec4 wc = world_transform * Math::vec4(t.c.x, t.c.y, t.c.z, 1.0f);
      tris.push_back(Collision::Triangle{{wa.x, wa.y, wa.z}, {wb.x, wb.y, wb.z}, {wc.x, wc.y, wc.z}});
    }
    const Collision::ColliderId id = world.add_triangle_mesh(std::move(tris), layer, user_data);
    if(id != Collision::c_invalid_collider)
      ids.push_back(id);
  }
  return ids;
}
