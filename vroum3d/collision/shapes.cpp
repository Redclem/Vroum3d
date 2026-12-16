#include "shapes.h"

#include <algorithm>
#include <cmath>
#include <limits>

using namespace Vroum3d::Math;
using namespace Vroum3d::Collision;

AABB Vroum3d::Collision::bounding_aabb(const Shape &shape)
{
  return std::visit([](const AABB &box) { return box; }, shape);
}

Shape Vroum3d::Collision::translate_shape(const Shape &shape, const vec3 &delta)
{
  return std::visit(
    [&](const AABB &box) -> Shape {
      AABB res;
      res.min = box.min + delta;
      res.max = box.max + delta;
      return res;
    },
    shape);
}

bool Vroum3d::Collision::aabb_overlaps(const AABB &a, const AABB &b)
{
  return (a.min.x <= b.max.x && a.max.x >= b.min.x) && (a.min.y <= b.max.y && a.max.y >= b.min.y) && (a.min.z <= b.max.z && a.max.z >= b.min.z);
}

bool Vroum3d::Collision::aabb_contains(const AABB &outer, const AABB &inner)
{
  return outer.min.x <= inner.min.x && outer.min.y <= inner.min.y && outer.min.z <= inner.min.z && outer.max.x >= inner.max.x && outer.max.y >= inner.max.y &&
         outer.max.z >= inner.max.z;
}

AABB Vroum3d::Collision::aabb_merge(const AABB &a, const AABB &b)
{
  AABB res;
  res.min = inf(a.min, b.min);
  res.max = sup(a.max, b.max);
  return res;
}

float Vroum3d::Collision::aabb_surface_area(const AABB &a)
{
  const vec3 d = a.max - a.min;
  return 2.0f * (d.x * d.y + d.y * d.z + d.z * d.x);
}

AABB Vroum3d::Collision::aabb_expand(const AABB &a, float margin)
{
  const vec3 m(margin);
  AABB res;
  res.min = a.min - m;
  res.max = a.max + m;
  return res;
}

bool Vroum3d::Collision::ray_aabb_slab(const Ray &ray, const AABB &aabb, float max_t, float &out_tmin, vec3 &out_normal)
{
  float tmin = 0.0f;
  float tmax = max_t;
  vec3 hit_normal(0.0f);

  auto slab_axis = [&](float o, float d, float bmin, float bmax, const vec3 &axis_dir) -> bool {
    if(std::abs(d) < 1e-8f)
      return o >= bmin && o <= bmax;

    const float inv_d = 1.0f / d;
    float t1 = (bmin - o) * inv_d;
    float t2 = (bmax - o) * inv_d;
    float n_sign = -1.0f;
    if(t1 > t2)
    {
      std::swap(t1, t2);
      n_sign = 1.0f;
    }

    if(t1 > tmin)
    {
      tmin = t1;
      hit_normal = axis_dir * n_sign;
    }
    tmax = std::min(tmax, t2);
    return tmin <= tmax;
  };

  if(!slab_axis(ray.origin.x, ray.direction.x, aabb.min.x, aabb.max.x, {1.0f, 0.0f, 0.0f}))
    return false;
  if(!slab_axis(ray.origin.y, ray.direction.y, aabb.min.y, aabb.max.y, {0.0f, 1.0f, 0.0f}))
    return false;
  if(!slab_axis(ray.origin.z, ray.direction.z, aabb.min.z, aabb.max.z, {0.0f, 0.0f, 1.0f}))
    return false;

  out_tmin = tmin;
  out_normal = hit_normal;
  return true;
}

RayHit Vroum3d::Collision::ray_vs_aabb(const Ray &ray, const AABB &aabb, float max_dist)
{
  RayHit res;
  const float dir_len = ray.direction.norm();
  if(dir_len < 1e-8f || max_dist < 0.0f)
    return res;

  Ray unit_ray{ray.origin, ray.direction / dir_len};
  float t = 0.0f;
  vec3 normal(0.0f);
  if(!ray_aabb_slab(unit_ray, aabb, max_dist, t, normal))
    return res;

  res.hit = true;
  res.distance = t;
  res.point = unit_ray.at(t);
  res.normal = normal;
  return res;
}

Contact Vroum3d::Collision::aabb_vs_aabb(const AABB &a, const AABB &b)
{
  Contact c;
  const float ox1 = b.max.x - a.min.x;
  const float ox2 = a.max.x - b.min.x;
  if(ox1 <= 0.0f || ox2 <= 0.0f)
    return c;

  const float oy1 = b.max.y - a.min.y;
  const float oy2 = a.max.y - b.min.y;
  if(oy1 <= 0.0f || oy2 <= 0.0f)
    return c;

  const float oz1 = b.max.z - a.min.z;
  const float oz2 = a.max.z - b.min.z;
  if(oz1 <= 0.0f || oz2 <= 0.0f)
    return c;

  const float dx = ox1 < ox2 ? ox1 : ox2;
  const float nx = ox1 < ox2 ? 1.0f : -1.0f;
  const float dy = oy1 < oy2 ? oy1 : oy2;
  const float ny = oy1 < oy2 ? 1.0f : -1.0f;
  const float dz = oz1 < oz2 ? oz1 : oz2;
  const float nz = oz1 < oz2 ? 1.0f : -1.0f;

  c.hit = true;
  if(dx <= dy && dx <= dz)
  {
    c.depth = dx;
    c.normal = vec3(nx, 0.0f, 0.0f);
  }
  else if(dy <= dz)
  {
    c.depth = dy;
    c.normal = vec3(0.0f, ny, 0.0f);
  }
  else
  {
    c.depth = dz;
    c.normal = vec3(0.0f, 0.0f, nz);
  }
  return c;
}

SweepHit Vroum3d::Collision::sweep_aabb(const AABB &mover, const vec3 &delta, const AABB &target)
{
  SweepHit res;
  const vec3 half = (mover.max - mover.min) * 0.5f;
  const vec3 center = (mover.min + mover.max) * 0.5f;

  AABB expanded;
  expanded.min = target.min - half;
  expanded.max = target.max + half;

  // If already overlapping at t = 0
  if(center.x > expanded.min.x && center.x < expanded.max.x && center.y > expanded.min.y && center.y < expanded.max.y && center.z > expanded.min.z &&
     center.z < expanded.max.z)
  {
    const Contact c = aabb_vs_aabb(mover, target);
    if(c.hit)
    {
      res.hit = true;
      res.toi = 0.0f;
      res.normal = c.normal;
      res.point = center;
      return res;
    }
  }

  if(delta.norm2() < 1e-16f)
    return res;

  float toi = 1.0f;
  vec3 normal(0.0f);
  if(!ray_aabb_slab(Ray{center, delta}, expanded, 1.0f, toi, normal))
    return res;

  // Ignore grazing/touching contacts when moving away
  if((normal.x * delta.x + normal.y * delta.y + normal.z * delta.z) >= 0.0f)
    return res;

  res.hit = true;
  res.toi = toi;
  res.normal = normal;
  res.point = center + delta * toi;
  return res;
}

RayHit Vroum3d::Collision::intersect_ray(const Ray &ray, const Shape &shape, float max_dist)
{
  return std::visit([&](const AABB &box) { return ray_vs_aabb(ray, box, max_dist); }, shape);
}

Contact Vroum3d::Collision::collide_shapes(const Shape &a, const Shape &b)
{
  return std::visit([](const AABB &ba, const AABB &bb) { return aabb_vs_aabb(ba, bb); }, a, b);
}

SweepHit Vroum3d::Collision::sweep_shape(const Shape &mover, const vec3 &delta, const Shape &target)
{
  return std::visit([&](const AABB &ma, const AABB &tb) { return sweep_aabb(ma, delta, tb); }, mover, target);
}
