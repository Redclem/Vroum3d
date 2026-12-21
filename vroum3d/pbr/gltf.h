#ifndef VROUM3D_PBR_VROUM3D_PBR_GLTF_LOADER_HPP_INCLUDED
#define VROUM3D_PBR_VROUM3D_PBR_GLTF_LOADER_HPP_INCLUDED

#include "../collision/shapes.h"
#include "../math/camera.hpp"
#include "../math/vec.hpp"
#ifdef VROUM3D_ENABLE_RAYTRACING
#include "../raytracing/acceleration_structure.h"
#endif
#include "../utility.h"
#include "../volk_wrapper.h"
#include "animation.h"
#include "geometry_processor.h"
#include "geometry_types.hpp"
#include "gltf_pipeline.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <stb_image.h>
#include <stdexcept>
#include <string>
#include <tiny_gltf_v3.h>
#include <type_traits>
#include <variant>
#include <vector>

namespace Vroum3d::Pbr
{

#include <ktx.h>
#include <ktxvulkan.h>

class ModelAsset;

class GltfLoader : public NonCopyable {

public:
  using vec3 = Math::vec3;
  using vec4 = Math::vec4;
  using vec2 = Math::vec2;
  using mat3 = Math::mat3;
  using mat4 = Math::mat4;

  using AABB = Math::AABB;

  using Vertex = GltfPipeline::Vertex;


  using index_t = GltfPipeline::index_t;

  using dmat4 = Math::mat<double, 4>;
  using dmat3 = Math::mat<double, 3>;

  struct Image
  {
    struct StbDel
    {
      void operator()(stbi_uc* ptr) const { stbi_image_free(ptr); }
    };

    struct KtxDel
    {
      void operator()(ktxTexture* ptr) const { ktxTexture_Destroy(ptr); }
    };

    using KtxPtr = std::unique_ptr<ktxTexture, KtxDel>;

    struct StbImage
    {
      std::unique_ptr<stbi_uc, StbDel> data;
    };

    std::variant<StbImage, KtxPtr> source_image = StbImage{nullptr};

    VkFormat format()
    {
      struct GetImageFormat
      {
        bool is_srgb;

        VkFormat operator()(const StbImage &) const { return is_srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM; }

        VkFormat operator()(const KtxPtr &p) const { return ktxTexture_GetVkFormat(p.get()); }
      };

      return std::visit(GetImageFormat(use == Use::COLOR), source_image);
    }

    VkDeviceSize size()
    {
      struct GetImageSize
      {
        uint32_t w, h;

        VkDeviceSize operator()(const StbImage &) const { return w * h * 4; }

        VkDeviceSize operator()(const KtxPtr &p) const { return ktxTexture_GetDataSizeUncompressed(p.get()); }
      };

      return std::visit(GetImageSize(w, h), source_image);
    }

    unsigned char* data_ptr()
    {
      struct GetData
      {
        unsigned char* operator()(const StbImage &i) const { return i.data.get(); }

        unsigned char* operator()(const KtxPtr &p) const { return ktxTexture_GetData(p.get()); }
      };

      return std::visit(GetData(), source_image);
    }

    std::size_t level_ofs(uint32_t level = 0)
    {
      struct GetOffset
      {
        uint32_t level;

        std::size_t operator()(const StbImage &) const { return 0; }

        std::size_t operator()(const KtxPtr &p) const
        {
          ktx_size_t ofs;
          check(ktxTexture_GetImageOffset(p.get(), level, 0, 0, &ofs) == KTX_SUCCESS);
          return ofs;
        }
      };

      return std::visit(GetOffset(level), source_image);
    }

    bool is_ktx() { return std::holds_alternative<KtxPtr>(source_image); }

    VkHandle<VkImage> image;
    VkHandle<VkImageView> view;
    Core::Allocator::OwnedMemory mem;
    uint32_t set_index;

    int w, h;
    uint32_t miplevels;

    enum class Use
    {
      COLOR,
      METALLIC_ROUGHNESS,
      NORMAL
    } use;
  };

  struct Texture
  {
    Image* img;
    int32_t sampler_idx;
  };

  struct Material
  {
    Texture *mr_tex, *base_color_tex, *normal_tex;
    float metallic, roughness;
    Vroum3d::Math::vec4 color;

    enum class AlphaMode : uint32_t
    {
      OPAQUE = 0,
      MASK = 1,
      BLEND = 2,
    } alpha_mode;
    float alpha_cutoff;
  };

  struct Primitive
  {
    VkDeviceSize first_index = 0, first_vertex = 0;
    uint32_t n_index = 0, n_vertex = 0, material_index = 0, prim_index = 0;

    AABB aabb;

    bool has_normal = false;
    bool has_uv = false;
    bool has_tangent = false;
    bool has_skin = false;
    uint32_t skin_vertex_offset = 0;
    uint32_t n_morph_targets = 0;
    uint32_t morph_delta_offset = 0;

    GeometryProcessor geometry;

    static constexpr auto c_index_type = GltfPipeline::c_index_type;
  };

  struct Mesh
  {
    std::string name;
    std::vector<Primitive> primitives;
    std::vector<float> default_weights;
    std::vector<std::string> morph_target_names;
    mat4 transform = mat4::identity();
    mat3 normal_transform = mat3::identity();
    AABB aabb;
  };

  struct Sampler
  {
    VkHandle<VkSampler> sampler;
  };

  struct Node
  {
    std::string name;
    dmat4 matrix;
    dmat3 normal_matrix;
    mat4 local_matrix = mat4::identity();
    mat3 local_normal_matrix = mat3::identity();
    vec3 translation{0.0f, 0.0f, 0.0f};
    vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
    vec3 scale{1.0f, 1.0f, 1.0f};
    int32_t parent = -1;
    int32_t mesh_index = -1;
    int32_t skin_index = -1;
    bool has_matrix = false;
    bool collision_only = false;
    std::vector<float> weights;
    std::vector<uint32_t> children;
  };

  struct CollisionMesh
  {
    std::string name;
    std::vector<Collision::Triangle> triangles;
  };

  GltfLoader(Core::Instance &instance, bool apply_transforms = true) : m_instance(&instance)
  {
    m_process_config.apply_transforms = apply_transforms;

    {
      VkPhysicalDeviceProperties props;

      vkGetPhysicalDeviceProperties(m_instance->pdev(), &props);
      m_storage_buffer_alignment_mask = props.limits.minStorageBufferOffsetAlignment - 1;
    }

    choose_texture_transcode_format();
  }

  ~GltfLoader() { destroy(); }

  using InstanceData = GltfPipeline::InstanceData;

  using MaterialData = GltfPipeline::MaterialData;

  static constexpr std::size_t c_vertex_size = GltfPipeline::c_vertex_size;
  static constexpr std::size_t c_index_size = GltfPipeline::c_index_size;
  static constexpr std::size_t c_instance_size = 128;
  static constexpr std::size_t c_material_size = sizeof(MaterialData);

  static_assert(sizeof(InstanceData) <= c_instance_size);

  struct CameraInfo
  {
    vec3 position{0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float yfov = 0.0f;  // radians; 0 if unspecified/orthographic
    float znear = 0.0f; // 0 if unspecified
    float zfar = 0.0f;  // 0 if unspecified
    bool valid = false;

  /** @brief Convert this parsed glTF camera into a PerspectiveCamera using horizontal FOV for @p aspect. */
    Math::PerspectiveCamera to_camera(float aspect = 1.0f) const
    {
      const float fov_x =
        yfov > 0.0f ? 2.0f * std::atan(std::tan(yfov * 0.5f) * (aspect > 0.0f ? aspect : 1.0f)) : Math::PerspectiveCamera::c_default_fov_x;
      return {position, yaw, pitch, fov_x, znear, zfar, aspect};
    }
  };

  /** @brief Parse node hierarchy, local transforms, skin references, and default node morph weights. */
  void load_nodes(const tg3_model* model);

  /** @brief Extract raw collision triangles for nodes whose name starts with "COL_". */
  void extract_collision_meshes(const tg3_model* model);

  /** @brief Parse skeletal skin definitions (joints and inverse bind matrices). */
  void load_skins(const tg3_model* model);

  /** @brief Parse keyframe animation clips (samplers and channels). */
  void load_animations(const tg3_model* model);

  /** @brief Parse a glTF/GLB file, process all meshes/materials/textures, and pack CPU geometry buffers. */
  void load_meshes(const char* file_pth);

  /** @brief Load only node transforms, KHR_lights_punctual lights, and cameras without processing meshes or textures. */
  void load_scene_info(const char* file_pth);

  /** @brief Parse PBR metallic-roughness materials and alpha modes. */
  void load_materials(const tg3_model* model);

  /** @brief Load and process all primitives of a single glTF mesh. */
  void load_mesh(const tg3_model* model, const tg3_mesh* mesh_ptr, Mesh &mesh);

  /** @brief Register a glTF texture entry linking an image and sampler. */
  void load_texture(const tg3_texture* texture_ptr);

  /** @brief Decode or transcode (KTX2/BasisU or STB) a glTF image into CPU memory. */
  void load_image(const tg3_model* model, const tg3_image* image_ptr, Image &img);

  /** @brief Create Vulkan samplers for all glTF sampler descriptors. */
  void load_samplers(const tg3_model* model);

  /** @brief Determine color vs. linear/normal usage for each image before decoding. */
  void find_image_uses(const tg3_model* model);

  /** @brief Extract attributes, skinning, and morph targets for a primitive and run GeometryProcessor. */
  void assemble_primitive(const tg3_model* model, const tg3_primitive* prim, Primitive &dst, const Mesh &mesh);

  /** @brief Return the total number of primitives across all loaded meshes. */
  std::size_t n_prims()
  {
    std::size_t result(0);
    for(auto &mesh: m_meshes) result += mesh.primitives.size();
    return result;
  }

  template<typename OutType>
  struct PostConvDefault
  {
    void operator()(char* out, uint32_t comp, auto value) { reinterpret_cast<OutType*>(out)[comp] = value; }
  };

  /**
   * @brief Decode a glTF accessor (including sparse accessors) into @p out.
   * @tparam OutType Destination scalar type (float, uint32_t, etc.).
   * @param mdl Source tinygltf model.
   * @param acc Accessor to read (may have buffer_view == -1 if sparse).
   * @param out Destination buffer pointer.
   * @param out_stride Byte stride between output elements (0 = tightly packed).
   * @param postconv Per-component callback writing converted values into @p out.
   */
  template<typename OutType, typename PostConvert = PostConvDefault<OutType>>
  static void load_attribute(const tg3_model* mdl, const tg3_accessor* acc, char* out, std::size_t out_stride, PostConvert &&postconv = PostConvDefault<OutType>());

  /** @brief Destroy all owned Vulkan buffers, images, samplers, and CPU staging data. */
  void destroy();

  /** @brief Upload packed geometry buffers and decoded images to GPU memory on the transfer queue. */
  void upload(bool images_only = false);

  /** @brief Transfer uploaded GPU resources and scene metadata into a standalone ModelAsset, resetting this loader. */
  ModelAsset release_to_model_asset();

  /** @brief Write all uploaded image views to descriptor set @p ds at @p binding. */
  void write_texture_set(VkDescriptorSet ds, uint32_t binding);

  /** @brief Write all created samplers to descriptor set @p ds at @p binding. */
  void write_samplers_set(VkDescriptorSet ds, uint32_t binding);

  /** @brief Write primitive storage buffer bindings to descriptor set @p ds. */
  void write_storage_set(VkDescriptorSet ds);

  const auto &meshes() { return m_meshes; }

  const auto &buffer() const { return m_buffer; }

  auto n_materials() const { return m_materials.size(); }

  const AABB &aabb() const { return m_aabb; }

  SceneStats scene_stats();

  void export_vertices_indexes(char* dst_vertex, char* dst_index, char* dst_attributes = nullptr);

  void export_materials(char* materials);

#ifdef VROUM3D_ENABLE_RAYTRACING
  void export_primitives(std::vector<Raytracing::SimpleTriangleAccelerationStructure::Mesh> &meshes, char* data_out, VkDeviceAddress base_dev_address);
#endif

  void export_indexes(char* data);
  void export_attributes(char* data);

  void export_primitive_infos(char* data);

  auto n_sampler() const { return m_samplers.size(); }

  auto n_images() const { return m_images.size(); }

  const VkDeviceSize &vertex_offset() const { return m_vertex_offset; }

  const VkDeviceSize &index_offset() const { return m_index_offset; }

  const VkDeviceSize &cluster_index_offset() const { return m_cluster_index_offset; }

  const VkDeviceSize &cluster_offset() const { return m_cluster_offset; }

  uint32_t n_clusters() const { return m_n_clusters; }

  uint32_t n_cluster_indices() const { return m_n_cluster_indices; }

  /** @brief Pack materials, vertices, indices, clusters, skinning, and morph deltas into a single staging buffer. */
  void pack_primitive_data();

  /** @brief Return parsed material metadata at @p idx. */
  const auto &material(uint32_t idx) const { return m_materials[idx]; }

  /** @brief Round @p size up to the device's minStorageBufferOffsetAlignment. */
  VkDeviceSize align_storage_size(VkDeviceSize size) { return (size + m_storage_buffer_alignment_mask) & ~m_storage_buffer_alignment_mask; }

  /** @brief Select optimal GPU transcode formats for color and normal KTX2 textures. */
  void choose_texture_transcode_format();

  /** @brief Set whether node transforms are baked into geometry during processing. */
  void set_apply_transforms(bool at) { m_process_config.apply_transforms = at; }

  /** @brief Set geometry processing configuration (meshlets, LoDs, tangents, etc.). */
  void set_process_config(const GeometryProcessConfig &config) { m_process_config = config; }

  /** @brief Return the current geometry processing configuration. */
  const GeometryProcessConfig &process_config() const { return m_process_config; }

  /** @brief Return true if any KHR_lights_punctual lights were extracted. */
  bool has_lights() const { return !m_lights.empty(); }

  /** @brief Return the extracted lights. */
  const std::vector<GltfPipeline::Light> &lights() const { return m_lights; }

  /** @brief Return true if any cameras were extracted. */
  bool has_camera() const { return !m_cameras.empty(); }

  /** @brief Return all extracted cameras. */
  const std::vector<CameraInfo> &cameras() const { return m_cameras; }

  /** @brief Return the extracted camera at @p idx. */
  const CameraInfo &camera(std::size_t idx = 0) const { return m_cameras.at(idx); }

private:
  /** @brief Parse a .gltf or .glb file into a tinygltf v3 @p model. */
  static void parse_model(const char* file_pth, tg3_model &model);

  /** @brief Extract KHR_lights_punctual lights and perspective cameras from @p model. */
  void extract_lights_and_cameras(const tg3_model* model);

  using meshes_t = std::vector<Mesh>;
  Vroum3d::Core::Instance* m_instance;

  meshes_t m_meshes;
  std::vector<Material> m_materials;
  std::vector<Texture> m_textures;
  std::vector<Image> m_images;
  std::vector<Node> m_nodes;
  std::vector<SkinDesc> m_skins;
  std::vector<AnimationClip> m_animations;
  std::vector<Sampler> m_samplers;
  std::vector<GltfPipeline::Light> m_lights;
  std::vector<CollisionMesh> m_collision_meshes;
  std::vector<CameraInfo> m_cameras;
  VkDeviceSize m_storage_buffer_alignment_mask;

  VkHandle<VkBuffer> m_buffer;
  Core::Allocator::OwnedMemory m_buffer_mem;

  AABB m_aabb;

  std::unique_ptr<char[]> m_primitive_data;
  VkDeviceSize m_material_offset = 0, m_vertex_offset = 0, m_index_offset = 0; // Offset in primitive data storage
  VkDeviceSize m_cluster_index_offset = 0, m_cluster_offset = 0;
  VkDeviceSize m_skin_offset = 0, m_morph_offset = 0;
  uint32_t m_n_clusters = 0, m_n_cluster_indices = 0;
  uint32_t m_n_skin_vertices = 0, m_n_morph_deltas = 0;
  std::size_t m_primitive_data_size = 0;
  ktx_transcode_fmt_e m_color_texture_transcode_format, m_normal_transcode_format;
  GeometryProcessConfig m_process_config;
  uint32_t m_next_unnamed_mesh = 0;
};

template<typename OutType, typename PostConvert>
void GltfLoader::load_attribute(const tg3_model* mdl, const tg3_accessor* acc, char* out, std::size_t out_stride, PostConvert &&postconv)
{
  auto n_comp = tg3_num_components(acc->type);
  auto comp_size = tg3_component_size(acc->component_type);
  auto elem_size = comp_size * n_comp;

  if(!out_stride)
    out_stride = sizeof(OutType) * n_comp;

  auto cvrt = [&](auto fun) {
    if(acc->buffer_view >= 0)
    {
      auto &buffer_view = mdl->buffer_views[acc->buffer_view];
      auto &buffer = mdl->buffers[buffer_view.buffer];
      const char* iter = reinterpret_cast<const char*>(buffer.data.data) + buffer_view.byte_offset + acc->byte_offset;
      auto stride = buffer_view.byte_stride;
      if(stride == 0)
        stride = elem_size;

      const char* end = iter + acc->count * stride;
      char* dst = out;
      for(; iter < end; iter += stride, dst += out_stride)
      {
        const char* comp_ptr = iter;
        for(uint32_t comp(0); comp != static_cast<uint32_t>(n_comp); ++comp, comp_ptr += comp_size) postconv(dst, comp, fun(comp_ptr));
      }
    }
    else
    {
      char* dst = out;
      for(uint64_t i = 0; i < acc->count; ++i, dst += out_stride)
      {
        for(uint32_t comp(0); comp != static_cast<uint32_t>(n_comp); ++comp) postconv(dst, comp, OutType(0));
      }
    }

    if(acc->sparse.is_sparse && acc->sparse.count > 0)
    {
      const auto &si = acc->sparse.indices;
      const auto &sv = acc->sparse.values;
      if(si.buffer_view < 0 || sv.buffer_view < 0)
        throw std::runtime_error("Invalid buffer_view in sparse accessor");

      const auto &idx_bv = mdl->buffer_views[si.buffer_view];
      const auto &idx_buf = mdl->buffers[idx_bv.buffer];
      const char* idx_base = reinterpret_cast<const char*>(idx_buf.data.data) + idx_bv.byte_offset + si.byte_offset;

      const auto &val_bv = mdl->buffer_views[sv.buffer_view];
      const auto &val_buf = mdl->buffers[val_bv.buffer];
      const char* val_base = reinterpret_cast<const char*>(val_buf.data.data) + val_bv.byte_offset + sv.byte_offset;

      auto read_idx = [&](int32_t k) -> uint64_t {
        switch(si.component_type)
        {
        case TG3_COMPONENT_TYPE_UNSIGNED_BYTE: return reinterpret_cast<const uint8_t*>(idx_base)[k];
        case TG3_COMPONENT_TYPE_UNSIGNED_SHORT: return reinterpret_cast<const uint16_t*>(idx_base)[k];
        case TG3_COMPONENT_TYPE_UNSIGNED_INT: return reinterpret_cast<const uint32_t*>(idx_base)[k];
        default: throw std::runtime_error("Unsupported sparse accessor index component type");
        }
      };

      for(int32_t k = 0; k < acc->sparse.count; ++k)
      {
        const uint64_t dst_idx = read_idx(k);
        if(dst_idx >= acc->count)
          continue;
        char* dst = out + dst_idx * out_stride;
        const char* comp_ptr = val_base + std::size_t(k) * elem_size;
        for(uint32_t comp(0); comp != static_cast<uint32_t>(n_comp); ++comp, comp_ptr += comp_size) postconv(dst, comp, fun(comp_ptr));
      }
    }
  };

  constexpr bool out_float = std::is_floating_point_v<OutType>;
  constexpr bool out_int = std::is_integral_v<OutType>;
  constexpr bool out_signed = std::is_signed_v<OutType>;

  static_assert(out_float || out_int, "Unsupported attribute output format");

  if constexpr(out_float)
  {
    if(acc->normalized)
    {
      switch(acc->component_type)
      {
      case TG3_COMPONENT_TYPE_INT:
        cvrt([](const char* ptr) { return std::max(OutType(*reinterpret_cast<const int32_t*>(ptr)) / OutType(std::numeric_limits<int32_t>::max()), OutType(-1.0)); });
        break;
      case TG3_COMPONENT_TYPE_BYTE: cvrt([](const char* ptr) { return std::max(OutType(*reinterpret_cast<const int8_t*>(ptr)) / OutType(127.0), OutType(-1.0)); }); break;
      case TG3_COMPONENT_TYPE_SHORT:
        cvrt([](const char* ptr) { return std::max(OutType(*reinterpret_cast<const int16_t*>(ptr)) / OutType(32767.0), OutType(-1.0)); });
        break;

      case TG3_COMPONENT_TYPE_UNSIGNED_INT:
        cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint32_t*>(ptr)) / OutType(std::numeric_limits<uint32_t>::max()); });
        break;
      case TG3_COMPONENT_TYPE_UNSIGNED_SHORT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint16_t*>(ptr)) / OutType(65535.0); }); break;
      case TG3_COMPONENT_TYPE_UNSIGNED_BYTE: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint8_t*>(ptr)) / OutType(255.0); }); break;

      case TG3_COMPONENT_TYPE_FLOAT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const float*>(ptr)); }); break;
      case TG3_COMPONENT_TYPE_DOUBLE: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const double*>(ptr)); }); break;
      default: throw std::runtime_error("Unknown TG3 component type"); break;
      }
    }
    else
    {
      switch(acc->component_type)
      {
      case TG3_COMPONENT_TYPE_INT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const int32_t*>(ptr)); }); break;
      case TG3_COMPONENT_TYPE_BYTE: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const int8_t*>(ptr)); }); break;
      case TG3_COMPONENT_TYPE_SHORT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const int16_t*>(ptr)); }); break;

      case TG3_COMPONENT_TYPE_UNSIGNED_INT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint32_t*>(ptr)); }); break;
      case TG3_COMPONENT_TYPE_UNSIGNED_SHORT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint16_t*>(ptr)); }); break;
      case TG3_COMPONENT_TYPE_UNSIGNED_BYTE: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint8_t*>(ptr)); }); break;

      case TG3_COMPONENT_TYPE_FLOAT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const float*>(ptr)); }); break;
      case TG3_COMPONENT_TYPE_DOUBLE: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const double*>(ptr)); }); break;
      default: throw std::runtime_error("Unknown TG3 component type"); break;
      }
    }
  }
  else if constexpr(out_int && !out_signed)
  {
    switch(acc->component_type)
    {
    case TG3_COMPONENT_TYPE_INT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const int32_t*>(ptr)); }); break;
    case TG3_COMPONENT_TYPE_BYTE: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const int8_t*>(ptr)); }); break;
    case TG3_COMPONENT_TYPE_SHORT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const int16_t*>(ptr)); }); break;

    case TG3_COMPONENT_TYPE_UNSIGNED_INT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint32_t*>(ptr)); }); break;
    case TG3_COMPONENT_TYPE_UNSIGNED_BYTE: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint8_t*>(ptr)); }); break;
    case TG3_COMPONENT_TYPE_UNSIGNED_SHORT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint16_t*>(ptr)); }); break;

    case TG3_COMPONENT_TYPE_FLOAT:
      cvrt([](const char* ptr) { return OutType(float(std::numeric_limits<OutType>::max() * (*reinterpret_cast<const float*>(ptr) * 0.5 + 0.5))); });
      break;
    case TG3_COMPONENT_TYPE_DOUBLE:
      cvrt([](const char* ptr) { return OutType(double(std::numeric_limits<OutType>::max() * (*reinterpret_cast<const double*>(ptr) * 0.5 + 0.5))); });
      break;
    default: throw std::runtime_error("Unknown TG3 component type"); break;
    }
  }
  else
  {
    switch(acc->component_type)
    {
    case TG3_COMPONENT_TYPE_INT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const int32_t*>(ptr)); }); break;
    case TG3_COMPONENT_TYPE_BYTE: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const int8_t*>(ptr)); }); break;
    case TG3_COMPONENT_TYPE_SHORT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const int16_t*>(ptr)); }); break;

    case TG3_COMPONENT_TYPE_UNSIGNED_INT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint32_t*>(ptr)); }); break;
    case TG3_COMPONENT_TYPE_UNSIGNED_BYTE: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint8_t*>(ptr)); }); break;
    case TG3_COMPONENT_TYPE_UNSIGNED_SHORT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const uint16_t*>(ptr)); }); break;

    case TG3_COMPONENT_TYPE_FLOAT: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const float*>(ptr)); }); break;
    case TG3_COMPONENT_TYPE_DOUBLE: cvrt([](const char* ptr) { return OutType(*reinterpret_cast<const double*>(ptr)); }); break;
    default: throw std::runtime_error("Unknown TG3 component type"); break;
    }
  }
}

} // namespace Vroum3d::Pbr

#endif
