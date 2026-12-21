#include "shapes.h"

#include "triangle_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

using namespace Vroum3d::Math;
using namespace Vroum3d::Collision;

namespace
{

inline float dot3(const vec3 &a, const vec3 &b)
{
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline vec3 safe_norm(const vec3 &v, const vec3 &fallback = vec3(0.0f, 1.0f, 0.0f))
{
  const float len = v.norm();
  return len > 1e-8f ? (v / len) : fallback;
}

vec3 closest_point_on_triangle(const vec3 &p, const Triangle &tri)
{
  const vec3 ab = tri.b - tri.a;
  const vec3 ac = tri.c - tri.a;
  const vec3 ap = p - tri.a;

  const float d1 = dot3(ab, ap);
  const float d2 = dot3(ac, ap);
  if(d1 <= 0.0f && d2 <= 0.0f)
    return tri.a;

  const vec3 bp = p - tri.b;
  const float d3 = dot3(ab, bp);
  const float d4 = dot3(ac, bp);
  if(d3 >= 0.0f && d4 <= d3)
    return tri.b;

  const float vc = d1 * d4 - d3 * d2;
  if(vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
  {
    const float v = d1 / (d1 - d3);
    return tri.a + ab * v;
  }

  const vec3 cp = p - tri.c;
  const float d5 = dot3(ab, cp);
  const float d6 = dot3(ac, cp);
  if(d6 >= 0.0f && d5 <= d6)
    return tri.c;

  const float vb = d5 * d2 - d1 * d6;
  if(vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
  {
    const float w = d2 / (d2 - d6);
    return tri.a + ac * w;
  }

  const float va = d3 * d6 - d5 * d4;
  if(va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
  {
    const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
    return tri.b + (tri.c - tri.b) * w;
  }

  const float denom = 1.0f / (va + vb + vc);
  const float v = vb * denom;
  const float w = vc * denom;
  return tri.a + ab * v + ac * w;
}

vec3 closest_point_on_segment_2d_xz(float px, float pz, const vec3 &a, const vec3 &b)
{
  const float dx = b.x - a.x;
  const float dz = b.z - a.z;
  const float len2 = dx * dx + dz * dz;
  if(len2 < 1e-12f)
    return a;
  const float t = std::clamp(((px - a.x) * dx + (pz - a.z) * dz) / len2, 0.0f, 1.0f);
  return a + (b - a) * t;
}

bool point_in_poly_xz(float px, float pz, const vec3* pts, std::size_t n)
{
  bool inside = false;
  for(std::size_t i = 0, j = n - 1; i < n; j = i++)
  {
    const float xi = pts[i].x, zi = pts[i].z;
    const float xj = pts[j].x, zj = pts[j].z;
    if(((zi > pz) != (zj > pz)) && (px < (xj - xi) * (pz - zi) / ((zj - zi) + 1e-12f) + xi))
      inside = !inside;
  }
  return inside;
}

std::size_t clip_poly_y(const vec3* in, std::size_t in_n, float plane_y, bool keep_above, vec3* out)
{
  if(in_n == 0)
    return 0;
  std::size_t out_n = 0;
  for(std::size_t i = 0; i < in_n; ++i)
  {
    const vec3 &a = in[i];
    const vec3 &b = in[(i + 1) % in_n];
    const bool a_in = keep_above ? (a.y >= plane_y) : (a.y <= plane_y);
    const bool b_in = keep_above ? (b.y >= plane_y) : (b.y <= plane_y);

    if(a_in && b_in)
    {
      out[out_n++] = b;
    }
    else if(a_in && !b_in)
    {
      const float t = (plane_y - a.y) / (b.y - a.y);
      out[out_n++] = a + (b - a) * t;
    }
    else if(!a_in && b_in)
    {
      const float t = (plane_y - a.y) / (b.y - a.y);
      out[out_n++] = a + (b - a) * t;
      out[out_n++] = b;
    }
  }
  return out_n;
}

Contact sphere_vs_sphere(const Sphere &a, const Sphere &b)
{
  Contact c;
  const vec3 d = a.center - b.center;
  const float r_sum = a.radius + b.radius;
  const float dist2 = d.norm2();
  if(dist2 >= r_sum * r_sum)
    return c;

  const float dist = std::sqrt(dist2);
  c.hit = true;
  c.depth = r_sum - dist;
  c.normal = dist > 1e-6f ? (d / dist) : vec3(0.0f, 1.0f, 0.0f);
  return c;
}

Contact sphere_vs_aabb(const Sphere &s, const AABB &b)
{
  Contact c;
  const vec3 q(std::clamp(s.center.x, b.min.x, b.max.x), std::clamp(s.center.y, b.min.y, b.max.y), std::clamp(s.center.z, b.min.z, b.max.z));
  const vec3 d = s.center - q;
  const float dist2 = d.norm2();
  if(dist2 >= s.radius * s.radius)
    return c;

  if(dist2 > 1e-10f)
  {
    const float dist = std::sqrt(dist2);
    c.hit = true;
    c.depth = s.radius - dist;
    c.normal = d / dist;
    return c;
  }

  // Sphere center is inside AABB: push out along nearest face
  AABB pt_box;
  pt_box.min = s.center;
  pt_box.max = s.center;
  c = aabb_vs_aabb(pt_box, b);
  c.depth += s.radius;
  return c;
}

Contact sphere_vs_cylinder(const Sphere &s, const Cylinder &cyl)
{
  Contact c;
  const float cyl_top = cyl.base_center.y + cyl.height;
  const float cy = std::clamp(s.center.y, cyl.base_center.y, cyl_top);
  const float dx = s.center.x - cyl.base_center.x;
  const float dz = s.center.z - cyl.base_center.z;
  const float xz2 = dx * dx + dz * dz;

  vec3 q(cyl.base_center.x, cy, cyl.base_center.z);
  if(xz2 > cyl.radius * cyl.radius)
  {
    const float inv = cyl.radius / std::sqrt(xz2);
    q.x += dx * inv;
    q.z += dz * inv;
  }
  else
  {
    q.x = s.center.x;
    q.z = s.center.z;
  }

  const vec3 d = s.center - q;
  const float dist2 = d.norm2();
  if(dist2 >= s.radius * s.radius)
    return c;

  if(dist2 > 1e-10f)
  {
    const float dist = std::sqrt(dist2);
    c.hit = true;
    c.depth = s.radius - dist;
    c.normal = d / dist;
    return c;
  }

  // Center is inside cylinder: choose smallest push-out
  const float rad_pen = cyl.radius - std::sqrt(xz2);
  const float top_pen = cyl_top - s.center.y;
  const float bot_pen = s.center.y - cyl.base_center.y;
  c.hit = true;
  if(rad_pen <= top_pen && rad_pen <= bot_pen)
  {
    const float xz = std::sqrt(xz2);
    c.normal = xz > 1e-6f ? vec3(dx / xz, 0.0f, dz / xz) : vec3(1.0f, 0.0f, 0.0f);
    c.depth = rad_pen + s.radius;
  }
  else if(top_pen <= bot_pen)
  {
    c.normal = vec3(0.0f, 1.0f, 0.0f);
    c.depth = top_pen + s.radius;
  }
  else
  {
    c.normal = vec3(0.0f, -1.0f, 0.0f);
    c.depth = bot_pen + s.radius;
  }
  return c;
}

Contact sphere_vs_triangle(const Sphere &s, const Triangle &tri)
{
  Contact c;
  const vec3 q = closest_point_on_triangle(s.center, tri);
  const vec3 d = s.center - q;
  const float dist2 = d.norm2();
  if(dist2 >= s.radius * s.radius)
    return c;

  const float dist = std::sqrt(dist2);
  c.hit = true;
  c.depth = s.radius - dist;
  c.normal = dist > 1e-6f ? (d / dist) : tri.normal();
  return c;
}

Contact cylinder_vs_aabb(const Cylinder &cyl, const AABB &b)
{
  Contact c;
  const float cyl_top = cyl.base_center.y + cyl.height;
  const float oy1 = b.max.y - cyl.base_center.y;
  const float oy2 = cyl_top - b.min.y;
  if(oy1 <= 0.0f || oy2 <= 0.0f)
    return c;

  const float qx = std::clamp(cyl.base_center.x, b.min.x, b.max.x);
  const float qz = std::clamp(cyl.base_center.z, b.min.z, b.max.z);
  const float dx = cyl.base_center.x - qx;
  const float dz = cyl.base_center.z - qz;
  const float xz2 = dx * dx + dz * dz;
  if(xz2 >= cyl.radius * cyl.radius)
    return c;

  const float dy = oy1 < oy2 ? oy1 : oy2;
  const float ny = oy1 < oy2 ? 1.0f : -1.0f;

  if(xz2 > 1e-10f)
  {
    const float dist = std::sqrt(xz2);
    const float rad_depth = cyl.radius - dist;
    c.hit = true;
    if(dy < rad_depth)
    {
      c.depth = dy;
      c.normal = vec3(0.0f, ny, 0.0f);
    }
    else
    {
      c.depth = rad_depth;
      c.normal = vec3(dx / dist, 0.0f, dz / dist);
    }
    return c;
  }

  // Cylinder center XZ is inside AABB XZ
  const float ox1 = b.max.x - cyl.base_center.x;
  const float ox2 = cyl.base_center.x - b.min.x;
  const float oz1 = b.max.z - cyl.base_center.z;
  const float oz2 = cyl.base_center.z - b.min.z;
  const float rx = (ox1 < ox2 ? ox1 : ox2) + cyl.radius;
  const float nx = ox1 < ox2 ? 1.0f : -1.0f;
  const float rz = (oz1 < oz2 ? oz1 : oz2) + cyl.radius;
  const float nz = oz1 < oz2 ? 1.0f : -1.0f;

  c.hit = true;
  if(dy <= rx && dy <= rz)
  {
    c.depth = dy;
    c.normal = vec3(0.0f, ny, 0.0f);
  }
  else if(rx <= rz)
  {
    c.depth = rx;
    c.normal = vec3(nx, 0.0f, 0.0f);
  }
  else
  {
    c.depth = rz;
    c.normal = vec3(0.0f, 0.0f, nz);
  }
  return c;
}

Contact cylinder_vs_cylinder(const Cylinder &a, const Cylinder &b)
{
  Contact c;
  const float a_top = a.base_center.y + a.height;
  const float b_top = b.base_center.y + b.height;
  const float oy1 = b_top - a.base_center.y;
  const float oy2 = a_top - b.base_center.y;
  if(oy1 <= 0.0f || oy2 <= 0.0f)
    return c;

  const float dx = a.base_center.x - b.base_center.x;
  const float dz = a.base_center.z - b.base_center.z;
  const float r_sum = a.radius + b.radius;
  const float xz2 = dx * dx + dz * dz;
  if(xz2 >= r_sum * r_sum)
    return c;

  const float dy = oy1 < oy2 ? oy1 : oy2;
  const float ny = oy1 < oy2 ? 1.0f : -1.0f;
  const float dist = std::sqrt(xz2);
  const float rad_depth = r_sum - dist;

  c.hit = true;
  if(dy < rad_depth)
  {
    c.depth = dy;
    c.normal = vec3(0.0f, ny, 0.0f);
  }
  else
  {
    c.depth = rad_depth;
    c.normal = dist > 1e-6f ? vec3(dx / dist, 0.0f, dz / dist) : vec3(1.0f, 0.0f, 0.0f);
  }
  return c;
}

Contact cylinder_vs_triangle(const Cylinder &cyl, const Triangle &tri)
{
  Contact c;
  const float cyl_base = cyl.base_center.y;
  const float cyl_top = cyl_base + cyl.height;

  const float tri_min_y = std::min({tri.a.y, tri.b.y, tri.c.y});
  const float tri_max_y = std::max({tri.a.y, tri.b.y, tri.c.y});
  if(tri_max_y <= cyl_base || tri_min_y >= cyl_top)
    return c;

  // Clip triangle to [cyl_base, cyl_top]
  std::array<vec3, 8> buf0{tri.a, tri.b, tri.c};
  std::array<vec3, 8> buf1{};
  std::size_t n = clip_poly_y(buf0.data(), 3, cyl_base, true, buf1.data());
  if(n < 3)
    return c;
  n = clip_poly_y(buf1.data(), n, cyl_top, false, buf0.data());
  if(n < 3)
    return c;

  // Find closest XZ point on clipped polygon to cylinder center
  const float cx = cyl.base_center.x;
  const float cz = cyl.base_center.z;
  const bool inside_xz = point_in_poly_xz(cx, cz, buf0.data(), n);

  float best_xz2 = std::numeric_limits<float>::max();
  vec3 best_q = buf0[0];
  if(inside_xz)
  {
    best_xz2 = 0.0f;
    best_q = {cx, buf0[0].y, cz};
  }
  else
  {
    for(std::size_t i = 0; i < n; ++i)
    {
      const vec3 q = closest_point_on_segment_2d_xz(cx, cz, buf0[i], buf0[(i + 1) % n]);
      const float dx = cx - q.x;
      const float dz = cz - q.z;
      const float d2 = dx * dx + dz * dz;
      if(d2 < best_xz2)
      {
        best_xz2 = d2;
        best_q = q;
      }
    }
    if(best_xz2 >= cyl.radius * cyl.radius)
      return c;
  }

  vec3 tri_n = tri.normal();
  const vec3 cyl_mid(cx, cyl_base + cyl.height * 0.5f, cz);
  if(dot3(cyl_mid - tri.a, tri_n) < 0.0f)
    tri_n = -tri_n;

  const float rad_depth = cyl.radius - std::sqrt(best_xz2);

  // Compute vertical overlap of the clipped portion
  float clip_min_y = buf0[0].y, clip_max_y = buf0[0].y;
  for(std::size_t i = 1; i < n; ++i)
  {
    clip_min_y = std::min(clip_min_y, buf0[i].y);
    clip_max_y = std::max(clip_max_y, buf0[i].y);
  }
  const float oy_up = clip_max_y - cyl_base;
  const float oy_down = cyl_top - clip_min_y;
  const float min_oy = std::min(oy_up, oy_down);

  c.hit = true;
  if(std::abs(tri_n.y) > 0.35f)
  {
    // Floor / ramp: push along triangle normal (or +Y if flat)
    const float proj_h = std::abs(tri_n.y) > 0.99f ? min_oy : std::min(min_oy * std::abs(tri_n.y), rad_depth);
    c.normal = tri_n;
    c.depth = proj_h;
  }
  else if(min_oy < rad_depth)
  {
    c.normal = vec3(0.0f, oy_up <= oy_down ? 1.0f : -1.0f, 0.0f);
    c.depth = min_oy;
  }
  else
  {
    const float dist = std::sqrt(best_xz2);
    c.normal = dist > 1e-6f ? vec3((cx - best_q.x) / dist, 0.0f, (cz - best_q.z) / dist) : vec3(tri_n.x, 0.0f, tri_n.z);
    c.normal = safe_norm(vec3(c.normal.x, 0.0f, c.normal.z), vec3(1.0f, 0.0f, 0.0f));
    c.depth = rad_depth;
  }
  return c;
}

Contact aabb_vs_triangle(const AABB &box, const Triangle &tri)
{
  Contact c;
  const vec3 center = (box.min + box.max) * 0.5f;
  const vec3 half = (box.max - box.min) * 0.5f;

  const vec3 v0 = tri.a - center;
  const vec3 v1 = tri.b - center;
  const vec3 v2 = tri.c - center;

  const vec3 e0 = v1 - v0;
  const vec3 e1 = v2 - v1;
  const vec3 e2 = v0 - v2;

  float min_depth = std::numeric_limits<float>::max();
  vec3 best_axis(0.0f, 1.0f, 0.0f);

  auto test_axis = [&](vec3 axis) -> bool {
    const float len = axis.norm();
    if(len < 1e-7f)
      return true;
    axis /= len;

    const float p0 = dot3(v0, axis);
    const float p1 = dot3(v1, axis);
    const float p2 = dot3(v2, axis);
    const float t_min = std::min({p0, p1, p2});
    const float t_max = std::max({p0, p1, p2});
    const float r = half.x * std::abs(axis.x) + half.y * std::abs(axis.y) + half.z * std::abs(axis.z);

    const float overlap = std::min(r - t_min, t_max + r);
    if(overlap <= 0.0f)
      return false;

    if(overlap < min_depth)
    {
      min_depth = overlap;
      // Orient normal from triangle toward AABB center (0)
      const float tri_mid_proj = (t_min + t_max) * 0.5f;
      best_axis = tri_mid_proj > 0.0f ? -axis : axis;
    }
    return true;
  };

  // 3 AABB face normals
  if(!test_axis({1.0f, 0.0f, 0.0f})) return c;
  if(!test_axis({0.0f, 1.0f, 0.0f})) return c;
  if(!test_axis({0.0f, 0.0f, 1.0f})) return c;

  // Triangle normal
  if(!test_axis(cross(e0, e1))) return c;

  // 9 edge-cross axes
  const std::array<vec3, 3> edges{e0, e1, e2};
  const std::array<vec3, 3> box_axes{{{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}}};
  for(const vec3 &ba: box_axes)
    for(const vec3 &ed: edges)
      if(!test_axis(cross(ba, ed)))
        return c;

  c.hit = true;
  c.depth = min_depth;
  c.normal = best_axis;
  return c;
}

inline vec3 obb_axis(const OBB &obb, std::size_t col)
{
  return {obb.axes[0][col], obb.axes[1][col], obb.axes[2][col]};
}

inline vec3 obb_world_to_local(const OBB &obb, const vec3 &v)
{
  return {dot3(v, obb_axis(obb, 0)), dot3(v, obb_axis(obb, 1)), dot3(v, obb_axis(obb, 2))};
}

inline vec3 obb_local_to_world(const OBB &obb, const vec3 &v)
{
  return obb_axis(obb, 0) * v.x + obb_axis(obb, 1) * v.y + obb_axis(obb, 2) * v.z;
}

inline OBB obb_from_world_aabb(const AABB &b)
{
  OBB res;
  res.center = (b.min + b.max) * 0.5f;
  res.half_extents = (b.max - b.min) * 0.5f;
  res.axes = mat3::identity();
  return res;
}

Contact obb_vs_obb(const OBB &a, const OBB &b)
{
  const vec3 d = a.center - b.center;
  const std::array<vec3, 3> ax{obb_axis(a, 0), obb_axis(a, 1), obb_axis(a, 2)};
  const std::array<vec3, 3> bx{obb_axis(b, 0), obb_axis(b, 1), obb_axis(b, 2)};

  float min_overlap = std::numeric_limits<float>::max();
  vec3 best_axis(0.0f, 1.0f, 0.0f);

  auto test_axis = [&](const vec3 &raw_axis) -> bool {
    const float len2 = dot3(raw_axis, raw_axis);
    if(len2 < 1e-10f)
      return true;
    vec3 u = raw_axis / std::sqrt(len2);
    if(dot3(d, u) < 0.0f)
      u = -u;

    const float ra = std::abs(dot3(u, ax[0])) * a.half_extents.x + std::abs(dot3(u, ax[1])) * a.half_extents.y +
                     std::abs(dot3(u, ax[2])) * a.half_extents.z;
    const float rb = std::abs(dot3(u, bx[0])) * b.half_extents.x + std::abs(dot3(u, bx[1])) * b.half_extents.y +
                     std::abs(dot3(u, bx[2])) * b.half_extents.z;
    const float dist = dot3(d, u);
    const float overlap = ra + rb - dist;
    if(overlap <= 0.0f)
      return false;

    if(overlap < min_overlap)
    {
      min_overlap = overlap;
      best_axis = u;
    }
    return true;
  };

  for(int i = 0; i < 3; ++i)
  {
    if(!test_axis(ax[i]))
      return Contact{};
  }
  for(int i = 0; i < 3; ++i)
  {
    if(!test_axis(bx[i]))
      return Contact{};
  }
  for(int i = 0; i < 3; ++i)
  {
    for(int j = 0; j < 3; ++j)
    {
      if(!test_axis(cross(ax[i], bx[j])))
        return Contact{};
    }
  }

  Contact c;
  c.hit = true;
  c.depth = min_overlap;
  c.normal = best_axis;
  return c;
}

Contact sphere_vs_obb(const Sphere &s, const OBB &obb)
{
  const vec3 lc = obb_world_to_local(obb, s.center - obb.center);
  AABB local_box;
  local_box.min = -obb.half_extents;
  local_box.max = obb.half_extents;

  Contact c = sphere_vs_aabb(Sphere{lc, s.radius}, local_box);
  if(c.hit)
    c.normal = safe_norm(obb_local_to_world(obb, c.normal));
  return c;
}

Contact obb_vs_triangle(const OBB &obb, const Triangle &tri)
{
  AABB local_box;
  local_box.min = -obb.half_extents;
  local_box.max = obb.half_extents;

  const Triangle local_tri{
    obb_world_to_local(obb, tri.a - obb.center),
    obb_world_to_local(obb, tri.b - obb.center),
    obb_world_to_local(obb, tri.c - obb.center),
  };

  Contact c = aabb_vs_triangle(local_box, local_tri);
  if(c.hit)
    c.normal = safe_norm(obb_local_to_world(obb, c.normal));
  return c;
}

Contact cylinder_vs_obb(const Cylinder &cyl, const OBB &obb)
{
  const float hh = cyl.height * 0.5f;
  const vec3 cyl_mid(cyl.base_center.x, cyl.base_center.y + hh, cyl.base_center.z);
  const vec3 d = cyl_mid - obb.center;
  const std::array<vec3, 3> bx{obb_axis(obb, 0), obb_axis(obb, 1), obb_axis(obb, 2)};

  float min_overlap = std::numeric_limits<float>::max();
  vec3 best_axis(0.0f, 1.0f, 0.0f);

  auto test_axis = [&](const vec3 &raw_axis) -> bool {
    const float len2 = dot3(raw_axis, raw_axis);
    if(len2 < 1e-10f)
      return true;
    vec3 u = raw_axis / std::sqrt(len2);
    if(dot3(d, u) < 0.0f)
      u = -u;

    const float r_cyl = hh * std::abs(u.y) + cyl.radius * std::sqrt(std::max(0.0f, 1.0f - u.y * u.y));
    const float r_obb = std::abs(dot3(u, bx[0])) * obb.half_extents.x + std::abs(dot3(u, bx[1])) * obb.half_extents.y +
                        std::abs(dot3(u, bx[2])) * obb.half_extents.z;
    const float dist = dot3(d, u);
    const float overlap = r_cyl + r_obb - dist;
    if(overlap <= 0.0f)
      return false;

    if(overlap < min_overlap)
    {
      min_overlap = overlap;
      best_axis = u;
    }
    return true;
  };

  if(!test_axis(vec3(0.0f, 1.0f, 0.0f)))
    return Contact{};
  for(int i = 0; i < 3; ++i)
  {
    if(!test_axis(bx[i]))
      return Contact{};
  }
  for(int i = 0; i < 3; ++i)
  {
    if(!test_axis(cross(vec3(0.0f, 1.0f, 0.0f), bx[i])))
      return Contact{};
  }

  // Test closest-point directions from OBB to cylinder segment (base, mid, top) for rounded corners
  const std::array<vec3, 3> seg_pts{
    cyl.base_center,
    cyl_mid,
    vec3(cyl.base_center.x, cyl.base_center.y + cyl.height, cyl.base_center.z),
  };
  for(const vec3 &sp: seg_pts)
  {
    const vec3 lp = obb_world_to_local(obb, sp - obb.center);
    const vec3 clamped{
      std::clamp(lp.x, -obb.half_extents.x, obb.half_extents.x),
      std::clamp(lp.y, -obb.half_extents.y, obb.half_extents.y),
      std::clamp(lp.z, -obb.half_extents.z, obb.half_extents.z),
    };
    const vec3 wp = obb.center + obb_local_to_world(obb, clamped);
    if(!test_axis(sp - wp))
      return Contact{};
    const vec3 horiz(sp.x - wp.x, 0.0f, sp.z - wp.z);
    if(!test_axis(horiz))
      return Contact{};
  }

  Contact c;
  c.hit = true;
  c.depth = min_overlap;
  c.normal = best_axis;
  return c;
}

float shape_min_feature(const Shape &shape)
{
  return std::visit(
    [](const auto &s) -> float {
      using T = std::decay_t<decltype(s)>;
      if constexpr(std::is_same_v<T, AABB>)
      {
        const vec3 d = s.max - s.min;
        return std::max(0.02f, std::min({d.x, d.y, d.z}) * 0.5f);
      }
      else if constexpr(std::is_same_v<T, OBB>)
        return std::max(0.02f, std::min({s.half_extents.x, s.half_extents.y, s.half_extents.z}));
      else if constexpr(std::is_same_v<T, Sphere>)
        return std::max(0.02f, s.radius);
      else if constexpr(std::is_same_v<T, Cylinder>)
        return std::max(0.02f, std::min(s.radius, s.height * 0.5f));
      else
        return 0.1f;
    },
    shape);
}

SweepHit sweep_substep(const Shape &mover, const vec3 &delta, const Shape &target)
{
  SweepHit res;
  const float delta_len = delta.norm();

  // Already overlapping at t = 0?
  const Contact init_c = collide_shapes(mover, target);
  if(init_c.hit)
  {
    if(delta_len < 1e-8f || dot3(init_c.normal, delta) < 0.0f)
    {
      res.hit = true;
      res.toi = 0.0f;
      res.normal = init_c.normal;
      const AABB mb = bounding_aabb(mover);
      res.point = (mb.min + mb.max) * 0.5f;
    }
    return res;
  }

  if(delta_len < 1e-8f)
    return res;

  const float step_len = std::max(0.02f, shape_min_feature(mover) * 0.4f);
  const std::uint32_t steps = std::clamp<std::uint32_t>(std::uint32_t(std::ceil(delta_len / step_len)), 1u, 64u);

  float prev_t = 0.0f;
  for(std::uint32_t s = 1; s <= steps; ++s)
  {
    const float t = float(s) / float(steps);
    const Shape shifted = translate_shape(mover, delta * t);
    const Contact c = collide_shapes(shifted, target);
    if(c.hit)
    {
      float lo = prev_t;
      float hi = t;
      Contact best_c = c;
      for(int it = 0; it < 8; ++it)
      {
        const float mid = (lo + hi) * 0.5f;
        const Contact mc = collide_shapes(translate_shape(mover, delta * mid), target);
        if(mc.hit)
        {
          hi = mid;
          best_c = mc;
        }
        else
          lo = mid;
      }

      if(dot3(best_c.normal, delta) >= 0.0f)
        return res;

      res.hit = true;
      res.toi = lo;
      res.normal = best_c.normal;
      const AABB mb = bounding_aabb(translate_shape(mover, delta * lo));
      res.point = (mb.min + mb.max) * 0.5f;
      return res;
    }
    prev_t = t;
  }
  return res;
}

} // namespace

AABB Vroum3d::Collision::bounding_aabb(const Shape &shape)
{
  return std::visit(
    [](const auto &s) -> AABB {
      using T = std::decay_t<decltype(s)>;
      if constexpr(std::is_same_v<T, AABB>)
        return s;
      else if constexpr(std::is_same_v<T, Sphere>)
      {
        AABB b;
        b.min = s.center - vec3(s.radius);
        b.max = s.center + vec3(s.radius);
        return b;
      }
      else if constexpr(std::is_same_v<T, Cylinder>)
      {
        AABB b;
        b.min = {s.base_center.x - s.radius, s.base_center.y, s.base_center.z - s.radius};
        b.max = {s.base_center.x + s.radius, s.base_center.y + s.height, s.base_center.z + s.radius};
        return b;
      }
      else if constexpr(std::is_same_v<T, Triangle>)
      {
        AABB b;
        b.merge_in(s.a);
        b.merge_in(s.b);
        b.merge_in(s.c);
        return b;
      }
      else if constexpr(std::is_same_v<T, OBB>)
      {
        const float hx = std::abs(s.axes[0][0]) * s.half_extents.x + std::abs(s.axes[0][1]) * s.half_extents.y +
                         std::abs(s.axes[0][2]) * s.half_extents.z;
        const float hy = std::abs(s.axes[1][0]) * s.half_extents.x + std::abs(s.axes[1][1]) * s.half_extents.y +
                         std::abs(s.axes[1][2]) * s.half_extents.z;
        const float hz = std::abs(s.axes[2][0]) * s.half_extents.x + std::abs(s.axes[2][1]) * s.half_extents.y +
                         std::abs(s.axes[2][2]) * s.half_extents.z;
        AABB b;
        b.min = s.center - vec3(hx, hy, hz);
        b.max = s.center + vec3(hx, hy, hz);
        return b;
      }
      else if constexpr(std::is_same_v<T, TriangleMeshPtr>)
      {
        return s ? s->aabb() : AABB();
      }
    },
    shape);
}

Shape Vroum3d::Collision::translate_shape(const Shape &shape, const vec3 &delta)
{
  return std::visit(
    [&](const auto &s) -> Shape {
      using T = std::decay_t<decltype(s)>;
      if constexpr(std::is_same_v<T, AABB>)
      {
        AABB res;
        res.min = s.min + delta;
        res.max = s.max + delta;
        return res;
      }
      else if constexpr(std::is_same_v<T, Sphere>)
        return Sphere{s.center + delta, s.radius};
      else if constexpr(std::is_same_v<T, Cylinder>)
        return Cylinder{s.base_center + delta, s.radius, s.height};
      else if constexpr(std::is_same_v<T, Triangle>)
        return Triangle{s.a + delta, s.b + delta, s.c + delta};
      else if constexpr(std::is_same_v<T, OBB>)
        return OBB{s.center + delta, s.half_extents, s.axes};
      else
        return s;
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

RayHit Vroum3d::Collision::ray_vs_sphere(const Ray &ray, const Sphere &sphere, float max_dist)
{
  RayHit res;
  const float dir_len = ray.direction.norm();
  if(dir_len < 1e-8f || max_dist < 0.0f)
    return res;

  const vec3 d = ray.direction / dir_len;
  const vec3 oc = ray.origin - sphere.center;
  const float b = dot3(oc, d);
  const float c = dot3(oc, oc) - sphere.radius * sphere.radius;
  const float disc = b * b - c;
  if(disc < 0.0f)
    return res;

  const float sqrt_d = std::sqrt(disc);
  float t = -b - sqrt_d;
  if(t < 0.0f)
    t = -b + sqrt_d;
  if(t < 0.0f || t > max_dist)
    return res;

  res.hit = true;
  res.distance = t;
  res.point = ray.origin + d * t;
  res.normal = safe_norm(res.point - sphere.center);
  return res;
}

RayHit Vroum3d::Collision::ray_vs_cylinder(const Ray &ray, const Cylinder &cyl, float max_dist)
{
  RayHit res;
  const float dir_len = ray.direction.norm();
  if(dir_len < 1e-8f || max_dist < 0.0f)
    return res;

  const vec3 d = ray.direction / dir_len;
  const float ox = ray.origin.x - cyl.base_center.x;
  const float oz = ray.origin.z - cyl.base_center.z;
  const float cyl_min_y = cyl.base_center.y;
  const float cyl_max_y = cyl_min_y + cyl.height;

  float best_t = max_dist + 1.0f;
  vec3 best_n(0.0f);

  // Side cylinder quadratic in XZ
  const float a = d.x * d.x + d.z * d.z;
  if(a > 1e-10f)
  {
    const float b = ox * d.x + oz * d.z;
    const float c = ox * ox + oz * oz - cyl.radius * cyl.radius;
    const float disc = b * b - a * c;
    if(disc >= 0.0f)
    {
      const float sd = std::sqrt(disc);
      for(float cand_t: {(-b - sd) / a, (-b + sd) / a})
      {
        if(cand_t >= 0.0f && cand_t <= max_dist && cand_t < best_t)
        {
          const float hy = ray.origin.y + d.y * cand_t;
          if(hy >= cyl_min_y && hy <= cyl_max_y)
          {
            best_t = cand_t;
            best_n = safe_norm(vec3(ox + d.x * cand_t, 0.0f, oz + d.z * cand_t));
          }
        }
      }
    }
  }

  // Bottom and top disk caps
  if(std::abs(d.y) > 1e-8f)
  {
    for(int cap = 0; cap < 2; ++cap)
    {
      const float cap_y = cap == 0 ? cyl_min_y : cyl_max_y;
      const float t = (cap_y - ray.origin.y) / d.y;
      if(t >= 0.0f && t <= max_dist && t < best_t)
      {
        const float hx = ox + d.x * t;
        const float hz = oz + d.z * t;
        if(hx * hx + hz * hz <= cyl.radius * cyl.radius)
        {
          best_t = t;
          best_n = vec3(0.0f, cap == 0 ? -1.0f : 1.0f, 0.0f);
        }
      }
    }
  }

  if(best_t <= max_dist)
  {
    res.hit = true;
    res.distance = best_t;
    res.point = ray.origin + d * best_t;
    res.normal = best_n;
  }
  return res;
}

RayHit Vroum3d::Collision::ray_vs_triangle(const Ray &ray, const Triangle &tri, float max_dist)
{
  RayHit res;
  const float dir_len = ray.direction.norm();
  if(dir_len < 1e-8f || max_dist < 0.0f)
    return res;

  const vec3 d = ray.direction / dir_len;
  const vec3 e1 = tri.b - tri.a;
  const vec3 e2 = tri.c - tri.a;
  const vec3 h = cross(d, e2);
  const float a = dot3(e1, h);
  if(std::abs(a) < 1e-8f)
    return res;

  const float f = 1.0f / a;
  const vec3 s = ray.origin - tri.a;
  const float u = f * dot3(s, h);
  if(u < 0.0f || u > 1.0f)
    return res;

  const vec3 q = cross(s, e1);
  const float v = f * dot3(d, q);
  if(v < 0.0f || u + v > 1.0f)
    return res;

  const float t = f * dot3(e2, q);
  if(t < 0.0f || t > max_dist)
    return res;

  res.hit = true;
  res.distance = t;
  res.point = ray.origin + d * t;
  vec3 n = tri.normal();
  if(dot3(n, d) > 0.0f)
    n = -n;
  res.normal = n;
  return res;
}

OBB Vroum3d::Collision::obb_from_aabb(const AABB &aabb, const mat4 &transform)
{
  const vec3 lc = (aabb.min + aabb.max) * 0.5f;
  const vec3 lh = (aabb.max - aabb.min) * 0.5f;
  const vec4 wc = transform * vec4(lc.x, lc.y, lc.z, 1.0f);

  OBB res;
  res.center = {wc.x, wc.y, wc.z};
  res.axes = mat3::identity();

  std::array<float, 3> scales{1.0f, 1.0f, 1.0f};
  for(std::size_t j = 0; j < 3; ++j)
  {
    const vec3 col(transform[0][j], transform[1][j], transform[2][j]);
    const float scale = col.norm();
    scales[j] = scale;
    const vec3 axis = scale > 1e-8f ? (col / scale) : vec3(j == 0 ? 1.0f : 0.0f, j == 1 ? 1.0f : 0.0f, j == 2 ? 1.0f : 0.0f);
    res.axes[0][j] = axis.x;
    res.axes[1][j] = axis.y;
    res.axes[2][j] = axis.z;
  }
  res.half_extents = {lh.x * scales[0], lh.y * scales[1], lh.z * scales[2]};
  return res;
}

RayHit Vroum3d::Collision::ray_vs_obb(const Ray &ray, const OBB &obb, float max_dist)
{
  const Ray local_ray{
    obb_world_to_local(obb, ray.origin - obb.center),
    obb_world_to_local(obb, ray.direction),
  };
  AABB local_box;
  local_box.min = -obb.half_extents;
  local_box.max = obb.half_extents;

  RayHit h = ray_vs_aabb(local_ray, local_box, max_dist);
  if(h.hit)
  {
    h.normal = safe_norm(obb_local_to_world(obb, h.normal));
    h.point = ray.origin + ray.direction * h.distance;
  }
  return h;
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

  if(dot3(normal, delta) >= 0.0f)
    return res;

  res.hit = true;
  res.toi = toi;
  res.normal = normal;
  res.point = center + delta * toi;
  return res;
}

RayHit Vroum3d::Collision::intersect_ray(const Ray &ray, const Shape &shape, float max_dist)
{
  return std::visit(
    [&](const auto &s) -> RayHit {
      using T = std::decay_t<decltype(s)>;
      if constexpr(std::is_same_v<T, AABB>)
        return ray_vs_aabb(ray, s, max_dist);
      else if constexpr(std::is_same_v<T, Sphere>)
        return ray_vs_sphere(ray, s, max_dist);
      else if constexpr(std::is_same_v<T, Cylinder>)
        return ray_vs_cylinder(ray, s, max_dist);
      else if constexpr(std::is_same_v<T, Triangle>)
        return ray_vs_triangle(ray, s, max_dist);
      else if constexpr(std::is_same_v<T, OBB>)
        return ray_vs_obb(ray, s, max_dist);
      else if constexpr(std::is_same_v<T, TriangleMeshPtr>)
        return s ? s->raycast(ray, max_dist) : RayHit{};
    },
    shape);
}

Contact Vroum3d::Collision::collide_shapes(const Shape &a, const Shape &b)
{
  if(const auto* bm = std::get_if<TriangleMeshPtr>(&b))
    return *bm ? (*bm)->collide(a) : Contact{};
  if(const auto* am = std::get_if<TriangleMeshPtr>(&a))
  {
    if(!*am)
      return Contact{};
    Contact c = (*am)->collide(b);
    c.normal = -c.normal;
    return c;
  }

  return std::visit(
    [](const auto &sa, const auto &sb) -> Contact {
      using A = std::decay_t<decltype(sa)>;
      using B = std::decay_t<decltype(sb)>;
      if constexpr(std::is_same_v<A, AABB> && std::is_same_v<B, AABB>)
        return aabb_vs_aabb(sa, sb);
      else if constexpr(std::is_same_v<A, Sphere> && std::is_same_v<B, Sphere>)
        return sphere_vs_sphere(sa, sb);
      else if constexpr(std::is_same_v<A, Sphere> && std::is_same_v<B, AABB>)
        return sphere_vs_aabb(sa, sb);
      else if constexpr(std::is_same_v<A, AABB> && std::is_same_v<B, Sphere>)
      {
        Contact c = sphere_vs_aabb(sb, sa);
        c.normal = -c.normal;
        return c;
      }
      else if constexpr(std::is_same_v<A, Sphere> && std::is_same_v<B, Cylinder>)
        return sphere_vs_cylinder(sa, sb);
      else if constexpr(std::is_same_v<A, Cylinder> && std::is_same_v<B, Sphere>)
      {
        Contact c = sphere_vs_cylinder(sb, sa);
        c.normal = -c.normal;
        return c;
      }
      else if constexpr(std::is_same_v<A, Sphere> && std::is_same_v<B, Triangle>)
        return sphere_vs_triangle(sa, sb);
      else if constexpr(std::is_same_v<A, Triangle> && std::is_same_v<B, Sphere>)
      {
        Contact c = sphere_vs_triangle(sb, sa);
        c.normal = -c.normal;
        return c;
      }
      else if constexpr(std::is_same_v<A, Cylinder> && std::is_same_v<B, AABB>)
        return cylinder_vs_aabb(sa, sb);
      else if constexpr(std::is_same_v<A, AABB> && std::is_same_v<B, Cylinder>)
      {
        Contact c = cylinder_vs_aabb(sb, sa);
        c.normal = -c.normal;
        return c;
      }
      else if constexpr(std::is_same_v<A, Cylinder> && std::is_same_v<B, Cylinder>)
        return cylinder_vs_cylinder(sa, sb);
      else if constexpr(std::is_same_v<A, Cylinder> && std::is_same_v<B, Triangle>)
        return cylinder_vs_triangle(sa, sb);
      else if constexpr(std::is_same_v<A, Triangle> && std::is_same_v<B, Cylinder>)
      {
        Contact c = cylinder_vs_triangle(sb, sa);
        c.normal = -c.normal;
        return c;
      }
      else if constexpr(std::is_same_v<A, AABB> && std::is_same_v<B, Triangle>)
        return aabb_vs_triangle(sa, sb);
      else if constexpr(std::is_same_v<A, Triangle> && std::is_same_v<B, AABB>)
      {
        Contact c = aabb_vs_triangle(sb, sa);
        c.normal = -c.normal;
        return c;
      }
      else if constexpr(std::is_same_v<A, OBB> && std::is_same_v<B, OBB>)
        return obb_vs_obb(sa, sb);
      else if constexpr(std::is_same_v<A, OBB> && std::is_same_v<B, AABB>)
        return obb_vs_obb(sa, obb_from_world_aabb(sb));
      else if constexpr(std::is_same_v<A, AABB> && std::is_same_v<B, OBB>)
        return obb_vs_obb(obb_from_world_aabb(sa), sb);
      else if constexpr(std::is_same_v<A, Sphere> && std::is_same_v<B, OBB>)
        return sphere_vs_obb(sa, sb);
      else if constexpr(std::is_same_v<A, OBB> && std::is_same_v<B, Sphere>)
      {
        Contact c = sphere_vs_obb(sb, sa);
        c.normal = -c.normal;
        return c;
      }
      else if constexpr(std::is_same_v<A, Cylinder> && std::is_same_v<B, OBB>)
        return cylinder_vs_obb(sa, sb);
      else if constexpr(std::is_same_v<A, OBB> && std::is_same_v<B, Cylinder>)
      {
        Contact c = cylinder_vs_obb(sb, sa);
        c.normal = -c.normal;
        return c;
      }
      else if constexpr(std::is_same_v<A, OBB> && std::is_same_v<B, Triangle>)
        return obb_vs_triangle(sa, sb);
      else if constexpr(std::is_same_v<A, Triangle> && std::is_same_v<B, OBB>)
      {
        Contact c = obb_vs_triangle(sb, sa);
        c.normal = -c.normal;
        return c;
      }
      else
        return Contact{};
    },
    a, b);
}

SweepHit Vroum3d::Collision::sweep_shape(const Shape &mover, const vec3 &delta, const Shape &target)
{
  if(const auto* ma = std::get_if<AABB>(&mover))
  {
    if(const auto* tb = std::get_if<AABB>(&target))
      return sweep_aabb(*ma, delta, *tb);
  }
  if(const auto* tm = std::get_if<TriangleMeshPtr>(&target))
    return *tm ? (*tm)->sweep(mover, delta) : SweepHit{};

  return sweep_substep(mover, delta, target);
}
