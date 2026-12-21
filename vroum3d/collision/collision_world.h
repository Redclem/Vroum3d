#ifndef VROUM3D_COLLISION_WORLD_H_INCLUDED
#define VROUM3D_COLLISION_WORLD_H_INCLUDED

#include "bvh.h"
#include "shapes.h"

#include <cstdint>
#include <vector>

namespace Vroum3d::Collision
{

using ColliderId = std::uint32_t;

struct MoveResult
{
  Math::vec3 displacement{0.0f, 0.0f, 0.0f};
  Math::vec3 remaining_velocity{0.0f, 0.0f, 0.0f};
  bool on_floor = false;
  bool on_wall = false;
  bool on_ceiling = false;
  std::vector<SweepHit> hits;
};

/**
 * Spatial collision world backed by a DynamicBvh, supporting raycast interaction
 * queries, overlap tests, continuous shape casts, and swept move_and_slide.
 */
class CollisionWorld {
public:
  ColliderId add(const Shape &shape, std::uint32_t layer = 1, std::uint64_t user_data = 0);
  ColliderId add_triangle_mesh(std::vector<Triangle> triangles, std::uint32_t layer = 1, std::uint64_t user_data = 0);
  void remove(ColliderId id);
  bool valid(ColliderId id) const;

  void set_shape(ColliderId id, const Shape &shape);
  void translate(ColliderId id, const Math::vec3 &delta);
  void set_layer(ColliderId id, std::uint32_t layer);
  void set_user_data(ColliderId id, std::uint64_t user_data);

  const Shape &shape(ColliderId id) const { return m_entries[id].shape; }
  std::uint32_t layer(ColliderId id) const { return m_entries[id].layer; }
  std::uint64_t user_data(ColliderId id) const { return m_entries[id].user_data; }

  RayHit raycast(const Ray &ray, float max_dist = 1000.0f, std::uint32_t mask = 0xFFFFFFFFu, ColliderId ignore = c_invalid_collider) const;
  std::vector<ColliderId> query_overlaps(const Shape &shape, std::uint32_t mask = 0xFFFFFFFFu, ColliderId ignore = c_invalid_collider) const;
  SweepHit cast_shape(const Shape &shape, const Math::vec3 &delta, std::uint32_t mask = 0xFFFFFFFFu, ColliderId ignore = c_invalid_collider) const;

  MoveResult move_and_slide(ColliderId id, const Math::vec3 &velocity, float dt, std::uint32_t mask = 0xFFFFFFFFu, float floor_normal_y = 0.7f,
                            std::uint32_t max_slides = 4);
  bool is_on_collider(ColliderId id, ColliderId target_id, float max_distance = 0.05f, float floor_normal_y = 0.7f) const;

  void clear();

private:
  struct Entry
  {
    Shape shape;
    std::uint32_t bvh_node = DynamicBvh::c_null_node;
    std::uint32_t layer = 1;
    std::uint64_t user_data = 0;
    bool active = false;
  };

  DynamicBvh m_bvh;
  std::vector<Entry> m_entries;
  std::vector<ColliderId> m_free_ids;
};

} // namespace Vroum3d::Collision

#endif
