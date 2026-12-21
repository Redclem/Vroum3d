#include "triangle_mesh.h"

#include <algorithm>

using namespace Vroum3d::Math;
using namespace Vroum3d::Collision;

TriangleMesh::TriangleMesh(std::vector<Triangle> triangles)
{
  build(std::move(triangles));
}

void TriangleMesh::build(std::vector<Triangle> triangles)
{
  m_triangles = std::move(triangles);
  m_bvh.clear();
  m_aabb = AABB();

  for(std::uint32_t i = 0; i < std::uint32_t(m_triangles.size()); ++i)
  {
    const AABB tb = bounding_aabb(Shape{m_triangles[i]});
    m_aabb.merge_in(tb);
    m_bvh.insert(tb, i, 0.0f);
  }
}

RayHit TriangleMesh::raycast(const Ray &ray, float max_dist) const
{
  RayHit best;
  m_bvh.raycast(ray, max_dist, [&](std::uint32_t tri_idx, float cur_best) -> float {
    RayHit h = ray_vs_triangle(ray, m_triangles[tri_idx], cur_best);
    if(h.hit && h.distance < cur_best)
    {
      best = h;
      return h.distance;
    }
    return cur_best;
  });
  return best;
}

Contact TriangleMesh::collide(const Shape &other) const
{
  Contact deepest;
  const AABB query = bounding_aabb(other);
  m_bvh.query_aabb(query, [&](std::uint32_t tri_idx) -> bool {
    Contact c = collide_shapes(other, Shape{m_triangles[tri_idx]});
    if(c.hit && (!deepest.hit || c.depth > deepest.depth))
      deepest = c;
    return true;
  });
  return deepest;
}

SweepHit TriangleMesh::sweep(const Shape &mover, const vec3 &delta) const
{
  const AABB start_box = bounding_aabb(mover);
  const AABB end_box = bounding_aabb(translate_shape(mover, delta));
  const AABB swept = aabb_expand(aabb_merge(start_box, end_box), 1e-3f);

  std::vector<std::uint32_t> candidates;
  m_bvh.query_aabb(swept, [&](std::uint32_t tri_idx) -> bool {
    candidates.push_back(tri_idx);
    return true;
  });

  SweepHit best;
  for(std::uint32_t tri_idx: candidates)
  {
    SweepHit h = sweep_shape(mover, delta, Shape{m_triangles[tri_idx]});
    if(h.hit && h.toi < best.toi)
      best = h;
  }
  return best;
}
