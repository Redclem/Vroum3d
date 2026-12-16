#ifndef VROUM3D_COLLISION_BVH_H_INCLUDED
#define VROUM3D_COLLISION_BVH_H_INCLUDED

#include "shapes.h"

#include <cstdint>
#include <vector>

namespace Vroum3d::Collision
{

/**
 * Dynamic AABB Tree (BVH) supporting O(log N) incremental insert, remove, fat-AABB update,
 * AABB overlap queries, and front-to-back pruned raycasts.
 */
class DynamicBvh {
public:
  static constexpr std::uint32_t c_null_node = 0xFFFFFFFFu;

  std::uint32_t insert(const Math::AABB &aabb, std::uint32_t payload, float fat_margin = 0.1f);
  void remove(std::uint32_t node_id);
  bool update(std::uint32_t node_id, const Math::AABB &new_aabb, float fat_margin = 0.1f);
  void clear();

  const Math::AABB &node_aabb(std::uint32_t node_id) const { return m_nodes[node_id].box; }

  template<typename Fn>
  void query_aabb(const Math::AABB &aabb, Fn &&cb) const;

  template<typename HitDistFn>
  void raycast(const Ray &ray, float max_dist, HitDistFn &&hit_cb) const;

private:
  struct Node
  {
    Math::AABB box;
    std::uint32_t parent = c_null_node;
    std::uint32_t left = c_null_node;
    std::uint32_t right = c_null_node;
    std::uint32_t next_free = c_null_node;
    std::int32_t height = -1;
    std::uint32_t payload = 0;

    bool is_leaf() const { return left == c_null_node; }
  };

  std::uint32_t allocate_node();
  void free_node(std::uint32_t node_id);
  void insert_leaf(std::uint32_t leaf);
  void remove_leaf(std::uint32_t leaf);
  std::uint32_t balance(std::uint32_t idx);

  std::vector<Node> m_nodes;
  std::uint32_t m_root = c_null_node;
  std::uint32_t m_free_head = c_null_node;
};

template<typename Fn>
void DynamicBvh::query_aabb(const Math::AABB &aabb, Fn &&cb) const
{
  if(m_root == c_null_node)
    return;

  std::vector<std::uint32_t> stack;
  stack.reserve(64);
  stack.push_back(m_root);

  while(!stack.empty())
  {
    const std::uint32_t id = stack.back();
    stack.pop_back();
    const Node &n = m_nodes[id];
    if(!aabb_overlaps(n.box, aabb))
      continue;

    if(n.is_leaf())
    {
      if(!cb(n.payload))
        return;
    }
    else
    {
      stack.push_back(n.left);
      stack.push_back(n.right);
    }
  }
}

template<typename HitDistFn>
void DynamicBvh::raycast(const Ray &ray, float max_dist, HitDistFn &&hit_cb) const
{
  if(m_root == c_null_node || max_dist < 0.0f)
    return;

  const float dir_len = ray.direction.norm();
  if(dir_len < 1e-8f)
    return;

  const Ray unit_ray{ray.origin, ray.direction / dir_len};
  float best_dist = max_dist;

  struct StackItem
  {
    std::uint32_t id;
    float tmin;
  };
  std::vector<StackItem> stack;
  stack.reserve(64);

  float root_t = 0.0f;
  Math::vec3 dummy_n(0.0f);
  if(!ray_aabb_slab(unit_ray, m_nodes[m_root].box, best_dist, root_t, dummy_n))
    return;

  stack.push_back({m_root, root_t});

  while(!stack.empty())
  {
    const StackItem item = stack.back();
    stack.pop_back();
    if(item.tmin > best_dist)
      continue;

    const Node &n = m_nodes[item.id];
    if(n.is_leaf())
    {
      const float new_best = hit_cb(n.payload, best_dist);
      if(new_best < best_dist)
        best_dist = new_best;
    }
    else
    {
      float tl = 0.0f, tr = 0.0f;
      const bool hit_l = ray_aabb_slab(unit_ray, m_nodes[n.left].box, best_dist, tl, dummy_n);
      const bool hit_r = ray_aabb_slab(unit_ray, m_nodes[n.right].box, best_dist, tr, dummy_n);

      if(hit_l && hit_r)
      {
        // Push farther child first so closer child is popped first
        if(tl < tr)
        {
          stack.push_back({n.right, tr});
          stack.push_back({n.left, tl});
        }
        else
        {
          stack.push_back({n.left, tl});
          stack.push_back({n.right, tr});
        }
      }
      else if(hit_l)
        stack.push_back({n.left, tl});
      else if(hit_r)
        stack.push_back({n.right, tr});
    }
  }
}

} // namespace Vroum3d::Collision

#endif
