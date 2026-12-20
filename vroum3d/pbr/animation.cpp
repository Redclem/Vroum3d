#include "animation.h"

#include "model_asset.h"
#include "scene.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

using namespace Vroum3d::Math;
using namespace Vroum3d::Pbr;

namespace
{

void find_keyframe(const std::vector<float> &inputs, float time, std::size_t &k0, std::size_t &k1, float &t, float &dt)
{
  const std::size_t n = inputs.size();
  if(n <= 1 || time <= inputs.front())
  {
    k0 = k1 = 0;
    t = 0.0f;
    dt = 0.0f;
    return;
  }
  if(time >= inputs.back())
  {
    k0 = k1 = n - 1;
    t = 0.0f;
    dt = 0.0f;
    return;
  }

  auto it = std::upper_bound(inputs.begin(), inputs.end(), time);
  k1 = std::size_t(it - inputs.begin());
  k0 = k1 - 1;
  dt = inputs[k1] - inputs[k0];
  t = dt > 0.0f ? (time - inputs[k0]) / dt : 0.0f;
}

float eval_cubic_hermite(float v0, float b0, float v1, float a1, float t, float dt)
{
  const float t2 = t * t;
  const float t3 = t2 * t;
  const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
  const float h10 = t3 - 2.0f * t2 + t;
  const float h01 = -2.0f * t3 + 3.0f * t2;
  const float h11 = t3 - t2;
  return h00 * v0 + h10 * dt * b0 + h01 * v1 + h11 * dt * a1;
}

vec4 normalize_quat(const vec4 &q)
{
  const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if(len > 1e-8f)
    return {q.x / len, q.y / len, q.z / len, q.w / len};
  return {0.0f, 0.0f, 0.0f, 1.0f};
}

vec4 slerp_quat(vec4 q0, vec4 q1, float t)
{
  q0 = normalize_quat(q0);
  q1 = normalize_quat(q1);
  float d = q0.x * q1.x + q0.y * q1.y + q0.z * q1.z + q0.w * q1.w;
  if(d < 0.0f)
  {
    q1 = {-q1.x, -q1.y, -q1.z, -q1.w};
    d = -d;
  }
  if(d > 0.9995f)
  {
    return normalize_quat({q0.x + t * (q1.x - q0.x), q0.y + t * (q1.y - q0.y), q0.z + t * (q1.z - q0.z), q0.w + t * (q1.w - q0.w)});
  }
  const float theta_0 = std::acos(std::clamp(d, -1.0f, 1.0f));
  const float theta = theta_0 * t;
  const float sin_theta = std::sin(theta);
  const float sin_theta_0 = std::sin(theta_0);
  const float s0 = std::cos(theta) - d * sin_theta / sin_theta_0;
  const float s1 = sin_theta / sin_theta_0;
  return {s0 * q0.x + s1 * q1.x, s0 * q0.y + s1 * q1.y, s0 * q0.z + s1 * q1.z, s0 * q0.w + s1 * q1.w};
}

vec4 quat_conjugate(const vec4 &q)
{
  return {-q.x, -q.y, -q.z, q.w};
}

vec4 quat_mul(const vec4 &a, const vec4 &b)
{
  return {
    a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
    a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
    a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
    a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
  };
}

} // namespace

vec3 AnimationSampler::sample_vec3(float time) const
{
  if(inputs.empty() || outputs.size() < 3)
    return vec3(0.0f, 0.0f, 0.0f);

  std::size_t k0 = 0, k1 = 0;
  float t = 0.0f, dt = 0.0f;
  find_keyframe(inputs, time, k0, k1, t, dt);

  if(interpolation == Interpolation::CUBICSPLINE)
  {
    const std::size_t stride = 9; // [in_tan(3), value(3), out_tan(3)]
    const float* v0 = &outputs[k0 * stride + 3];
    if(k0 == k1)
      return {v0[0], v0[1], v0[2]};
    const float* b0 = &outputs[k0 * stride + 6];
    const float* a1 = &outputs[k1 * stride + 0];
    const float* v1 = &outputs[k1 * stride + 3];
    return {
      eval_cubic_hermite(v0[0], b0[0], v1[0], a1[0], t, dt),
      eval_cubic_hermite(v0[1], b0[1], v1[1], a1[1], t, dt),
      eval_cubic_hermite(v0[2], b0[2], v1[2], a1[2], t, dt),
    };
  }

  const float* p0 = &outputs[k0 * 3];
  if(k0 == k1 || interpolation == Interpolation::STEP)
    return {p0[0], p0[1], p0[2]};

  const float* p1 = &outputs[k1 * 3];
  return {
    p0[0] + t * (p1[0] - p0[0]),
    p0[1] + t * (p1[1] - p0[1]),
    p0[2] + t * (p1[2] - p0[2]),
  };
}

vec4 AnimationSampler::sample_quat(float time) const
{
  if(inputs.empty() || outputs.size() < 4)
    return vec4(0.0f, 0.0f, 0.0f, 1.0f);

  std::size_t k0 = 0, k1 = 0;
  float t = 0.0f, dt = 0.0f;
  find_keyframe(inputs, time, k0, k1, t, dt);

  if(interpolation == Interpolation::CUBICSPLINE)
  {
    const std::size_t stride = 12; // [in_tan(4), value(4), out_tan(4)]
    const float* v0 = &outputs[k0 * stride + 4];
    if(k0 == k1)
      return normalize_quat({v0[0], v0[1], v0[2], v0[3]});
    const float* b0 = &outputs[k0 * stride + 8];
    const float* a1 = &outputs[k1 * stride + 0];
    const float* v1 = &outputs[k1 * stride + 4];
    return normalize_quat({
      eval_cubic_hermite(v0[0], b0[0], v1[0], a1[0], t, dt),
      eval_cubic_hermite(v0[1], b0[1], v1[1], a1[1], t, dt),
      eval_cubic_hermite(v0[2], b0[2], v1[2], a1[2], t, dt),
      eval_cubic_hermite(v0[3], b0[3], v1[3], a1[3], t, dt),
    });
  }

  const float* p0 = &outputs[k0 * 4];
  if(k0 == k1 || interpolation == Interpolation::STEP)
    return normalize_quat({p0[0], p0[1], p0[2], p0[3]});

  const float* p1 = &outputs[k1 * 4];
  return slerp_quat({p0[0], p0[1], p0[2], p0[3]}, {p1[0], p1[1], p1[2], p1[3]}, t);
}

void AnimationSampler::sample_weights(float time, std::vector<float> &out) const
{
  if(inputs.empty() || value_stride == 0 || outputs.empty())
  {
    out.clear();
    return;
  }

  out.resize(value_stride);
  std::size_t k0 = 0, k1 = 0;
  float t = 0.0f, dt = 0.0f;
  find_keyframe(inputs, time, k0, k1, t, dt);

  if(interpolation == Interpolation::CUBICSPLINE)
  {
    const std::size_t stride = value_stride * 3;
    const float* v0 = &outputs[k0 * stride + value_stride];
    if(k0 == k1)
    {
      std::copy(v0, v0 + value_stride, out.begin());
      return;
    }
    const float* b0 = &outputs[k0 * stride + value_stride * 2];
    const float* a1 = &outputs[k1 * stride];
    const float* v1 = &outputs[k1 * stride + value_stride];
    for(uint32_t i = 0; i < value_stride; ++i)
      out[i] = eval_cubic_hermite(v0[i], b0[i], v1[i], a1[i], t, dt);
    return;
  }

  const float* p0 = &outputs[k0 * value_stride];
  if(k0 == k1 || interpolation == Interpolation::STEP)
  {
    std::copy(p0, p0 + value_stride, out.begin());
    return;
  }

  const float* p1 = &outputs[k1 * value_stride];
  for(uint32_t i = 0; i < value_stride; ++i)
    out[i] = p0[i] + t * (p1[i] - p0[i]);
}

void AnimationPlayer::bind(const AnimationClip &clip, std::vector<uint32_t> node_map, std::vector<int32_t> node_to_mesh_instance)
{
  m_binding.clip = &clip;
  m_binding.node_map = std::move(node_map);
  m_binding.node_to_mesh_instance = std::move(node_to_mesh_instance);
  m_time = 0.0f;
}

void AnimationPlayer::advance(float dt, PbrScene &scene)
{
  if(!m_binding.clip)
    return;

  m_time += dt * m_speed;
  const float dur = m_binding.clip->duration;
  if(dur > 0.0f)
  {
    if(m_loop)
    {
      m_time = std::fmod(m_time, dur);
      if(m_time < 0.0f)
        m_time += dur;
    }
    else
    {
      m_time = std::clamp(m_time, 0.0f, dur);
    }
  }
  else
  {
    m_time = 0.0f;
  }

  apply(scene);
}

void AnimationPlayer::apply(PbrScene &scene) const
{
  if(!m_binding.clip)
    return;

  std::vector<float> tmp_weights;
  for(const auto &ch: m_binding.clip->channels)
  {
    if(ch.target_node < 0 || std::size_t(ch.target_node) >= m_binding.node_map.size())
      continue;
    if(ch.sampler_index >= m_binding.clip->samplers.size())
      continue;

    const uint32_t scene_node = m_binding.node_map[ch.target_node];
    const auto &sampler = m_binding.clip->samplers[ch.sampler_index];

    switch(ch.path)
    {
    case AnimationChannel::Path::TRANSLATION:
      scene.set_node_translation(scene_node, sampler.sample_vec3(m_time));
      break;
    case AnimationChannel::Path::ROTATION:
      scene.set_node_rotation(scene_node, sampler.sample_quat(m_time));
      break;
    case AnimationChannel::Path::SCALE:
      scene.set_node_scale(scene_node, sampler.sample_vec3(m_time));
      break;
    case AnimationChannel::Path::WEIGHTS:
      if(std::size_t(ch.target_node) < m_binding.node_to_mesh_instance.size())
      {
        const int32_t inst_idx = m_binding.node_to_mesh_instance[ch.target_node];
        if(inst_idx >= 0)
        {
          sampler.sample_weights(m_time, tmp_weights);
          scene.mesh_instance(uint32_t(inst_idx)).morph_weights = tmp_weights;
        }
      }
      break;
    }
  }
}

BoneMorphClip Vroum3d::Pbr::extract_bone_morph(const AnimationClip &clip, const ModelAsset &asset, float sample_time)
{
  BoneMorphClip bm;
  bm.name = clip.name;

  const auto &nodes = asset.nodes();
  std::unordered_map<uint32_t, std::size_t> node_to_ch;

  auto get_channel = [&](uint32_t node_idx) -> BoneMorphChannel & {
    auto [it, inserted] = node_to_ch.emplace(node_idx, bm.channels.size());
    if(inserted)
      bm.channels.push_back(BoneMorphChannel{node_idx});
    return bm.channels[it->second];
  };

  for(const auto &ch: clip.channels)
  {
    if(ch.target_node < 0 || std::size_t(ch.target_node) >= nodes.size() || ch.sampler_index >= clip.samplers.size())
      continue;

    const uint32_t node_idx = uint32_t(ch.target_node);
    const auto &rest = nodes[node_idx];
    const auto &sampler = clip.samplers[ch.sampler_index];

    switch(ch.path)
    {
    case AnimationChannel::Path::TRANSLATION:
    {
      BoneMorphChannel &dst = get_channel(node_idx);
      dst.delta_translation = sampler.sample_vec3(sample_time) - rest.translation;
      dst.has_translation = true;
      break;
    }
    case AnimationChannel::Path::ROTATION:
    {
      BoneMorphChannel &dst = get_channel(node_idx);
      const vec4 r_pose = normalize_quat(sampler.sample_quat(sample_time));
      const vec4 r_rest = normalize_quat(rest.rotation);
      vec4 dr = normalize_quat(quat_mul(quat_conjugate(r_rest), r_pose));
      if(dr.w < 0.0f)
        dr = {-dr.x, -dr.y, -dr.z, -dr.w};
      dst.delta_rotation = dr;
      dst.has_rotation = true;
      break;
    }
    case AnimationChannel::Path::SCALE:
    {
      BoneMorphChannel &dst = get_channel(node_idx);
      dst.delta_scale = sampler.sample_vec3(sample_time) - rest.scale;
      dst.has_scale = true;
      break;
    }
    case AnimationChannel::Path::WEIGHTS: break;
    }
  }

  return bm;
}
