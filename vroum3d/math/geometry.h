#ifndef VROUM3D_MATH_GEOMETRY_H_INCLUDED
#define VROUM3D_MATH_GEOMETRY_H_INCLUDED

#include "vec.hpp"

namespace Vroum3d::Math
{

template<typename Scalar = float>
struct generic_AABB
{
  using vec3 = generic_vec3<Scalar>;

  vec3 min, max;

  generic_AABB() : min(std::numeric_limits<float>::max()), max(std::numeric_limits<float>::lowest()) {}

  void merge_in(const generic_AABB &merged)
  {
    min = Vroum3d::Math::inf(min, merged.min);
    max = Vroum3d::Math::sup(max, merged.max);
  }

  void merge_in(const vec3 &pos)
  {
    min = Vroum3d::Math::inf(min, pos);
    max = Vroum3d::Math::sup(max, pos);
  }

  std::array<vec3, 8> corners() const
  {
    return {
      min, {min.x, min.y, max.z}, {max.x, min.y, max.z}, {min.x, max.y, max.z}, max, {max.x, max.y, min.z}, {max.x, min.y, min.z}, {min.x, max.y, min.z},
    };
  }

  /** Offset current AABB by given amount */
  generic_AABB &offset(vec3 ofs)
  {
    min += ofs;
    max += ofs;
    return *this;
  }
};

using AABB = generic_AABB<>;

struct PackedVector
{

  inline static uint32_t packSnorm10(float x)
  {
    x = std::clamp(x, -1.0f, 1.0f);
    int32_t i = static_cast<int32_t>(std::lroundf(x * 511.0f)); // range [-511, 511]
    return static_cast<uint32_t>(i) & 0x3FFu;                   // two's complement, 10 bits
  }

  // w is the handedness (+1 or -1), stored in the 2-bit signed alpha
  inline static uint32_t packA2B10G10R10_SNORM(float r, float g, float b, float w)
  {
    uint32_t a = (w >= 0.0f) ? 1u : 3u; // 2-bit two's complement: +1 -> 01, -1 -> 11
    return (a << 30) | (packSnorm10(b) << 20) | (packSnorm10(g) << 10) | packSnorm10(r);
  }

  // w is the handedness (+1 or -1), stored in the 2-bit signed alpha
  inline static uint32_t packA2B10G10R10_SNORM(const vec4 &in)
  {
    uint32_t a = (in.w >= 0.0f) ? 1u : 3u; // 2-bit two's complement: +1 -> 01, -1 -> 11
    return (a << 30) | (packSnorm10(in.b) << 20) | (packSnorm10(in.g) << 10) | packSnorm10(in.r);
  }

  // w is 1.0f here
  inline static uint32_t packA2B10G10R10_SNORM(const vec3 &in)
  {
    uint32_t a = 1u; // 2-bit two's complement: +1 -> 01
    return (a << 30) | (packSnorm10(in.b) << 20) | (packSnorm10(in.g) << 10) | packSnorm10(in.r);
  }

  inline static float unpackSnorm10(uint32_t bits)
  {
    int32_t v = static_cast<int32_t>(bits << 22) >> 22; // sign-extend 10 bits
    return std::max(v / 511.0f, -1.0f);
  }

  inline static vec4 unpackA2B10G10R10_SNORM_vec4(uint32_t data)
  { return vec4(unpackSnorm10(data & 0x3ff), unpackSnorm10((data >> 10) & 0x3ff), unpackSnorm10((data >> 20) & 0x3ff), (data >> 30) == 3 ? -1.0f : 1.0f); }

  inline static vec3 unpackA2B10G10R10_SNORM_vec3(uint32_t data)
  { return vec3(unpackSnorm10(data & 0x3ff), unpackSnorm10((data >> 10) & 0x3ff), unpackSnorm10((data >> 20) & 0x3ff)); }

  auto to_vec3() const { return unpackA2B10G10R10_SNORM_vec3(data); }

  auto to_vec4() const { return unpackA2B10G10R10_SNORM_vec4(data); }

  uint32_t data = 0;

  PackedVector() = default;

  PackedVector(uint32_t in) : data(in) {}

  PackedVector(const auto &in) : data(packA2B10G10R10_SNORM(in)) {}
};

template<typename Scalar = float>
struct generic_Ray
{
  using vec3 = generic_vec3<Scalar>;

  vec3 origin{Scalar(0), Scalar(0), Scalar(0)};
  vec3 direction{Scalar(0), Scalar(0), Scalar(-1)};

  vec3 at(Scalar t) const { return origin + direction * t; }
};

using Ray = generic_Ray<>;

} // namespace Vroum3d::Math

#endif
