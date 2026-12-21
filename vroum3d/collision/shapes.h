#ifndef VROUM3D_COLLISION_SHAPES_H_INCLUDED
#define VROUM3D_COLLISION_SHAPES_H_INCLUDED

#include "../math/geometry.h"
#include "../math/mat.hpp"
#include "../math/vec.hpp"

#include <cstdint>
#include <memory>
#include <variant>

namespace Vroum3d::Collision
{

inline constexpr std::uint32_t c_invalid_collider = 0xFFFFFFFFu;

using Ray = Math::Ray;

struct Sphere
{
  Math::vec3 center{0.0f, 0.0f, 0.0f};
  float radius = 0.5f;
};

struct Cylinder
{
  Math::vec3 base_center{0.0f, 0.0f, 0.0f};
  float radius = 0.5f;
  float height = 1.8f;
};

struct Triangle
{
  Math::vec3 a{0.0f, 0.0f, 0.0f};
  Math::vec3 b{0.0f, 0.0f, 0.0f};
  Math::vec3 c{0.0f, 0.0f, 0.0f};

  Math::vec3 normal() const
  {
    const Math::vec3 n = Math::cross(b - a, c - a);
    const float len = n.norm();
    return len > 1e-8f ? (n / len) : Math::vec3(0.0f, 1.0f, 0.0f);
  }
};

struct OBB
{
  Math::vec3 center{0.0f, 0.0f, 0.0f};
  Math::vec3 half_extents{0.5f, 0.5f, 0.5f};
  Math::mat3 axes = Math::mat3::identity();
};

class TriangleMesh;
using TriangleMeshPtr = std::shared_ptr<const TriangleMesh>;

using Shape = std::variant<Math::AABB, Sphere, Cylinder, Triangle, OBB, TriangleMeshPtr>;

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

bool ray_aabb_slab(const Ray &ray, const Math::AABB &aabb, float max_t, float &out_tmin, Math::vec3 &out_normal);

OBB obb_from_aabb(const Math::AABB &aabb, const Math::mat4 &transform = Math::mat4::identity());

RayHit ray_vs_aabb(const Ray &ray, const Math::AABB &aabb, float max_dist);
RayHit ray_vs_sphere(const Ray &ray, const Sphere &sphere, float max_dist);
RayHit ray_vs_cylinder(const Ray &ray, const Cylinder &cyl, float max_dist);
RayHit ray_vs_triangle(const Ray &ray, const Triangle &tri, float max_dist);
RayHit ray_vs_obb(const Ray &ray, const OBB &obb, float max_dist);

Contact aabb_vs_aabb(const Math::AABB &a, const Math::AABB &b);
SweepHit sweep_aabb(const Math::AABB &mover, const Math::vec3 &delta, const Math::AABB &target);

RayHit intersect_ray(const Ray &ray, const Shape &shape, float max_dist);
Contact collide_shapes(const Shape &a, const Shape &b);
SweepHit sweep_shape(const Shape &mover, const Math::vec3 &delta, const Shape &target);

} // namespace Vroum3d::Collision

#endif
