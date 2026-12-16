#ifndef VROUM3D_COLLISION_SHAPES_H_INCLUDED
#define VROUM3D_COLLISION_SHAPES_H_INCLUDED

#include "../math/geometry.h"
#include "../math/vec.hpp"

#include <cstdint>
#include <variant>

namespace Vroum3d::Collision
{

inline constexpr std::uint32_t c_invalid_collider = 0xFFFFFFFFu;

struct Ray
{
  Math::vec3 origin{0.0f, 0.0f, 0.0f};
  Math::vec3 direction{0.0f, 0.0f, -1.0f};

  Math::vec3 at(float t) const { return origin + direction * t; }
};

using Shape = std::variant<Math::AABB>;

struct RayHit
{
  bool hit = false;
  float distance = 0.0f;
  Math::vec3 point{0.0f, 0.0f, 0.0f};
  Math::vec3 normal{0.0f, 0.0f, 0.0f};
  std::uint32_t collider_id = c_invalid_collider;
  std::uint64_t user_data = 0;
};

struct Contact
{
  bool hit = false;
  Math::vec3 normal{0.0f, 0.0f, 0.0f};
  float depth = 0.0f;
};

struct SweepHit
{
  bool hit = false;
  float toi = 1.0f;
  Math::vec3 normal{0.0f, 0.0f, 0.0f};
  Math::vec3 point{0.0f, 0.0f, 0.0f};
  std::uint32_t collider_id = c_invalid_collider;
  std::uint64_t user_data = 0;
};

Math::AABB bounding_aabb(const Shape &shape);
Shape translate_shape(const Shape &shape, const Math::vec3 &delta);

bool aabb_overlaps(const Math::AABB &a, const Math::AABB &b);
bool aabb_contains(const Math::AABB &outer, const Math::AABB &inner);
Math::AABB aabb_merge(const Math::AABB &a, const Math::AABB &b);
float aabb_surface_area(const Math::AABB &a);
Math::AABB aabb_expand(const Math::AABB &a, float margin);

/** Slab intersection test returning entry t in [0, max_t] (or -1 if miss). */
bool ray_aabb_slab(const Ray &ray, const Math::AABB &aabb, float max_t, float &out_tmin, Math::vec3 &out_normal);

RayHit ray_vs_aabb(const Ray &ray, const Math::AABB &aabb, float max_dist);
Contact aabb_vs_aabb(const Math::AABB &a, const Math::AABB &b);
SweepHit sweep_aabb(const Math::AABB &mover, const Math::vec3 &delta, const Math::AABB &target);

RayHit intersect_ray(const Ray &ray, const Shape &shape, float max_dist);
Contact collide_shapes(const Shape &a, const Shape &b);
SweepHit sweep_shape(const Shape &mover, const Math::vec3 &delta, const Shape &target);

} // namespace Vroum3d::Collision

#endif
