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

/** @brief Skeletal skinning definition parsed from a glTF skin. */
struct SkinDesc
{
  std::string name;
  int32_t skeleton = -1;
  std::vector<uint32_t> joints; ///< glTF node indices of the skin's joints.
  std::vector<Math::mat4> inverse_bind_matrices;
};

/** @brief Keyframe sampler supporting STEP, LINEAR, and CUBICSPLINE glTF interpolation. */
struct AnimationSampler
{
  enum class Interpolation : uint8_t
  {
    LINEAR = 0,
    STEP = 1,
    CUBICSPLINE = 2,
  };

  std::vector<float> inputs;  ///< Keyframe timestamps in seconds.
  std::vector<float> outputs; ///< Flat keyframe values (3x stride for CUBICSPLINE).
  uint32_t value_stride = 0;  ///< Scalar components per value (3 for T/S, 4 for R, or morph count for WEIGHTS).
  Interpolation interpolation = Interpolation::LINEAR;

  /** @brief Sample a 3-component vector (translation or scale) at @p time. */
  Math::vec3 sample_vec3(float time) const;

  /** @brief Sample a normalized quaternion (x, y, z, w) at @p time using slerp for LINEAR. */
  Math::vec4 sample_quat(float time) const;

  /** @brief Sample morph target weights at @p time into @p out. */
  void sample_weights(float time, std::vector<float> &out) const;
};

/** @brief Targets a single node property (translation, rotation, scale, or morph weights) using a sampler. */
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

/** @brief Named glTF animation clip containing samplers and channels. */
struct AnimationClip
{
  std::string name;
  float duration = 0.0f;
  std::vector<AnimationSampler> samplers;
  std::vector<AnimationChannel> channels;
};

/** @brief Per-bone additive transform delta relative to a ModelAsset's rest pose. */
struct BoneMorphChannel
{
  std::uint32_t target_node = 0;
  Math::vec3 delta_translation{0.0f, 0.0f, 0.0f};
  Math::vec4 delta_rotation{0.0f, 0.0f, 0.0f, 1.0f}; ///< Relative rotation delta (R_rest^-1 * R_pose).
  Math::vec3 delta_scale{0.0f, 0.0f, 0.0f};
  bool has_translation = false;
  bool has_rotation = false;
  bool has_scale = false;
};

/** @brief Named additive bone-morph pose extracted from a pose AnimationClip. */
struct BoneMorphClip
{
  std::string name;
  std::vector<BoneMorphChannel> channels;
};

/**
 * @brief Extract additive bone-morph deltas relative to ModelAsset rest transforms.
 * @param clip Source animation clip (typically a 1-frame pose clip).
 * @param asset ModelAsset providing rest node transforms.
 * @param sample_time Timestamp in seconds at which to sample @p clip.
 * @return Extracted BoneMorphClip containing only modified bone channels.
 */
BoneMorphClip extract_bone_morph(const AnimationClip &clip, const ModelAsset &asset, float sample_time = 0.0f);

/**
 * @brief Evaluates a glTF AnimationClip against an instantiated node list in PbrScene.
 */
class AnimationPlayer {
public:
  /** @brief Binding between an AnimationClip and instantiated scene node/instance indices. */
  struct Binding
  {
    const AnimationClip* clip = nullptr;
    std::vector<uint32_t> node_map;              ///< Maps glTF node index -> PbrScene node index.
    std::vector<int32_t> node_to_mesh_instance;  ///< Optional glTF node index -> PbrScene MeshInstance index for morph weights.
  };

  AnimationPlayer() = default;

  /** @brief Bind an AnimationClip to an instantiated node map (and optional mesh-instance map for morph weights). */
  void bind(const AnimationClip &clip, std::vector<uint32_t> node_map, std::vector<int32_t> node_to_mesh_instance = {});

  /** @brief Set the current playback timestamp in seconds without applying it yet. */
  void set_time(float t) { m_time = t; }

  /** @brief Get the current playback timestamp in seconds. */
  float time() const { return m_time; }

  /** @brief Set the playback speed multiplier (1.0 = normal speed). */
  void set_speed(float s) { m_speed = s; }

  /** @brief Get the playback speed multiplier. */
  float speed() const { return m_speed; }

  /** @brief Enable or disable looping when playback reaches clip duration. */
  void set_loop(bool loop) { m_loop = loop; }

  /** @brief Return whether playback loops. */
  bool loop() const { return m_loop; }

  /** @brief Advance playback time by @p dt * speed and apply the sampled pose to @p scene. */
  void advance(float dt, PbrScene &scene);

  /** @brief Sample the bound clip at the current time and write transforms/weights into @p scene. */
  void apply(PbrScene &scene) const;

private:
  Binding m_binding;
  float m_time = 0.0f;
  float m_speed = 1.0f;
  bool m_loop = true;
};

} // namespace Vroum3d::Pbr

#endif
