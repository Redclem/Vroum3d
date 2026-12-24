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
 * @brief Evaluates and blends one or more glTF AnimationClips against an instantiated node list in PbrScene.
 */
class AnimationPlayer {
public:
  /** @brief Binding between glTF node indices and instantiated PbrScene node/instance indices. */
  struct Binding
  {
    const AnimationClip* clip = nullptr;
    std::vector<uint32_t> node_map;              ///< Maps glTF node index -> PbrScene node index.
    std::vector<int32_t> node_to_mesh_instance;  ///< Optional glTF node index -> PbrScene MeshInstance index for morph weights.
  };

  /** @brief Active animation track evaluated and blended by AnimationPlayer. */
  struct Layer
  {
    const AnimationClip* clip = nullptr;
    float time = 0.0f;
    float speed = 1.0f;
    float weight = 1.0f;
    float target_weight = 1.0f;
    float fade_rate = 0.0f;       ///< Weight change per second (0 = manual weight).
    bool loop = true;
    bool remove_when_zero = false;
  };

  AnimationPlayer() = default;

  /** @brief Set the shared node and mesh-instance binding without changing active layers. */
  void set_binding(std::vector<uint32_t> node_map, std::vector<int32_t> node_to_mesh_instance = {});

  /** @brief Replace active layers with a single @p clip at weight 1.0 and set the node binding. */
  void bind(const AnimationClip &clip, std::vector<uint32_t> node_map, std::vector<int32_t> node_to_mesh_instance = {});

  /**
   * @brief Add a new animation layer and return its index.
   * @param clip   AnimationClip to sample.
   * @param weight Initial blend weight.
   * @param loop   Whether playback loops.
   * @param speed  Playback speed multiplier.
   * @return Index of the newly added layer.
   */
  std::size_t add_layer(const AnimationClip &clip, float weight = 1.0f, bool loop = true, float speed = 1.0f);

  /**
   * @brief Smoothly crossfade from currently active layers to @p clip.
   * @param clip          Target AnimationClip.
   * @param fade_duration Transition duration in seconds (<= 0 performs an immediate cut).
   * @param loop          Whether @p clip loops.
   * @param speed         Playback speed multiplier for @p clip.
   * @param sync_phase    If true, initialize @p clip at the normalized cycle phase of the primary active layer.
   */
  void crossfade(const AnimationClip &clip, float fade_duration = 0.2f, bool loop = true, float speed = 1.0f, bool sync_phase = false);

  /** @brief Set manual blend weight on a layer (cancels any active fade on that layer). */
  void set_layer_weight(std::size_t layer_idx, float weight);

  /** @brief Set playback speed multiplier on a layer. */
  void set_layer_speed(std::size_t layer_idx, float speed);

  /** @brief Remove a layer by index. */
  void remove_layer(std::size_t layer_idx);

  /** @brief Remove all active layers. */
  void clear_layers();

  /** @brief Return true if there are no active layers. */
  bool empty() const { return m_layers.empty(); }

  /** @brief Return the number of active layers. */
  std::size_t layer_count() const { return m_layers.size(); }

  /** @brief Access the active layers. */
  const std::vector<Layer> &layers() const { return m_layers; }

  /** @brief Set the current playback timestamp in seconds on the primary layer without applying it yet. */
  void set_time(float t);

  /** @brief Get the current playback timestamp in seconds of the primary layer. */
  float time() const;

  /** @brief Set the playback speed multiplier (1.0 = normal speed) on the primary layer. */
  void set_speed(float s);

  /** @brief Get the playback speed multiplier of the primary layer. */
  float speed() const;

  /** @brief Enable or disable looping on the primary layer when playback reaches clip duration. */
  void set_loop(bool loop);

  /** @brief Return whether the primary layer loops. */
  bool loop() const;

  /** @brief Advance playback time and fade envelopes across all layers by @p dt and apply the blended pose to @p scene. */
  void advance(float dt, PbrScene &scene);

  /** @brief Sample and blend all active layers at their current times and write transforms/weights into @p scene. */
  void apply(PbrScene &scene) const;

private:
  Binding m_binding;
  std::vector<Layer> m_layers;
};

} // namespace Vroum3d::Pbr

#endif
