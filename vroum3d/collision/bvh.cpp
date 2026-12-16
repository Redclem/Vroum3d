#include "bvh.h"

#include <algorithm>

using namespace Vroum3d::Math;
using namespace Vroum3d::Collision;

std::uint32_t DynamicBvh::allocate_node()
{
  if(m_free_head != c_null_node)
  {
    const std::uint32_t id = m_free_head;
    m_free_head = m_nodes[id].next_free;
    m_nodes[id] = Node{};
    m_nodes[id].height = 0;
    return id;
  }
  const std::uint32_t id = std::uint32_t(m_nodes.size());
  m_nodes.emplace_back();
  m_nodes[id].height = 0;
  return id;
}

void DynamicBvh::free_node(std::uint32_t node_id)
{
  m_nodes[node_id].next_free = m_free_head;
  m_nodes[node_id].height = -1;
  m_free_head = node_id;
}

std::uint32_t DynamicBvh::insert(const AABB &aabb, std::uint32_t payload, float fat_margin)
{
  const std::uint32_t leaf = allocate_node();
  m_nodes[leaf].box = aabb_expand(aabb, fat_margin);
  m_nodes[leaf].payload = payload;
  m_nodes[leaf].height = 0;
  insert_leaf(leaf);
  return leaf;
}

void DynamicBvh::remove(std::uint32_t node_id)
{
  if(node_id >= m_nodes.size() || m_nodes[node_id].height < 0)
    return;
  remove_leaf(node_id);
  free_node(node_id);
}

bool DynamicBvh::update(std::uint32_t node_id, const AABB &new_aabb, float fat_margin)
{
  if(aabb_contains(m_nodes[node_id].box, new_aabb))
    return false;

  remove_leaf(node_id);
  m_nodes[node_id].box = aabb_expand(new_aabb, fat_margin);
  insert_leaf(node_id);
  return true;
}

void DynamicBvh::clear()
{
  m_nodes.clear();
  m_root = c_null_node;
  m_free_head = c_null_node;
}

void DynamicBvh::insert_leaf(std::uint32_t leaf)
{
  if(m_root == c_null_node)
  {
    m_root = leaf;
    m_nodes[m_root].parent = c_null_node;
    return;
  }

  const AABB leaf_box = m_nodes[leaf].box;
  std::uint32_t index = m_root;
  while(!m_nodes[index].is_leaf())
  {
    const std::uint32_t left = m_nodes[index].left;
    const std::uint32_t right = m_nodes[index].right;
    const float area = aabb_surface_area(m_nodes[index].box);

    const AABB combined = aabb_merge(m_nodes[index].box, leaf_box);
    const float combined_area = aabb_surface_area(combined);
    const float cost = 2.0f * combined_area;
    const float inheritance_cost = 2.0f * (combined_area - area);

    auto child_cost = [&](std::uint32_t c) {
      const AABB merged = aabb_merge(leaf_box, m_nodes[c].box);
      const float new_area = aabb_surface_area(merged);
      if(m_nodes[c].is_leaf())
        return new_area + inheritance_cost;
      return (new_area - aabb_surface_area(m_nodes[c].box)) + inheritance_cost;
    };

    const float cost_l = child_cost(left);
    const float cost_r = child_cost(right);

    if(cost < cost_l && cost < cost_r)
      break;

    index = (cost_l < cost_r) ? left : right;
  }

  const std::uint32_t sibling = index;
  const std::uint32_t old_parent = m_nodes[sibling].parent;
  const std::uint32_t new_parent = allocate_node();
  m_nodes[new_parent].parent = old_parent;
  m_nodes[new_parent].box = aabb_merge(leaf_box, m_nodes[sibling].box);
  m_nodes[new_parent].height = m_nodes[sibling].height + 1;

  if(old_parent != c_null_node)
  {
    if(m_nodes[old_parent].left == sibling)
      m_nodes[old_parent].left = new_parent;
    else
      m_nodes[old_parent].right = new_parent;
  }
  else
  {
    m_root = new_parent;
  }

  m_nodes[new_parent].left = sibling;
  m_nodes[new_parent].right = leaf;
  m_nodes[sibling].parent = new_parent;
  m_nodes[leaf].parent = new_parent;

  index = m_nodes[leaf].parent;
  while(index != c_null_node)
  {
    index = balance(index);
    const std::uint32_t left = m_nodes[index].left;
    const std::uint32_t right = m_nodes[index].right;
    m_nodes[index].height = 1 + std::max(m_nodes[left].height, m_nodes[right].height);
    m_nodes[index].box = aabb_merge(m_nodes[left].box, m_nodes[right].box);
    index = m_nodes[index].parent;
  }
}

void DynamicBvh::remove_leaf(std::uint32_t leaf)
{
  if(leaf == m_root)
  {
    m_root = c_null_node;
    return;
  }

  const std::uint32_t parent = m_nodes[leaf].parent;
  const std::uint32_t grand_parent = m_nodes[parent].parent;
  const std::uint32_t sibling = (m_nodes[parent].left == leaf) ? m_nodes[parent].right : m_nodes[parent].left;

  if(grand_parent != c_null_node)
  {
    if(m_nodes[grand_parent].left == parent)
      m_nodes[grand_parent].left = sibling;
    else
      m_nodes[grand_parent].right = sibling;
    m_nodes[sibling].parent = grand_parent;
    free_node(parent);

    std::uint32_t index = grand_parent;
    while(index != c_null_node)
    {
      index = balance(index);
      const std::uint32_t left = m_nodes[index].left;
      const std::uint32_t right = m_nodes[index].right;
      m_nodes[index].box = aabb_merge(m_nodes[left].box, m_nodes[right].box);
      m_nodes[index].height = 1 + std::max(m_nodes[left].height, m_nodes[right].height);
      index = m_nodes[index].parent;
    }
  }
  else
  {
    m_root = sibling;
    m_nodes[sibling].parent = c_null_node;
    free_node(parent);
  }
}

std::uint32_t DynamicBvh::balance(std::uint32_t iA)
{
  Node &A = m_nodes[iA];
  if(A.is_leaf() || A.height < 2)
    return iA;

  const std::uint32_t iB = A.left;
  const std::uint32_t iC = A.right;
  const std::int32_t bal = m_nodes[iC].height - m_nodes[iB].height;

  auto rotate = [&](std::uint32_t up, std::uint32_t down, bool up_is_right) {
    const std::uint32_t iF = m_nodes[up].left;
    const std::uint32_t iG = m_nodes[up].right;

    m_nodes[up].left = iA;
    m_nodes[up].parent = m_nodes[iA].parent;
    m_nodes[iA].parent = up;

    if(m_nodes[up].parent != c_null_node)
    {
      if(m_nodes[m_nodes[up].parent].left == iA)
        m_nodes[m_nodes[up].parent].left = up;
      else
        m_nodes[m_nodes[up].parent].right = up;
    }
    else
      m_root = up;

    if(m_nodes[iF].height > m_nodes[iG].height)
    {
      m_nodes[up].right = iF;
      if(up_is_right)
        m_nodes[iA].right = iG;
      else
        m_nodes[iA].left = iG;
      m_nodes[iG].parent = iA;
      m_nodes[iA].box = aabb_merge(m_nodes[down].box, m_nodes[iG].box);
      m_nodes[up].box = aabb_merge(m_nodes[iA].box, m_nodes[iF].box);
      m_nodes[iA].height = 1 + std::max(m_nodes[down].height, m_nodes[iG].height);
      m_nodes[up].height = 1 + std::max(m_nodes[iA].height, m_nodes[iF].height);
    }
    else
    {
      m_nodes[up].right = iG;
      if(up_is_right)
        m_nodes[iA].right = iF;
      else
        m_nodes[iA].left = iF;
      m_nodes[iF].parent = iA;
      m_nodes[iA].box = aabb_merge(m_nodes[down].box, m_nodes[iF].box);
      m_nodes[up].box = aabb_merge(m_nodes[iA].box, m_nodes[iG].box);
      m_nodes[iA].height = 1 + std::max(m_nodes[down].height, m_nodes[iF].height);
      m_nodes[up].height = 1 + std::max(m_nodes[iA].height, m_nodes[iG].height);
    }
    return up;
  };

  if(bal > 1)
    return rotate(iC, iB, true);
  if(bal < -1)
    return rotate(iB, iC, false);

  return iA;
}
