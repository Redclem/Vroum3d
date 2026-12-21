#ifndef VROUM3D_COLLISION_TRIANGLE_MESH_H_INCLUDED
#define VROUM3D_COLLISION_TRIANGLE_MESH_H_INCLUDED

#include "bvh.h"
#include "shapes.h"

#include <vector>

namespace Vroum3d::Collision
{

/**
 * Static triangle-soup collider backed by an internal DynamicBvh for fast raycast,
 * overlap, and swept-shape queries against arbitrary world/ramp geometry.
 */
class TriangleMesh {
public:
  TriangleMesh() = default;
  explicit TriangleMesh(std::vector<Triangle> triangles);

  void build(std::vector<Triangle> triangles);

  const std::vector<Triangle> &triangles() const { return m_triangles; }
  const DynamicBvh &bvh() const { return m_bvh; }
  const Math::AABB &aabb() const { return m_aabb; }

  RayHit raycast(const Ray &ray, float max_dist) const;
  Contact collide(const Shape &other) const;
  SweepHit sweep(const Shape &mover, const Math::vec3 &delta) const;

private:
  std::vector<Triangle> m_triangles;
  DynamicBvh m_bvh;
  Math::AABB m_aabb;
};

} // namespace Vroum3d::Collision

#endif
