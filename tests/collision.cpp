#include <debug.h>
#include <vroum3d.h>

#include <cmath>
#include <vector>

using namespace Vroum3d;
using namespace Vroum3d::Math;
using namespace Vroum3d::Collision;

namespace
{
bool approx(float a, float b, float eps = 1e-3f)
{
  return std::abs(a - b) <= eps;
}

AABB make_box(const vec3 &min_p, const vec3 &max_p)
{
  AABB b;
  b.min = min_p;
  b.max = max_p;
  return b;
}
} // namespace

int main(int, char*[])
{
  // 1. Ray vs AABB
  {
    AABB box = make_box({-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f});
    Ray r{{0.0f, 0.0f, 5.0f}, {0.0f, 0.0f, -1.0f}};
    RayHit h = ray_vs_aabb(r, box, 100.0f);
    check(h.hit);
    check(approx(h.distance, 4.0f));
    check(approx(h.point.z, 1.0f));
    check(approx(h.normal.z, 1.0f));

    RayHit miss = ray_vs_aabb(r, box, 3.0f);
    check(!miss.hit);
  }

  // 2. AABB vs AABB & sweep_aabb
  {
    AABB mover = make_box({-0.5f, 2.0f, -0.5f}, {0.5f, 3.0f, 0.5f});
    AABB floor = make_box({-10.0f, -1.0f, -10.0f}, {10.0f, 0.0f, 10.0f});

    // Fast fall: delta.y = -10.0f (would tunnel through 1m-thick floor without sweep!)
    SweepHit sh = sweep_aabb(mover, {0.0f, -10.0f, 0.0f}, floor);
    check(sh.hit);
    check(approx(sh.toi, 0.2f));
    check(approx(sh.normal.y, 1.0f));
  }

  // 3. CollisionWorld raycast (closest hit + layer mask)
  {
    CollisionWorld world;
    constexpr std::uint32_t layer_solid = 1u << 0;
    constexpr std::uint32_t layer_interact = 1u << 1;

    ColliderId wall = world.add(make_box({-2.0f, 0.0f, -6.0f}, {2.0f, 4.0f, -5.0f}), layer_solid, 101);
    ColliderId npc = world.add(make_box({-0.5f, 0.0f, -3.0f}, {0.5f, 2.0f, -2.0f}), layer_solid | layer_interact, 202);
    check(wall != c_invalid_collider && npc != c_invalid_collider);

    Ray look{{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}};
    RayHit hit_any = world.raycast(look, 50.0f, layer_solid);
    check(hit_any.hit && hit_any.collider_id == npc && hit_any.user_data == 202);
    check(approx(hit_any.distance, 2.0f));

    RayHit hit_wall_only = world.raycast(look, 50.0f, layer_solid, npc);
    check(hit_wall_only.hit && hit_wall_only.collider_id == wall && hit_wall_only.user_data == 101);
    check(approx(hit_wall_only.distance, 5.0f));

    // Move NPC out of the ray and verify BVH update works
    world.translate(npc, {5.0f, 0.0f, 0.0f});
    RayHit hit_after_move = world.raycast(look, 50.0f, layer_interact);
    check(!hit_after_move.hit);

    // Camera center_ray() integration (FPS + ThirdPersonCamera)
    PerspectiveCamera fps_cam({0.0f, 1.0f, 0.0f}, 0.0f, 0.0f);
    RayHit cam_hit = world.raycast(fps_cam.center_ray(), 50.0f, layer_solid);
    check(cam_hit.hit && cam_hit.collider_id == wall && approx(cam_hit.distance, 5.0f));

    ThirdPersonCamera tp_cam({0.0f, 1.0f, -2.0f}, 2.0f, {0.0f, 0.0f, 0.0f}, 0.0f, 0.0f);
    Ray tp_ray = tp_cam.center_ray();
    check(approx(tp_ray.origin.z, 0.0f) && approx(tp_ray.direction.z, -1.0f));
    RayHit tp_hit = world.raycast(tp_ray, 50.0f, layer_solid);
    check(tp_hit.hit && tp_hit.collider_id == wall && approx(tp_hit.distance, 5.0f));
  }

  // 4. move_and_slide: falling onto floor + sliding along angled wall
  {
    CollisionWorld world;
    constexpr std::uint32_t layer_world = 1u << 0;
    constexpr std::uint32_t layer_player = 1u << 1;

    // Floor: y in [-1, 0]
    world.add(make_box({-20.0f, -1.0f, -20.0f}, {20.0f, 0.0f, 20.0f}), layer_world);
    // Wall: x in [2, 3]
    world.add(make_box({2.0f, 0.0f, -20.0f}, {3.0f, 5.0f, 20.0f}), layer_world);

    // Player: 1x2x1 box starting at y in [2, 4], x in [0, 1]
    ColliderId player = world.add(make_box({0.0f, 2.0f, -0.5f}, {1.0f, 4.0f, 0.5f}), layer_player);

    // Fall onto floor with dt = 1.0s, velocity.y = -10.0f (anti-tunneling)
    MoveResult fall = world.move_and_slide(player, {0.0f, -10.0f, 0.0f}, 1.0f, layer_world);
    check(fall.on_floor);
    check(!fall.on_wall);
    check(approx(fall.remaining_velocity.y, 0.0f));
    const AABB player_after_fall = std::get<AABB>(world.shape(player));
    check(approx(player_after_fall.min.y, 0.0f, 1e-3f));

    // Move diagonally into the wall (+X and +Z): should stop at x.max == 2.0 and slide along +Z
    MoveResult slide = world.move_and_slide(player, {5.0f, 0.0f, 3.0f}, 1.0f, layer_world);
    check(slide.on_wall);
    check(approx(slide.remaining_velocity.x, 0.0f));
    check(approx(slide.remaining_velocity.z, 3.0f));
    const AABB player_after_slide = std::get<AABB>(world.shape(player));
    check(approx(player_after_slide.max.x, 2.0f, 1e-3f));
    check(approx(player_after_slide.min.z, 2.5f, 1e-2f));
  }

  // 5. Sphere & Cylinder raycasts
  {
    CollisionWorld world;
    ColliderId sph = world.add(Sphere{{0.0f, 1.0f, -4.0f}, 1.0f}, 1u, 111);
    ColliderId cyl = world.add(Cylinder{{3.0f, 0.0f, -4.0f}, 0.5f, 2.0f}, 1u, 222);

    RayHit sh = world.raycast(Ray{{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}}, 20.0f);
    check(sh.hit && sh.collider_id == sph && sh.user_data == 111 && approx(sh.distance, 3.0f, 1e-2f));

    RayHit ch = world.raycast(Ray{{3.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}}, 20.0f);
    check(ch.hit && ch.collider_id == cyl && ch.user_data == 222 && approx(ch.distance, 3.5f, 1e-2f));

    // Top cap hit
    RayHit cap_h = world.raycast(Ray{{3.0f, 5.0f, -4.0f}, {0.0f, -1.0f, 0.0f}}, 20.0f);
    check(cap_h.hit && cap_h.collider_id == cyl && approx(cap_h.distance, 3.0f, 1e-2f) && approx(cap_h.normal.y, 1.0f));
  }

  // 6. TriangleMesh ramp + Cylinder character walking up & standing under gravity
  {
    CollisionWorld world;
    constexpr std::uint32_t layer_world = 1u << 0;
    constexpr std::uint32_t layer_player = 1u << 1;

    // Ramp sloping upward along -Z: y goes from 0 at z = 0 to 2 at z = -4 (slope ~26.5 deg, normal.y ~ 0.894)
    std::vector<Triangle> ramp_tris{
      Triangle{{-5.0f, 0.0f, 0.0f}, {5.0f, 0.0f, 0.0f}, {5.0f, 2.0f, -4.0f}},
      Triangle{{-5.0f, 0.0f, 0.0f}, {5.0f, 2.0f, -4.0f}, {-5.0f, 2.0f, -4.0f}},
    };
    ColliderId ramp = world.add_triangle_mesh(std::move(ramp_tris), layer_world, 333);
    check(ramp != c_invalid_collider);

    // Raycast against TriangleMesh
    RayHit rh = world.raycast(Ray{{0.0f, 5.0f, -2.0f}, {0.0f, -1.0f, 0.0f}}, 20.0f, layer_world);
    check(rh.hit && rh.collider_id == ramp && approx(rh.point.y, 1.0f, 1e-2f));

    // Cylinder character starts above ramp at z = -1 (ramp y = 0.5)
    ColliderId player = world.add(Cylinder{{0.0f, 2.0f, -1.0f}, 0.4f, 1.8f}, layer_player);

    // Stand still under gravity: should land on ramp and NOT slide downhill
    MoveResult land = world.move_and_slide(player, {0.0f, -5.0f, 0.0f}, 1.0f, layer_world);
    check(land.on_floor);
    check(approx(land.remaining_velocity.x, 0.0f) && approx(land.remaining_velocity.z, 0.0f));
    const float y_after_land = std::get<Cylinder>(world.shape(player)).base_center.y;
    check(y_after_land >= 0.4f && y_after_land <= 1.0f);

    // Walk up the ramp (-Z)
    MoveResult climb = world.move_and_slide(player, {0.0f, -1.0f, -2.0f}, 0.5f, layer_world);
    const Cylinder c_after = std::get<Cylinder>(world.shape(player));
    check(c_after.base_center.z < -1.5f);
    check(c_after.base_center.y > y_after_land);
    check(world.is_on_collider(player, ramp));
    (void)climb;
  }

  // 7. is_on_collider ground tracking while walking
  {
    CollisionWorld world;
    constexpr std::uint32_t layer_world = 1u << 0;
    constexpr std::uint32_t layer_player = 1u << 1;

    ColliderId floor_a = world.add(make_box({-2.0f, -1.0f, -2.0f}, {2.0f, 0.0f, 2.0f}), layer_world);
    ColliderId floor_b = world.add(make_box({3.0f, -1.0f, -2.0f}, {7.0f, 0.0f, 2.0f}), layer_world);
    ColliderId wall = world.add(make_box({-2.0f, 0.0f, -2.5f}, {2.0f, 3.0f, -2.0f}), layer_world);
    ColliderId player = world.add(Cylinder{{0.0f, 0.5f, 0.0f}, 0.4f, 1.8f}, layer_player);

    world.move_and_slide(player, {0.0f, -5.0f, 0.0f}, 0.5f, layer_world);
    check(world.is_on_collider(player, floor_a));
    check(!world.is_on_collider(player, floor_b));
    check(!world.is_on_collider(player, wall));

    // Walk off floor_a past its +X edge (x = 2.0 + radius 0.4 = 2.4+)
    world.move_and_slide(player, {3.0f, 0.0f, 0.0f}, 1.0f, layer_world);
    check(!world.is_on_collider(player, floor_a));

    // Invalid / self checks
    check(!world.is_on_collider(player, player));
    check(!world.is_on_collider(player, c_invalid_collider));
  }

  // 8. OBB: construction from AABB + mat4, raycast, overlap, and Cylinder move_and_slide
  {
    CollisionWorld world;
    constexpr std::uint32_t layer_world = 1u << 0;
    constexpr std::uint32_t layer_player = 1u << 1;

    // 45-degree Y-rotated box at (0, 1, -5) with local extents (2, 1, 1)
    const AABB local_box = make_box({-2.0f, -1.0f, -1.0f}, {2.0f, 1.0f, 1.0f});
    const mat4 rot_y = mat4(rotate<1>(0.78539816339f));
    const mat4 xform = translate(vec3(0.0f, 1.0f, -5.0f)) * rot_y;
    const OBB obb = obb_from_aabb(local_box, xform);
    ColliderId obb_id = world.add(obb, layer_world, 444);

    // Ray straight along -Z hits the 45-degree face
    RayHit rh = world.raycast(Ray{{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}}, 20.0f, layer_world);
    check(rh.hit && rh.collider_id == obb_id && rh.user_data == 444);
    check(std::abs(rh.normal.x) > 0.5f && rh.normal.z > 0.5f);

    // Ray inside the bloated AABB corner region that misses the rotated OBB
    RayHit miss = world.raycast(Ray{{-1.5f, 1.0f, -6.5f}, {-0.70710678f, 0.0f, -0.70710678f}}, 20.0f, layer_world);
    check(!miss.hit);

    // Sphere & OBB overlap (and miss in the bloated AABB corner)
    check(collide_shapes(Sphere{{0.0f, 2.4f, -5.0f}, 0.5f}, obb).hit);
    check(!collide_shapes(Sphere{{-1.5f, 1.0f, -6.5f}, 0.2f}, obb).hit);

    // Cylinder landing on flat-top rotated OBB
    ColliderId player = world.add(Cylinder{{0.0f, 3.0f, -5.0f}, 0.4f, 1.8f}, layer_player);
    MoveResult res = world.move_and_slide(player, {0.0f, -3.0f, 0.0f}, 1.0f, layer_world);
    check(res.on_floor);
    check(world.is_on_collider(player, obb_id));
  }

  return 0;
}
