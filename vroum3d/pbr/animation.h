#ifndef VROUM3D_PBR_ANIMATION_H_INCLUDED
#define VROUM3D_PBR_ANIMATION_H_INCLUDED

#include "../math/mat.hpp"
#include "../math/vec.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Vroum3d::Pbr
{

class ModelAsset;
class PbrScene;

struct SkinDesc
{
  std::string name;
  int32_t skeleton = -1;
  std::vector<uint32_t> joints; // glTF node indices
  std::vector<Math::mat4> inverse_bind_matrices;
};

struct AnimationSampler
{
  enum class Interpolation : uint8_t
  {
    LINEAR = 0,
    STEP = 1,
    CUBICSPLINE = 2,
  };

  std::vector<float> inputs;  // keyframe timestamps in seconds
  std::vector<float> outputs; // flat keyframe values (3x stride for CUBICSPLINE)
  uint32_t value_stride = 0;  // 3 (T/S), 4 (R), or n_morph_targets (WEIGHTS)
  Interpolation interpolation = Interpolation::LINEAR;

  Math::vec3 sample_vec3(float time) const;
  Math::vec4 sample_quat(float time) const;
  void sample_weights(float time, std::vector<float> &out) const;
};

struct AnimationChannel
{
  enum class Path : uint8_t
  {
    TRANSLATION = 0,
    ROTATION = 1,
    SCALE = 2,
    WEIGHTS = 3,
  };

  uint32_t sampler_index = 0;
  int32_t target_node = -1;
  Path path = Path::TRANSLATION;
};

struct AnimationClip
{
  std::string name;
  float duration = 0.0f;
  std::vector<AnimationSampler> samplers;
  std::vector<AnimationChannel> channels;
};

/**
 * Evaluates a glTF AnimationClip against an instantiated node list in PbrScene.
 */
class AnimationPlayer {
public:
  struct Binding
  {
    const AnimationClip* clip = nullptr;
    // Maps glTF node index -> PbrScene node index (typically returned by instantiate_model)
    std::vector<uint32_t> node_map;
    // Optional per-glTF-node -> PbrScene MeshInstance index for morph weight animation
    std::vector<int32_t> node_to_mesh_instance;
  };

  AnimationPlayer() = default;

  void bind(const AnimationClip &clip, std::vector<uint32_t> node_map, std::vector<int32_t> node_to_mesh_instance = {});
  void set_time(float t) { m_time = t; }
  float time() const { return m_time; }
  void set_speed(float s) { m_speed = s; }
  float speed() const { return m_speed; }
  void set_loop(bool loop) { m_loop = loop; }
  bool loop() const { return m_loop; }

  void advance(float dt, PbrScene &scene);
  void apply(PbrScene &scene) const;

private:
  Binding m_binding;
  float m_time = 0.0f;
  float m_speed = 1.0f;
  bool m_loop = true;
};

} // namespace Vroum3d::Pbr

#endif
