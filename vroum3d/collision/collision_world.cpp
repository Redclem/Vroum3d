#include "collision_world.h"

#include "triangle_mesh.h"

#include <algorithm>
#include <cmath>

using namespace Vroum3d::Math;
using namespace Vroum3d::Collision;

ColliderId CollisionWorld::add(const Shape &shape, std::uint32_t layer, std::uint64_t user_data)
{
  ColliderId id = c_invalid_collider;
  if(!m_free_ids.empty())
  {
    id = m_free_ids.back();
    m_free_ids.pop_back();
  }
  else
  {
    id = ColliderId(m_entries.size());
    m_entries.emplace_back();
  }

  Entry &e = m_entries[id];
  e.shape = shape;
  e.layer = layer;
  e.user_data = user_data;
  e.active = true;
  e.bvh_node = m_bvh.insert(bounding_aabb(shape), id);
  return id;
}

ColliderId CollisionWorld::add_triangle_mesh(std::vector<Triangle> triangles, std::uint32_t layer, std::uint64_t user_data)
{
  if(triangles.empty())
    return c_invalid_collider;
  return add(std::make_shared<const TriangleMesh>(std::move(triangles)), layer, user_data);
}

void CollisionWorld::remove(ColliderId id)
{
  if(!valid(id))
    return;
  Entry &e = m_entries[id];
  m_bvh.remove(e.bvh_node);
  e.bvh_node = DynamicBvh::c_null_node;
  e.active = false;
  m_free_ids.push_back(id);
}

bool CollisionWorld::valid(ColliderId id) const
{
  return id < m_entries.size() && m_entries[id].active;
}

void CollisionWorld::set_shape(ColliderId id, const Shape &shape)
{
  if(!valid(id))
    return;
  Entry &e = m_entries[id];
  e.shape = shape;
  m_bvh.update(e.bvh_node, bounding_aabb(shape));
}

void CollisionWorld::translate(ColliderId id, const vec3 &delta)
{
  if(!valid(id))
    return;
  set_shape(id, translate_shape(m_entries[id].shape, delta));
}

void CollisionWorld::set_layer(ColliderId id, std::uint32_t layer)
{
  if(valid(id))
    m_entries[id].layer = layer;
}

void CollisionWorld::set_user_data(ColliderId id, std::uint64_t user_data)
{
  if(valid(id))
    m_entries[id].user_data = user_data;
}

RayHit CollisionWorld::raycast(const Ray &ray, float max_dist, std::uint32_t mask, ColliderId ignore) const
{
  RayHit best;
  m_bvh.raycast(ray, max_dist, [&](std::uint32_t id, float cur_best) -> float {
    if(id == ignore || !valid(id))
      return cur_best;
    const Entry &e = m_entries[id];
    if((e.layer & mask) == 0)
      return cur_best;

    RayHit h = intersect_ray(ray, e.shape, cur_best);
    if(h.hit && h.distance < cur_best)
    {
      h.collider_id = id;
      h.user_data = e.user_data;
      best = h;
      return h.distance;
    }
    return cur_best;
  });
  return best;
}

std::vector<ColliderId> CollisionWorld::query_overlaps(const Shape &shape, std::uint32_t mask, ColliderId ignore) const
{
  std::vector<ColliderId> result;
  const AABB query_box = bounding_aabb(shape);
  m_bvh.query_aabb(query_box, [&](std::uint32_t id) -> bool {
    if(id == ignore || !valid(id))
      return true;
    const Entry &e = m_entries[id];
    if((e.layer & mask) == 0)
      return true;
    if(collide_shapes(shape, e.shape).hit)
      result.push_back(id);
    return true;
  });
  return result;
}

SweepHit CollisionWorld::cast_shape(const Shape &shape, const vec3 &delta, std::uint32_t mask, ColliderId ignore) const
{
  SweepHit best;
  const AABB start_box = bounding_aabb(shape);
  const AABB end_box = bounding_aabb(translate_shape(shape, delta));
  const AABB swept_box = aabb_expand(aabb_merge(start_box, end_box), 1e-3f);

  m_bvh.query_aabb(swept_box, [&](std::uint32_t id) -> bool {
    if(id == ignore || !valid(id))
      return true;
    const Entry &e = m_entries[id];
    if((e.layer & mask) == 0)
      return true;

    SweepHit h = sweep_shape(shape, delta, e.shape);
    if(h.hit && h.toi < best.toi)
    {
      h.collider_id = id;
      h.user_data = e.user_data;
      best = h;
    }
    return true;
  });
  return best;
}

MoveResult CollisionWorld::move_and_slide(ColliderId id, const vec3 &velocity, float dt, std::uint32_t mask, float floor_normal_y, std::uint32_t max_slides)
{
  MoveResult res;
  res.remaining_velocity = velocity;
  if(!valid(id) || dt <= 0.0f)
    return res;

  constexpr float c_skin = 1e-4f;
  Shape cur_shape = m_entries[id].shape;
  vec3 remaining_delta = velocity * dt;

  // Initial depenetration if starting overlapping any solid collider
  const AABB init_box = bounding_aabb(cur_shape);
  m_bvh.query_aabb(init_box, [&](std::uint32_t other_id) -> bool {
    if(other_id == id || !valid(other_id))
      return true;
    const Entry &e = m_entries[other_id];
    if((e.layer & mask) == 0)
      return true;
    Contact c = collide_shapes(cur_shape, e.shape);
    if(c.hit && c.depth > 0.0f)
    {
      const vec3 push = c.normal * (c.depth + c_skin);
      cur_shape = translate_shape(cur_shape, push);
      res.displacement += push;
    }
    return true;
  });

  for(std::uint32_t step = 0; step < max_slides; ++step)
  {
    const float rem_len = remaining_delta.norm();
    if(rem_len < 1e-6f)
      break;

    SweepHit hit = cast_shape(cur_shape, remaining_delta, mask, id);
    if(!hit.hit)
    {
      cur_shape = translate_shape(cur_shape, remaining_delta);
      res.displacement += remaining_delta;
      break;
    }

    const float safe_t = std::max(0.0f, hit.toi - (c_skin / rem_len));
    const vec3 step_move = remaining_delta * safe_t;
    cur_shape = translate_shape(cur_shape, step_move);
    res.displacement += step_move;

    if(hit.normal.y >= floor_normal_y)
      res.on_floor = true;
    else if(hit.normal.y <= -floor_normal_y)
      res.on_ceiling = true;
    else
      res.on_wall = true;

    res.hits.push_back(hit);

    // Prevent stationary characters from sliding down walkable ramps under gravity alone
    if(hit.normal.y >= floor_normal_y && std::abs(velocity.x) < 1e-6f && std::abs(velocity.z) < 1e-6f)
    {
      remaining_delta = vec3(0.0f);
      res.remaining_velocity = vec3(0.0f);
      break;
    }

    remaining_delta *= (1.0f - safe_t);
    const float d_proj = remaining_delta.x * hit.normal.x + remaining_delta.y * hit.normal.y + remaining_delta.z * hit.normal.z;
    if(d_proj < 0.0f)
      remaining_delta -= hit.normal * d_proj;

    const float v_proj = res.remaining_velocity.x * hit.normal.x + res.remaining_velocity.y * hit.normal.y + res.remaining_velocity.z * hit.normal.z;
    if(v_proj < 0.0f)
      res.remaining_velocity -= hit.normal * v_proj;
  }

  set_shape(id, cur_shape);
  return res;
}

bool CollisionWorld::is_on_collider(ColliderId id, ColliderId target_id, float max_distance, float floor_normal_y) const
{
  if(!valid(id) || !valid(target_id) || id == target_id || max_distance <= 0.0f)
    return false;

  const SweepHit hit = sweep_shape(m_entries[id].shape, vec3(0.0f, -max_distance, 0.0f), m_entries[target_id].shape);
  return hit.hit && hit.normal.y >= floor_normal_y;
}

void CollisionWorld::clear()
{
  m_bvh.clear();
  m_entries.clear();
  m_free_ids.clear();
}
