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

    ColliderId wall = world.add(make_box({-2.0f, 0.0f, -6.0f}, {2.0f, 4.0f, -5.0f}), layer_solid, 0xFFFFFFFFu, 101);
    ColliderId npc = world.add(make_box({-0.5f, 0.0f, -3.0f}, {0.5f, 2.0f, -2.0f}), layer_solid | layer_interact, 0xFFFFFFFFu, 202);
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

  return 0;
}
