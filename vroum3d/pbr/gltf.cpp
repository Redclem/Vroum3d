#include "gltf.h"

#include "../core/objects.h"
#include "../core/update_descriptor_set.hpp"
#include "../core/vkutil.h"
#include "../math/mat.hpp"
#include "../math/vec.hpp"
#include "../volk_wrapper.h"
#include "gltf_pipeline.hpp"
#include "tiny_gltf_v3.h"

#include <cstdint>
#include <cstring>
#include <cwchar>
#include <format>
#include <iostream>
#include <ktx.h>
#include <stdexcept>
#include <string_view>

using namespace Vroum3d::Core;
using namespace Vroum3d::Math;
using namespace Vroum3d::Pbr;

using std::uint16_t;

void GltfLoader::parse_model(const char* file_pth, tg3_model &model)
{
  tg3_error_stack errors;
  tg3_error_stack_init(&errors);

  tg3_parse_options opts;
  tg3_parse_options_init(&opts);

  tg3_error_code err_code = tg3_parse_file(&model, &errors, file_pth, 10, &opts);

  if(err_code != TG3_OK)
  {
    for(uint32_t i(0); i < errors.count; ++i)
      std::cout << errors.entries[i].severity << " : " << (errors.entries[i].message ? errors.entries[i].message : "(null)") << std::endl;

    tg3_model_free(&model);
    tg3_error_stack_free(&errors);

    throw std::runtime_error(std::format("Error loading gltf file {}", file_pth));
  }

  tg3_error_stack_free(&errors);
}

void GltfLoader::extract_lights_and_cameras(const tg3_model* model)
{
  m_lights.clear();
  m_collision_meshes.clear();
  m_cameras.clear();

  for(uint32_t nde(0); nde != model->nodes_count; ++nde)
  {
    const auto &node = model->nodes[nde];
    const dmat4 &world = m_nodes[nde].matrix;

    if(node.light >= 0 && uint32_t(node.light) < model->lights_count)
    {
      const auto &l = model->lights[node.light];
      const vec3 color(float(l.color[0]), float(l.color[1]), float(l.color[2]));
      const vec3 power = color * float(l.intensity);
      const std::string_view type_sv = l.type.data ? std::string_view(l.type.data, l.type.len) : std::string_view("point");

      if(type_sv == "directional")
      {
        const dvec4 d_world = world * dvec4(0.0, 0.0, -1.0, 0.0);
        vec3 dir(float(d_world.x), float(d_world.y), float(d_world.z));
        const float len = dir.norm();
        dir = (len > 1e-6f) ? (dir / len) : vec3(0.0f, -1.0f, 0.0f);
        m_lights.emplace_back(dir, false, power);
      }
      else
      {
        const dvec4 p_world = world * dvec4(0.0, 0.0, 0.0, 1.0);
        m_lights.emplace_back(vec3(float(p_world.x), float(p_world.y), float(p_world.z)), true, power);
      }
    }

    if(node.camera >= 0 && uint32_t(node.camera) < model->cameras_count)
    {
      const auto &c = model->cameras[node.camera];
      const dvec4 p_world = world * dvec4(0.0, 0.0, 0.0, 1.0);
      const dvec4 f_world = world * dvec4(0.0, 0.0, -1.0, 0.0);

      vec3 fwd(float(f_world.x), float(f_world.y), float(f_world.z));
      const float len = fwd.norm();
      fwd = (len > 1e-6f) ? (fwd / len) : vec3(0.0f, 0.0f, -1.0f);

      CameraInfo info;
      info.position = vec3(float(p_world.x), float(p_world.y), float(p_world.z));
      info.pitch = std::asin(std::clamp(fwd.y, -1.0f, 1.0f));
      info.yaw = std::atan2(fwd.x, -fwd.z);
      info.valid = true;

      if(c.type.data && std::string_view(c.type.data, c.type.len) == "perspective")
      {
        info.yfov = float(c.perspective.yfov);
        info.znear = float(c.perspective.znear);
        info.zfar = float(c.perspective.zfar);
      }

      m_cameras.push_back(info);
    }
  }
}

void GltfLoader::load_scene_info(const char* file_pth)
{
  destroy();

  tg3_model model;
  parse_model(file_pth, model);

  load_nodes(&model);
  load_skins(&model);
  load_animations(&model);
  extract_lights_and_cameras(&model);

  tg3_model_free(&model);
}

void GltfLoader::load_meshes(const char* file_pth)
{
  destroy();

  tg3_model model;
  parse_model(file_pth, model);

  m_meshes.resize(model.meshes_count);
  m_aabb = AABB();

  load_nodes(&model);
  load_skins(&model);
  load_animations(&model);
  extract_lights_and_cameras(&model);
  load_samplers(&model);

  m_images.resize(model.images_count);

  m_textures.reserve(model.textures_count);
  for(uint32_t i_tex(0); i_tex != model.textures_count; ++i_tex) { load_texture(model.textures + i_tex); }

  find_image_uses(&model);

  for(uint32_t i_im(0); i_im != model.images_count; ++i_im)
  {
    load_image(&model, model.images + i_im, m_images[i_im]);
    m_images[i_im].set_index = i_im;
  }

  load_materials(&model);

  // Identify meshes referenced exclusively by COL_ nodes so we skip GPU processing/upload for them
  std::vector<bool> mesh_rendered(model.meshes_count, false);
  for(const auto &n: m_nodes)
  {
    if(!n.collision_only && n.mesh_index >= 0 && std::size_t(n.mesh_index) < mesh_rendered.size())
      mesh_rendered[std::size_t(n.mesh_index)] = true;
  }

  extract_collision_meshes(&model);

  for(uint32_t i_mesh(0); i_mesh != model.meshes_count; i_mesh++)
  {
    if(mesh_rendered[i_mesh])
      load_mesh(&model, &model.meshes[i_mesh], m_meshes[i_mesh]);
  }

  pack_primitive_data();

  if constexpr(c_enable_geometry_opt_stats)
  {
    if(m_process_config.log_optimization_stats)
    {
      GeometryOptimizationStats scene_opt_stats;
      MeshletStats scene_meshlet_stats;
      std::size_t prim_count = 0;
      for(const auto &mesh: m_meshes)
      {
        for(const auto &prim: mesh.primitives)
        {
          scene_opt_stats.accumulate(prim.geometry.optimization_stats());
          scene_meshlet_stats.accumulate(prim.geometry.meshlet_stats());
          ++prim_count;
        }
      }
      GeometryProcessor::print_optimization_stats(scene_opt_stats, file_pth, prim_count);
      if(m_process_config.generate_meshlets)
      {
        GeometryProcessor::print_meshlet_stats(scene_meshlet_stats, file_pth, prim_count);
      }
    }
  }

  tg3_model_free(&model);
}

void GltfLoader::load_nodes(const tg3_model* model)
{
  m_nodes.resize(model->nodes_count);
  std::vector<bool> computed(m_nodes.size(), false);
  std::vector<bool> ischild(m_nodes.size(), false);

  for(uint32_t nde(0); nde != model->nodes_count; ++nde)
  {
    auto &node = model->nodes[nde];
    if(node.name.data && node.name.len > 0)
      m_nodes[nde].name.assign(node.name.data, node.name.len);
    m_nodes[nde].collision_only = (m_nodes[nde].name.rfind("COL_", 0) == 0);
    m_nodes[nde].translation = vec3(float(node.translation[0]), float(node.translation[1]), float(node.translation[2]));
    m_nodes[nde].rotation = vec4(float(node.rotation[0]), float(node.rotation[1]), float(node.rotation[2]), float(node.rotation[3]));
    m_nodes[nde].scale = vec3(float(node.scale[0]), float(node.scale[1]), float(node.scale[2]));
    m_nodes[nde].mesh_index = node.mesh;
    m_nodes[nde].skin_index = node.skin;
    if(node.weights && node.weights_count > 0)
    {
      m_nodes[nde].weights.resize(node.weights_count);
      for(uint32_t w = 0; w < node.weights_count; ++w) m_nodes[nde].weights[w] = float(node.weights[w]);
    }
    m_nodes[nde].children.reserve(node.children_count);
    for(auto child = node.children, end = node.children + node.children_count; child != end; ++child)
    {
      ischild[*child] = true;
      m_nodes[*child].parent = int32_t(nde);
      m_nodes[nde].children.push_back(uint32_t(*child));
    }
  }

  auto compute_node = [&](auto cn, int32_t nde, const dmat4 &transform, const dmat3 &normal_transform) {
    if(computed[nde])
      return;

    const auto &node = model->nodes[nde];

    static_assert(sizeof(node.matrix) == sizeof(mat<double, 4>));

    dmat4 mat = *reinterpret_cast<const dmat4*>(node.matrix);

    mat = dmat4(scale(dvec3(node.scale[0], node.scale[1], node.scale[2]))) * mat;
    mat = dmat4(quater_rotate(node.rotation[0], node.rotation[1], node.rotation[2], node.rotation[3])) * mat;

    dmat3 norm_mat = associated_normal_transform(dmat3(mat));
    mat = translate(Math::generic_vec3<double>(node.translation[0], node.translation[1], node.translation[2])) * mat;

    m_nodes[nde].local_matrix = mat4(mat);
    m_nodes[nde].local_normal_matrix = mat3(norm_mat);
    m_nodes[nde].has_matrix = (node.has_matrix != 0);

    norm_mat = normal_transform * norm_mat;
    mat = transform * mat;

    m_nodes[nde].matrix = mat;
    m_nodes[nde].normal_matrix = norm_mat;

    for(auto child = node.children, end = node.children + node.children_count; child != end; ++child) { cn(cn, *child, mat, norm_mat); }

    if(node.mesh >= 0 && std::size_t(node.mesh) < m_meshes.size())
    {
      auto &mesh = m_meshes[node.mesh];

      mesh.transform = mat;
      mesh.normal_transform = norm_mat;
    }
  };

  for(uint32_t nde(0); nde != model->nodes_count; ++nde)
  {
    if(!ischild[nde])
      compute_node(compute_node, nde, dmat4::identity(), dmat3::identity());
  }
}

void GltfLoader::extract_collision_meshes(const tg3_model* model)
{
  m_collision_meshes.clear();
  for(const auto &n: m_nodes)
  {
    if(!n.collision_only || n.mesh_index < 0 || std::size_t(n.mesh_index) >= model->meshes_count)
      continue;

    const tg3_mesh &mesh = model->meshes[n.mesh_index];
    CollisionMesh cm;
    cm.name = n.name;
    const mat4 node_mat(n.matrix);

    for(uint32_t p = 0; p < mesh.primitives_count; ++p)
    {
      const tg3_primitive &prim = mesh.primitives[p];
      int32_t pos_acc_idx = -1;
      for(uint32_t a = 0; a < prim.attributes_count; ++a)
      {
        if(prim.attributes[a].key.data && !strcmp(prim.attributes[a].key.data, "POSITION"))
        {
          pos_acc_idx = prim.attributes[a].value;
          break;
        }
      }
      if(pos_acc_idx < 0)
        continue;

      const auto &pos_acc = model->accessors[pos_acc_idx];
      std::vector<vec3> positions(pos_acc.count);
      load_attribute<float>(model, &pos_acc, reinterpret_cast<char*>(positions.data()), sizeof(vec3));

      for(auto &v: positions)
      {
        const vec4 w = node_mat * vec4(v.x, v.y, v.z, 1.0f);
        v = vec3(w.x, w.y, w.z);
      }

      std::vector<uint32_t> indices;
      if(prim.indices >= 0)
      {
        const auto &idx_acc = model->accessors[prim.indices];
        indices.resize(idx_acc.count);
        load_attribute<uint32_t>(model, &idx_acc, reinterpret_cast<char*>(indices.data()), 0);
      }
      else
      {
        indices.resize(positions.size());
        for(uint32_t k = 0; k < uint32_t(indices.size()); ++k) indices[k] = k;
      }

      const std::size_t n_tris = indices.size() / 3;
      cm.triangles.reserve(cm.triangles.size() + n_tris);
      for(std::size_t t = 0; t < n_tris; ++t)
      {
        const uint32_t i0 = indices[t * 3 + 0];
        const uint32_t i1 = indices[t * 3 + 1];
        const uint32_t i2 = indices[t * 3 + 2];
        if(i0 < positions.size() && i1 < positions.size() && i2 < positions.size())
          cm.triangles.push_back(Collision::Triangle{positions[i0], positions[i1], positions[i2]});
      }
    }

    if(!cm.triangles.empty())
      m_collision_meshes.push_back(std::move(cm));
  }
}

void GltfLoader::load_mesh(const tg3_model* model, const tg3_mesh* mesh_ptr, Mesh &mesh)
{
  if(mesh_ptr->name.data && mesh_ptr->name.len > 0)
    mesh.name.assign(mesh_ptr->name.data, mesh_ptr->name.len);
  else
    mesh.name.clear();
  mesh.primitives.resize(mesh_ptr->primitives_count);
  mesh.default_weights.clear();
  if(mesh_ptr->weights && mesh_ptr->weights_count > 0)
  {
    mesh.default_weights.resize(mesh_ptr->weights_count);
    for(uint32_t w = 0; w < mesh_ptr->weights_count; ++w) mesh.default_weights[w] = float(mesh_ptr->weights[w]);
  }
  mesh.morph_target_names.clear();
  if(mesh_ptr->ext.extras && mesh_ptr->ext.extras->type == TG3_VALUE_OBJECT)
  {
    const tg3_value* extras = mesh_ptr->ext.extras;
    for(uint32_t k = 0; k < extras->object_count; ++k)
    {
      const auto &kv = extras->object_data[k];
      if(kv.key.data && kv.key.len == 11 && !strncmp(kv.key.data, "targetNames", 11) && kv.value.type == TG3_VALUE_ARRAY)
      {
        mesh.morph_target_names.reserve(kv.value.array_count);
        for(uint32_t t = 0; t < kv.value.array_count; ++t)
        {
          const auto &elem = kv.value.array_data[t];
          if(elem.type == TG3_VALUE_STRING && elem.string_val.data)
            mesh.morph_target_names.emplace_back(elem.string_val.data, elem.string_val.len);
          else
            mesh.morph_target_names.emplace_back();
        }
        break;
      }
    }
  }
  mesh.aabb = AABB();

  for(uint32_t i_prim(0); i_prim != mesh_ptr->primitives_count; ++i_prim)
  {
    assemble_primitive(model, &mesh_ptr->primitives[i_prim], mesh.primitives[i_prim], mesh);

    mesh.aabb.merge_in(mesh.primitives[i_prim].aabb);
  }
  m_aabb.merge_in(mesh.aabb);
}

void GltfLoader::load_materials(const tg3_model* model)
{
  m_materials.reserve(model->materials_count);
  for(uint32_t i_mat(0); i_mat != model->materials_count; i_mat++)
  {
    auto material_ptr = &model->materials[i_mat];

    m_materials.emplace_back();
    auto &mat = m_materials.back();

    mat.mr_tex = material_ptr->pbr_metallic_roughness.metallic_roughness_texture.index >= 0
                   ? &m_textures[material_ptr->pbr_metallic_roughness.metallic_roughness_texture.index]
                   : nullptr;

    mat.base_color_tex =
      material_ptr->pbr_metallic_roughness.base_color_texture.index >= 0 ? &m_textures[material_ptr->pbr_metallic_roughness.base_color_texture.index] : nullptr;

    mat.normal_tex = material_ptr->normal_texture.index >= 0 ? &m_textures[material_ptr->normal_texture.index] : nullptr;

    mat.metallic = material_ptr->pbr_metallic_roughness.metallic_factor;
    mat.roughness = material_ptr->pbr_metallic_roughness.roughness_factor;
    mat.color = {material_ptr->pbr_metallic_roughness.base_color_factor[0], material_ptr->pbr_metallic_roughness.base_color_factor[1],
                 material_ptr->pbr_metallic_roughness.base_color_factor[2], material_ptr->pbr_metallic_roughness.base_color_factor[3]};

    if(material_ptr->alpha_mode.data == std::string_view("OPAQUE"))
    {
      mat.alpha_mode = Material::AlphaMode::OPAQUE;
      mat.alpha_cutoff = 0.0f;
    }
    else if(material_ptr->alpha_mode.data == std::string_view("MASK"))
    {
      mat.alpha_mode = Material::AlphaMode::MASK;
      mat.alpha_cutoff = material_ptr->alpha_cutoff;
    }
    else
    {
      mat.alpha_mode = Material::AlphaMode::BLEND;
      mat.alpha_cutoff = 0.0f;
    }
  }
}

void GltfLoader::load_texture(const tg3_texture* texture_ptr)
{
  m_textures.emplace_back();
  auto &texture = m_textures.back();

  auto source = texture_ptr->source;

  if(source < 0)
  {
    auto &ext = texture_ptr->ext;
    if(auto ext_iter = std::find_if(ext.extensions, ext.extensions + ext.extensions_count,
                                    [](const tg3_extension &in) { return in.name.data == std::string_view("KHR_texture_basisu"); });
       ext_iter != ext.extensions + ext.extensions_count)
    {
      auto &basisu_ext = ext_iter->value;
      if(auto val_iter = std::find_if(basisu_ext.object_data, basisu_ext.object_data + basisu_ext.object_count,
                                      [](const tg3_kv_pair &in) { return in.key.data == std::string_view("source"); });
         val_iter != basisu_ext.object_data + basisu_ext.object_count)
        source = val_iter->value.int_val;
    }
  }

  texture.img = &m_images[source];
  texture.sampler_idx = texture_ptr->sampler;
}

void GltfLoader::load_image(const tg3_model* model, const tg3_image* image_ptr, Image &image)
{
  auto &view = model->buffer_views[image_ptr->buffer_view];
  auto &buffer = model->buffers[view.buffer];

  const uint8_t* data_ptr;
  std::size_t data_len;

  if(image_ptr->buffer_view >= 0)
  {
    data_ptr = buffer.data.data + view.byte_offset;
    data_len = view.byte_length;
  }
  else
  {
    data_ptr = image_ptr->image.data;
    data_len = image_ptr->image.count;
  }

  if(image_ptr->mime_type.data == std::string_view("image/ktx2") || image_ptr->mime_type.data == std::string_view("image/ktx"))
  {
    ktxTexture* ktx_tex;
    check(ktxTexture_CreateFromMemory(data_ptr, data_len, 0, &ktx_tex) == KTX_SUCCESS);


    auto cid = ktx_tex->classId;
    if(cid == ktxTexture2_c)
    {
      auto ktx2_ptr = reinterpret_cast<ktxTexture2*>(ktx_tex);

      if(ktxTexture2_NeedsTranscoding(ktx2_ptr))
      {
        ktx_transcode_fmt_e transcode_fmt;
        switch(image.use)
        {
        case Image::Use::NORMAL: transcode_fmt = m_normal_transcode_format; break;
        default: transcode_fmt = m_color_texture_transcode_format;
        }
        ktxTexture2_TranscodeBasis(ktx2_ptr, transcode_fmt, 0);
      }
    }

    image.source_image = Image::KtxPtr(ktx_tex);

    image.w = ktx_tex->baseWidth;
    image.h = ktx_tex->baseHeight;
    image.miplevels = ktx_tex->numLevels;
  }
  else
  {
    int chans;

    Image::StbImage stb_image;

    stb_image.data.reset(stbi_load_from_memory(data_ptr, data_len, &image.w, &image.h, &chans, 4));

    if(!stb_image.data)
      throw std::runtime_error("Could not load gltf image");

    image.source_image = std::move(stb_image);
    image.miplevels = 1;
  }
}

void GltfLoader::assemble_primitive(const tg3_model* model, const tg3_primitive* prim_ptr, Primitive &prim, const Mesh &mesh)
{
  static_assert(sizeof(vec2) == 2 * sizeof(float));
  static_assert(sizeof(vec3) == 3 * sizeof(float));
  static_assert(sizeof(vec4) == 4 * sizeof(float));

  int32_t position(-1), normal(-1), texcoord(-1), tangent(-1), joints0(-1), weights0(-1);

  for(uint32_t i_att(0); i_att != prim_ptr->attributes_count; i_att++)
  {
    auto &att = prim_ptr->attributes[i_att];

    if(!strcmp(att.key.data, "POSITION"))
      position = att.value;
    else if(!strcmp(att.key.data, "NORMAL"))
    {
      normal = att.value;
    }
    else if(!strcmp(att.key.data, "TANGENT"))
    {
      tangent = att.value;
    }
    else if(!strcmp(att.key.data, "TEXCOORD_0"))
    {
      texcoord = att.value;
    }
    else if(!strcmp(att.key.data, "JOINTS_0"))
    {
      joints0 = att.value;
    }
    else if(!strcmp(att.key.data, "WEIGHTS_0"))
    {
      weights0 = att.value;
    }
  }

  if(position < 0)
    throw std::runtime_error("Could not assemble primitive, no POSITION attribute.");
  if(prim_ptr->material < 0)
    throw std::runtime_error("Missing material in gltf file");

  prim.geometry.clear();

  const auto &pos_acc = model->accessors[position];
  prim.geometry.positions().resize(pos_acc.count);
  load_attribute<float>(model, &pos_acc, reinterpret_cast<char*>(prim.geometry.positions().data()), sizeof(vec3));

  if(normal >= 0)
  {
    const auto &nrm_acc = model->accessors[normal];
    prim.geometry.normals().resize(nrm_acc.count);
    load_attribute<float>(model, &nrm_acc, reinterpret_cast<char*>(prim.geometry.normals().data()), sizeof(vec3));
  }

  if(tangent >= 0)
  {
    const auto &tan_acc = model->accessors[tangent];
    prim.geometry.tangents().resize(tan_acc.count);
    load_attribute<float>(model, &tan_acc, reinterpret_cast<char*>(prim.geometry.tangents().data()), sizeof(vec4));
  }

  if(texcoord >= 0)
  {
    const auto &uv_acc = model->accessors[texcoord];
    prim.geometry.uvs().resize(uv_acc.count);
    load_attribute<float>(model, &uv_acc, reinterpret_cast<char*>(prim.geometry.uvs().data()), sizeof(vec2));
  }

  if(joints0 >= 0 && weights0 >= 0)
  {
    const auto &j_acc = model->accessors[joints0];
    const auto &w_acc = model->accessors[weights0];
    const std::size_t vcount = prim.geometry.positions().size();
    if(j_acc.count == vcount && w_acc.count == vcount)
    {
      prim.geometry.skin_vertices().resize(vcount);
      load_attribute<uint32_t>(model, &j_acc, reinterpret_cast<char*>(prim.geometry.skin_vertices().data()), sizeof(SkinVertex));
      load_attribute<float>(model, &w_acc, reinterpret_cast<char*>(&prim.geometry.skin_vertices()[0].weights), sizeof(SkinVertex));
      for(auto &sv: prim.geometry.skin_vertices())
      {
        const float sum = sv.weights.x + sv.weights.y + sv.weights.z + sv.weights.w;
        if(sum > 0.0f)
        {
          const float inv = 1.0f / sum;
          sv.weights.x *= inv;
          sv.weights.y *= inv;
          sv.weights.z *= inv;
          sv.weights.w *= inv;
        }
      }
    }
  }

  if(prim_ptr->targets_count > 0 && prim_ptr->targets && prim_ptr->target_attribute_counts)
  {
    const std::size_t vcount = prim.geometry.positions().size();
    prim.geometry.morph_targets().resize(prim_ptr->targets_count);
    for(uint32_t t = 0; t < prim_ptr->targets_count; ++t)
    {
      auto &deltas = prim.geometry.morph_targets()[t];
      deltas.resize(vcount);
      const tg3_str_int_pair* t_attrs = prim_ptr->targets[t];
      const uint32_t t_attr_count = prim_ptr->target_attribute_counts[t];
      for(uint32_t a = 0; a < t_attr_count; ++a)
      {
        if(!t_attrs[a].key.data || t_attrs[a].value < 0)
          continue;
        const auto &acc = model->accessors[t_attrs[a].value];
        if(acc.count != vcount)
          continue;
        if(!strcmp(t_attrs[a].key.data, "POSITION"))
          load_attribute<float>(model, &acc, reinterpret_cast<char*>(&deltas[0].pos), sizeof(MorphDelta));
        else if(!strcmp(t_attrs[a].key.data, "NORMAL"))
          load_attribute<float>(model, &acc, reinterpret_cast<char*>(&deltas[0].normal), sizeof(MorphDelta));
        else if(!strcmp(t_attrs[a].key.data, "TANGENT"))
          load_attribute<float>(model, &acc, reinterpret_cast<char*>(&deltas[0].tangent), sizeof(MorphDelta));
      }
    }
  }

  if(prim_ptr->indices >= 0)
  {
    const auto &idx_acc = model->accessors[prim_ptr->indices];
    prim.geometry.indices().resize(idx_acc.count);
    load_attribute<uint32_t>(model, &idx_acc, reinterpret_cast<char*>(prim.geometry.indices().data()), 0);
  }

  prim.geometry.process(mesh.transform, mesh.normal_transform, m_process_config);

  prim.material_index = prim_ptr->material;
  prim.n_vertex = prim.geometry.vertex_count();
  prim.n_index = prim.geometry.index_count();
  prim.has_normal = prim.geometry.has_normals();
  prim.has_uv = prim.geometry.has_uvs();
  prim.has_tangent = prim.geometry.has_tangents();
  prim.has_skin = prim.geometry.has_skinning();
  prim.n_morph_targets = prim.geometry.morph_target_count();
  prim.aabb = prim.geometry.aabb();
}

void GltfLoader::load_skins(const tg3_model* model)
{
  m_skins.clear();
  m_skins.reserve(model->skins_count);
  for(uint32_t i = 0; i < model->skins_count; ++i)
  {
    const tg3_skin &src = model->skins[i];
    SkinDesc dst;
    if(src.name.data && src.name.len > 0)
      dst.name.assign(src.name.data, src.name.len);
    dst.skeleton = src.skeleton;
    dst.joints.resize(src.joints_count);
    for(uint32_t j = 0; j < src.joints_count; ++j) dst.joints[j] = uint32_t(src.joints[j]);

    if(src.inverse_bind_matrices >= 0 && uint32_t(src.inverse_bind_matrices) < model->accessors_count)
    {
      const auto &acc = model->accessors[src.inverse_bind_matrices];
      dst.inverse_bind_matrices.resize(acc.count, mat4::identity());
      load_attribute<float>(model, &acc, reinterpret_cast<char*>(dst.inverse_bind_matrices.data()), sizeof(mat4));
    }
    if(dst.inverse_bind_matrices.size() < dst.joints.size())
      dst.inverse_bind_matrices.resize(dst.joints.size(), mat4::identity());

    m_skins.push_back(std::move(dst));
  }
}

void GltfLoader::load_animations(const tg3_model* model)
{
  m_animations.clear();
  m_animations.reserve(model->animations_count);
  for(uint32_t i = 0; i < model->animations_count; ++i)
  {
    const tg3_animation &src = model->animations[i];
    AnimationClip clip;
    if(src.name.data && src.name.len > 0)
      clip.name.assign(src.name.data, src.name.len);

    // Determine output stride per sampler from channels referencing it
    std::vector<uint32_t> sampler_strides(src.samplers_count, 0);
    clip.channels.reserve(src.channels_count);
    for(uint32_t c = 0; c < src.channels_count; ++c)
    {
      const tg3_animation_channel &ch_src = src.channels[c];
      if(ch_src.sampler < 0 || uint32_t(ch_src.sampler) >= src.samplers_count || ch_src.target.node < 0)
        continue;

      AnimationChannel ch;
      ch.sampler_index = uint32_t(ch_src.sampler);
      ch.target_node = ch_src.target.node;
      if(ch_src.target.path.data)
      {
        if(!strncmp(ch_src.target.path.data, "translation", ch_src.target.path.len))
        {
          ch.path = AnimationChannel::Path::TRANSLATION;
          sampler_strides[ch.sampler_index] = 3;
        }
        else if(!strncmp(ch_src.target.path.data, "rotation", ch_src.target.path.len))
        {
          ch.path = AnimationChannel::Path::ROTATION;
          sampler_strides[ch.sampler_index] = 4;
        }
        else if(!strncmp(ch_src.target.path.data, "scale", ch_src.target.path.len))
        {
          ch.path = AnimationChannel::Path::SCALE;
          sampler_strides[ch.sampler_index] = 3;
        }
        else if(!strncmp(ch_src.target.path.data, "weights", ch_src.target.path.len))
        {
          ch.path = AnimationChannel::Path::WEIGHTS;
        }
        else
          continue;
      }
      else
        continue;

      clip.channels.push_back(ch);
    }

    clip.samplers.resize(src.samplers_count);
    for(uint32_t s = 0; s < src.samplers_count; ++s)
    {
      const tg3_animation_sampler &s_src = src.samplers[s];
      AnimationSampler &s_dst = clip.samplers[s];
      if(s_src.interpolation.data)
      {
        if(!strncmp(s_src.interpolation.data, "STEP", s_src.interpolation.len))
          s_dst.interpolation = AnimationSampler::Interpolation::STEP;
        else if(!strncmp(s_src.interpolation.data, "CUBICSPLINE", s_src.interpolation.len))
          s_dst.interpolation = AnimationSampler::Interpolation::CUBICSPLINE;
        else
          s_dst.interpolation = AnimationSampler::Interpolation::LINEAR;
      }

      if(s_src.input >= 0 && uint32_t(s_src.input) < model->accessors_count)
      {
        const auto &in_acc = model->accessors[s_src.input];
        s_dst.inputs.resize(in_acc.count);
        load_attribute<float>(model, &in_acc, reinterpret_cast<char*>(s_dst.inputs.data()), sizeof(float));
        if(!s_dst.inputs.empty())
          clip.duration = std::max(clip.duration, s_dst.inputs.back());
      }

      if(s_src.output >= 0 && uint32_t(s_src.output) < model->accessors_count)
      {
        const auto &out_acc = model->accessors[s_src.output];
        const uint32_t n_comp = uint32_t(tg3_num_components(out_acc.type));
        s_dst.outputs.resize(out_acc.count * n_comp);
        load_attribute<float>(model, &out_acc, reinterpret_cast<char*>(s_dst.outputs.data()), n_comp * sizeof(float));
        if(sampler_strides[s] != 0)
        {
          s_dst.value_stride = sampler_strides[s];
        }
        else if(!s_dst.inputs.empty())
        {
          const std::size_t mult = (s_dst.interpolation == AnimationSampler::Interpolation::CUBICSPLINE) ? 3 : 1;
          const std::size_t denom = s_dst.inputs.size() * mult;
          s_dst.value_stride = denom > 0 ? uint32_t(s_dst.outputs.size() / denom) : 0;
        }
      }
    }

    m_animations.push_back(std::move(clip));
  }
}

void GltfLoader::destroy()
{
  for(auto &img: m_images)
  {
    img.image.destroy_with([&](auto img) { vkDestroyImage(m_instance->device(), img, nullptr); });
    img.view.destroy_with([&](auto img_view) { vkDestroyImageView(m_instance->device(), img_view, nullptr); });

    m_instance->free(img.mem);
  }

  for(auto &samp: m_samplers)
  {
    samp.sampler.destroy_with([&](auto s) { vkDestroySampler(m_instance->device(), s, nullptr); });
  }

  m_buffer.destroy_with([&](auto buf) { vkDestroyBuffer(m_instance->device(), buf, nullptr); });
  m_instance->free(m_buffer_mem);

  m_meshes.clear();
  m_materials.clear();
  m_textures.clear();
  m_images.clear();
  m_nodes.clear();
  m_skins.clear();
  m_animations.clear();
  m_samplers.clear();
  m_lights.clear();
  m_collision_meshes.clear();
  m_cameras.clear();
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
}

void GltfLoader::upload(bool images_only)
{
  VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                       nullptr,
                       0,
                       VK_IMAGE_TYPE_2D,
                       VK_FORMAT_R8G8B8A8_SRGB,
                       {0, 0, 0},
                       1,
                       1,
                       VK_SAMPLE_COUNT_1_BIT,
                       VK_IMAGE_TILING_OPTIMAL,
                       VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_SHARING_MODE_EXCLUSIVE,
                       0,
                       nullptr,
                       VK_IMAGE_LAYOUT_UNDEFINED};

  VkImageViewCreateInfo iwi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, VK_NULL_HANDLE, VK_IMAGE_VIEW_TYPE_2D, ii.format, vkutil::components_id,
                            {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};

  VkDeviceSize staging_size(0);

  if((m_meshes.empty() || images_only) && m_images.empty())
    return;

  for(auto &img: m_images)
  {
    ii.extent = {uint32_t(img.w), uint32_t(img.h), 1};
    ii.format = img.format();

    if(img.use == Image::Use::NORMAL && (!img.is_ktx() || m_normal_transcode_format == KTX_TTF_RGBA32))
      ii.format = VK_FORMAT_R8G8_UNORM;

    ii.mipLevels = img.miplevels;

    staging_size += img.size();

    vk_check(vkCreateImage(m_instance->device(), &ii, nullptr, &img.image));

    img.mem = m_instance->allocate_bind(img.image, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    iwi.image = img.image;
    iwi.format = ii.format;
    iwi.subresourceRange.levelCount = ii.mipLevels;
    vk_check(vkCreateImageView(m_instance->device(), &iwi, nullptr, &img.view));
  }

  if(!images_only)
  {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                          nullptr,
                          0,
                          m_primitive_data_size,
                          VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                          VK_SHARING_MODE_EXCLUSIVE,
                          0,
                          nullptr};

    vk_check(vkCreateBuffer(m_instance->device(), &bi, nullptr, &m_buffer));

    m_buffer_mem = m_instance->allocate_bind(m_buffer, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_storage_buffer_alignment_mask + 1);

    if(!m_buffer_mem.visible())
      staging_size += m_primitive_data_size;
    else
    { // Direct upload
      auto data_ptr = m_instance->map(m_buffer_mem);

      memcpy(data_ptr, m_primitive_data.get(), m_primitive_data_size);

      m_instance->flush(m_buffer_mem);
      m_instance->unmap(m_buffer_mem);
    }
  }

  Buffer staging_buffer(*m_instance, staging_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
  VkDeviceSize data_ofs = 0;
  auto data_ptr = staging_buffer.map();

  CommandPool upload_pool(*m_instance, m_instance->transfer_queue_index(), VK_COMMAND_POOL_CREATE_TRANSIENT_BIT);
  CommandBuffer cmd_buf(*m_instance, upload_pool);
  cmd_buf.begin_primary();

  std::vector<VkImageMemoryBarrier2> barriers(m_images.size() * 2);
  auto barrier_iter_pre_copy(barriers.begin()), barrier_iter_post_copy(barriers.begin() + m_images.size());

  for(auto &img: m_images)
  {
    *barrier_iter_pre_copy = VkImageMemoryBarrier2{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                   nullptr,
                                                   VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
                                                   0,
                                                   VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                                   VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                                   VK_IMAGE_LAYOUT_UNDEFINED,
                                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                                   VK_QUEUE_FAMILY_IGNORED,
                                                   VK_QUEUE_FAMILY_IGNORED,
                                                   img.image,
                                                   {VK_IMAGE_ASPECT_COLOR_BIT, 0, img.miplevels, 0, 1}};

    *barrier_iter_post_copy = VkImageMemoryBarrier2{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                    nullptr,
                                                    VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                                    VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                                    VK_QUEUE_FAMILY_IGNORED,
                                                    VK_QUEUE_FAMILY_IGNORED,
                                                    img.image,
                                                    {VK_IMAGE_ASPECT_COLOR_BIT, 0, img.miplevels, 0, 1}};

    barrier_iter_pre_copy++;
    barrier_iter_post_copy++;
  }

  VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, uint32_t(m_images.size()), barriers.data()};

  cmd_buf.cmd(vkCmdPipelineBarrier2, &di);

  for(auto &img: m_images)
  {

    std::vector<VkBufferImageCopy> cpies;
    cpies.reserve(img.miplevels);

    auto img_dat = img.data_ptr();

    if(img.use == Image::Use::NORMAL && (!img.is_ktx() || m_normal_transcode_format == KTX_TTF_RGBA32))
    {
      auto dst = data_ptr + data_ofs;
      for(auto iter = img_dat, end = img_dat + img.w * img.h * 4; iter != end; iter += 4, dst += 2)
      {
        dst[0] = iter[0];
        dst[1] = iter[1];
      }
    }
    else
      memcpy(data_ptr + data_ofs, img_dat, img.size());

    for(uint32_t miplev(0); miplev != img.miplevels; ++miplev)
    {
      auto ofs = img.level_ofs(miplev);

      cpies.emplace_back(data_ofs + ofs, 0, 0, VkImageSubresourceLayers{VK_IMAGE_ASPECT_COLOR_BIT, miplev, 0, 1}, VkOffset3D{0, 0, 0},
                         VkExtent3D{std::max<uint32_t>(img.w >> miplev, 1), std::max<uint32_t>(img.h >> miplev, 1), 1});
    }


    cmd_buf.cmd(vkCmdCopyBufferToImage, staging_buffer.buffer(), img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, cpies.size(), cpies.data());
    data_ofs += img.size();
  }

  if(!images_only)
  {
    if(!m_buffer_mem.visible())
    {
      memcpy(data_ptr + data_ofs, m_primitive_data.get(), m_primitive_data_size);

      VkBufferCopy bc{data_ofs, 0, m_primitive_data_size};

      cmd_buf.cmd(vkCmdCopyBuffer, staging_buffer.buffer(), m_buffer, 1, &bc);
    }
  }

  staging_buffer.flush_unmap();

  di.pImageMemoryBarriers = barriers.data() + m_images.size();
  cmd_buf.cmd(vkCmdPipelineBarrier2, &di);

  cmd_buf.end();

  m_instance->quick_submit(cmd_buf.cmd_buf(), m_instance->transfer_queue());
}

void GltfLoader::write_texture_set(VkDescriptorSet ds, uint32_t binding)
{
  if(m_images.empty())
    return;

  std::vector<VkDescriptorImageInfo> images(m_images.size());

  std::transform(m_images.begin(), m_images.end(), images.begin(),
                 [](const Image &img) -> VkDescriptorImageInfo { return {VK_NULL_HANDLE, img.view, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}; });

  VkWriteDescriptorSet wds{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr,       ds,      binding, 0, uint32_t(images.size()),
                           VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,       images.data(), nullptr, nullptr};

  vkUpdateDescriptorSets(m_instance->device(), 1, &wds, 0, nullptr);
}

void GltfLoader::write_samplers_set(VkDescriptorSet ds, uint32_t binding)
{
  if(m_samplers.empty())
    return;

  std::vector<VkDescriptorImageInfo> samplers(m_samplers.size());

  std::transform(m_samplers.begin(), m_samplers.end(), samplers.begin(),
                 [](const Sampler &samp) -> VkDescriptorImageInfo { return {samp.sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL}; });

  VkWriteDescriptorSet wds{
    VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, binding, 0, uint32_t(samplers.size()), VK_DESCRIPTOR_TYPE_SAMPLER, samplers.data(), nullptr, nullptr};

  vkUpdateDescriptorSets(m_instance->device(), 1, &wds, 0, nullptr);
}

SceneStats GltfLoader::scene_stats()
{
  SceneStats res{0, 0};

  for(auto &mesh: m_meshes)
    for(auto &prim: mesh.primitives)
    {
      res.n_vertex += prim.n_vertex;
      res.n_index += prim.n_index;
    }

  return res;
}

void GltfLoader::export_vertices_indexes(char* dst_vertex, char* dst_index, char* dst_attributes)
{
  using Math::vec3;
  vec3* vec3_dst = reinterpret_cast<vec3*>(dst_vertex);
  uint32_t* idx_dst = reinterpret_cast<uint32_t*>(dst_index);
  VertexAttributes* att_dst = reinterpret_cast<VertexAttributes*>(dst_attributes);

  for(const auto &mesh: m_meshes)
    for(const auto &prim: mesh.primitives)
    {
      prim.geometry.export_indices(idx_dst, static_cast<uint32_t>(prim.first_vertex));
      idx_dst += prim.n_index;

      prim.geometry.export_positions(vec3_dst);
      vec3_dst += prim.n_vertex;

      if(dst_attributes)
      {
        prim.geometry.export_vertex_attributes(att_dst);
        att_dst += prim.n_vertex;
      }
    }
}

void GltfLoader::export_attributes(char* data)
{
  VertexAttributes* att_dst = reinterpret_cast<VertexAttributes*>(data);

  for(const auto &mesh: m_meshes)
    for(const auto &prim: mesh.primitives)
    {
      prim.geometry.export_vertex_attributes(att_dst);
      att_dst += prim.n_vertex;
    }
}

void GltfLoader::export_indexes(char* data)
{
  uint32_t* idx_dst = reinterpret_cast<uint32_t*>(data);

  for(const auto &mesh: m_meshes)
    for(const auto &prim: mesh.primitives)
    {
      prim.geometry.export_indices(idx_dst, static_cast<uint32_t>(prim.first_vertex));
      idx_dst += prim.n_index;
    }
}

void GltfLoader::export_materials(char* materials)
{
  MaterialData* material_ptr = reinterpret_cast<MaterialData*>(materials);

  for(const auto &material: m_materials)
  {
    *material_ptr = {material.color,
                     material.normal_tex ? int32_t(material.normal_tex->img->set_index) : -1,
                     material.base_color_tex ? int32_t(material.base_color_tex->img->set_index) : -1,
                     material.mr_tex ? int32_t(material.mr_tex->img->set_index) : -1,
                     material.normal_tex ? material.normal_tex->sampler_idx : -1,
                     material.base_color_tex ? material.base_color_tex->sampler_idx : -1,
                     material.mr_tex ? material.mr_tex->sampler_idx : -1,
                     material.metallic,
                     material.roughness,
                     static_cast<uint32_t>(material.alpha_mode),
                     material.alpha_cutoff};
    material_ptr++;
  }
}

#ifdef VROUM3D_ENABLE_RAYTRACING
void GltfLoader::export_primitives(std::vector<Raytracing::SimpleTriangleAccelerationStructure::Mesh> &meshes, char* data_out, VkDeviceAddress base_dev_address)
{
  using Math::vec3;

  uint32_t n_prim(0);
  for(auto &elem: m_meshes) n_prim += elem.primitives.size();

  meshes.resize(n_prim);

  auto mesh_iter = meshes.begin();

  constexpr std::size_t c_as_vert_size = sizeof(vec3);

  for(const auto &mesh: m_meshes)
    for(const auto &prim: mesh.primitives)
    {
      vec3* vec3_dst = reinterpret_cast<vec3*>(data_out);
      uint32_t* idx_dst = reinterpret_cast<uint32_t*>(data_out + prim.n_vertex * c_as_vert_size);

      prim.geometry.export_positions(vec3_dst);
      prim.geometry.export_indices(idx_dst, 0);

      *(mesh_iter++) = {prim.n_vertex, prim.n_index, base_dev_address, base_dev_address + prim.n_vertex * c_as_vert_size};

      base_dev_address += prim.n_vertex * c_as_vert_size + prim.n_index * c_index_size;
      data_out += prim.n_vertex * c_as_vert_size + prim.n_index * c_index_size;
    }
}
#endif

void GltfLoader::export_primitive_infos(char* data)
{
  PrimitiveInfo* out_iter = reinterpret_cast<PrimitiveInfo*>(data);

  uint32_t idx_ofs(0);

  for(auto &mesh: m_meshes)
    for(auto &prim: mesh.primitives)
    {
      *out_iter = {idx_ofs, prim.material_index};

      idx_ofs += prim.n_index / 3;
      ++out_iter;
    }
}

void GltfLoader::load_samplers(const tg3_model* model)
{
  m_samplers.resize(model->samplers_count);

  auto cvrt_filter = [](auto filt) -> VkFilter {
    switch(filt)
    {
    case TG3_TEXTURE_FILTER_LINEAR:
    default: return VK_FILTER_LINEAR;
    case TG3_TEXTURE_FILTER_NEAREST: return VK_FILTER_NEAREST;
    }
  };

  auto cvrt_address = [](auto addr) -> VkSamplerAddressMode {
    switch(addr)
    {
    case TG3_TEXTURE_WRAP_REPEAT:
    default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case TG3_TEXTURE_WRAP_CLAMP_TO_EDGE: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case TG3_TEXTURE_WRAP_MIRRORED_REPEAT: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    };
  };

  auto samp_out_iter = m_samplers.begin();

  for(auto samp_iter = model->samplers, end = model->samplers + model->samplers_count; samp_iter != end; ++samp_iter)
  {
    auto &samp = *samp_iter;

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                            nullptr,
                            0,
                            cvrt_filter(samp.mag_filter),
                            cvrt_filter(samp.min_filter),
                            VK_SAMPLER_MIPMAP_MODE_LINEAR,
                            cvrt_address(samp.wrap_s),
                            cvrt_address(samp.wrap_t),
                            VK_SAMPLER_ADDRESS_MODE_REPEAT,
                            0,
                            VK_FALSE,
                            0,
                            VK_FALSE,
                            VK_COMPARE_OP_ALWAYS,
                            0.0f,
                            VK_LOD_CLAMP_NONE,
                            VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,
                            VK_FALSE};

    vk_check(vkCreateSampler(m_instance->device(), &sci, nullptr, &samp_out_iter->sampler));
    samp_out_iter++;
  }
}

void GltfLoader::pack_primitive_data()
{
  std::size_t n_vertices(0), n_indexes(0), n_primitives(0);
  std::size_t n_clusters(0), n_cluster_indexes(0);
  std::size_t n_skin_vertices(0), n_morph_deltas(0);

  for(auto &mesh: m_meshes)
  {
    for(auto &prim: mesh.primitives)
    {
      prim.n_vertex = prim.geometry.vertex_count();
      prim.n_index = prim.geometry.index_count();
      prim.first_vertex = n_vertices;
      prim.first_index = n_indexes;
      prim.prim_index = static_cast<uint32_t>(n_primitives++);
      prim.has_skin = prim.geometry.has_skinning();
      prim.n_morph_targets = prim.geometry.morph_target_count();

      if(prim.has_skin)
      {
        prim.skin_vertex_offset = static_cast<uint32_t>(n_skin_vertices);
        n_skin_vertices += prim.n_vertex;
      }
      if(prim.n_morph_targets > 0)
      {
        prim.morph_delta_offset = static_cast<uint32_t>(n_morph_deltas);
        n_morph_deltas += std::size_t(prim.n_morph_targets) * prim.n_vertex;
      }

      n_vertices += prim.n_vertex;
      n_indexes += prim.n_index;
      n_clusters += prim.geometry.cluster_count();
      n_cluster_indexes += prim.geometry.cluster_index_count();
    }
  }

  m_n_clusters = static_cast<uint32_t>(n_clusters);
  m_n_cluster_indices = static_cast<uint32_t>(n_cluster_indexes);
  m_n_skin_vertices = static_cast<uint32_t>(n_skin_vertices);
  m_n_morph_deltas = static_cast<uint32_t>(n_morph_deltas);

  m_material_offset = align_storage_size(n_primitives * c_instance_size);
  m_vertex_offset = align_storage_size(m_material_offset + m_materials.size() * c_material_size);
  m_index_offset = align_storage_size(m_vertex_offset + n_vertices * c_vertex_size);
  m_cluster_index_offset = align_storage_size(m_index_offset + n_indexes * c_index_size);
  m_cluster_offset = align_storage_size(m_cluster_index_offset + n_cluster_indexes * c_index_size);
  m_skin_offset = align_storage_size(m_cluster_offset + n_clusters * sizeof(GpuCluster));
  m_morph_offset = align_storage_size(m_skin_offset + n_skin_vertices * sizeof(SkinVertex));

  m_primitive_data_size = m_morph_offset + n_morph_deltas * sizeof(MorphDelta);

  m_primitive_data = std::make_unique<char[]>(m_primitive_data_size);

  export_materials(m_primitive_data.get() + m_material_offset);

  uint32_t cluster_cursor = 0;
  uint32_t cluster_idx_cursor = 0;

  for(const auto &mesh: m_meshes)
  {
    for(const auto &prim: mesh.primitives)
    {
      InstanceData &out_inst_data = *reinterpret_cast<InstanceData*>(m_primitive_data.get() + c_instance_size * prim.prim_index);
      out_inst_data.transform = mesh.transform;
      out_inst_data.normal_transform = mesh.normal_transform;
      out_inst_data.material_index = prim.material_index;

      auto* vertex_out = reinterpret_cast<Vertex*>(m_primitive_data.get() + m_vertex_offset + prim.first_vertex * c_vertex_size);
      auto* index_out = reinterpret_cast<index_t*>(m_primitive_data.get() + m_index_offset + prim.first_index * c_index_size);

      prim.geometry.pack_interleaved_vertices(vertex_out);
      prim.geometry.export_indices(index_out, 0);

      if(prim.has_skin)
      {
        auto* skin_out = reinterpret_cast<SkinVertex*>(m_primitive_data.get() + m_skin_offset + prim.skin_vertex_offset * sizeof(SkinVertex));
        prim.geometry.export_skin_vertices(skin_out);
      }

      if(prim.n_morph_targets > 0)
      {
        auto* morph_out = reinterpret_cast<MorphDelta*>(m_primitive_data.get() + m_morph_offset + prim.morph_delta_offset * sizeof(MorphDelta));
        prim.geometry.export_morph_deltas(morph_out);
      }

      if(prim.geometry.cluster_count() > 0)
      {
        auto* cluster_idx_out = reinterpret_cast<index_t*>(m_primitive_data.get() + m_cluster_index_offset + cluster_idx_cursor * c_index_size);
        auto* cluster_out = reinterpret_cast<GpuCluster*>(m_primitive_data.get() + m_cluster_offset + cluster_cursor * sizeof(GpuCluster));

        prim.geometry.export_cluster_indices(cluster_idx_out);
        prim.geometry.export_gpu_clusters(cluster_out, cluster_idx_cursor, static_cast<uint32_t>(prim.first_vertex), prim.prim_index,
                                          static_cast<uint32_t>(m_materials[prim.material_index].alpha_mode), cluster_cursor);

        cluster_idx_cursor += prim.geometry.cluster_index_count();
        cluster_cursor += prim.geometry.cluster_count();
      }
    }
  }
}

void GltfLoader::write_storage_set(VkDescriptorSet set)
{

  using namespace UpdateDescriptorSet;

  update_descriptor_sets(m_instance->device(), WriteBuffers<>({set, 0, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_buffer, 0, VK_WHOLE_SIZE}}),
                         WriteBuffers<>({set, 1, 0}, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, {{m_buffer, m_material_offset, VK_WHOLE_SIZE}}));
}

void GltfLoader::choose_texture_transcode_format()
{
  VkFormatProperties fp;
  auto check_format_support = [&](VkFormat f) {
    vkGetPhysicalDeviceFormatProperties(m_instance->pdev(), f, &fp);
    return fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
  };


  if(check_format_support(VK_FORMAT_ASTC_4x4_SRGB_BLOCK))
  {
    m_color_texture_transcode_format = KTX_TTF_ASTC_4x4_RGBA;
  }
  else if(check_format_support(VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK) && check_format_support(VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK))
    m_color_texture_transcode_format = KTX_TTF_ETC;
  else if(check_format_support(VK_FORMAT_BC7_SRGB_BLOCK))
    m_color_texture_transcode_format = KTX_TTF_BC7_RGBA;
  else if(check_format_support(VK_FORMAT_BC3_SRGB_BLOCK))
    m_color_texture_transcode_format = KTX_TTF_BC3_RGBA;
  else
    m_color_texture_transcode_format = KTX_TTF_RGBA32;

  if(check_format_support(VK_FORMAT_BC5_UNORM_BLOCK))
    m_normal_transcode_format = KTX_TTF_BC5_RG;
  else if(check_format_support(VK_FORMAT_ASTC_4x4_UNORM_BLOCK))
    m_normal_transcode_format = KTX_TTF_ASTC_4x4_RGBA;
  else if(check_format_support(VK_FORMAT_EAC_R11G11_UNORM_BLOCK))
    m_normal_transcode_format = KTX_TTF_ETC2_EAC_RG11;
  else
    m_normal_transcode_format = KTX_TTF_RGBA32;
}

void GltfLoader::find_image_uses(const tg3_model* model)
{
  auto reg_use = [&](int32_t tex_id, Image::Use use) {
    if(tex_id < 0)
      return;
    auto &tex = m_textures[tex_id];

    if(!tex.img)
      return;
    auto &img = *tex.img;
    img.use = use;
  };

  for(uint32_t i_mat(0); i_mat != model->materials_count; i_mat++)
  {
    auto &mat = model->materials[i_mat];

    reg_use(mat.normal_texture.index, Image::Use::NORMAL);
    reg_use(mat.pbr_metallic_roughness.base_color_texture.index, Image::Use::COLOR);
    reg_use(mat.pbr_metallic_roughness.metallic_roughness_texture.index, Image::Use::METALLIC_ROUGHNESS);
  }
}
