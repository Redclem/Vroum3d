#include <debug.h>
#include <vroum3d.h>

#include <cmath>

using namespace Vroum3d;
using namespace Vroum3d::Math;
using namespace Vroum3d::Pbr;

namespace
{
bool approx(float a, float b, float eps = 1e-4f)
{
  return std::abs(a - b) <= eps;
}
} // namespace

int main(int, char*[])
{
  // Transform TRS -> mat4 and normal_mat3
  Transform t;
  t.translation = vec3(2.0f, 3.0f, 4.0f);
  t.scale = vec3(2.0f, 1.0f, 1.0f);
  mat4 m = t.to_mat4();
  vec4 p = m * vec4(1.0f, 0.0f, 0.0f, 1.0f);
  check(approx(p.x, 4.0f) && approx(p.y, 3.0f) && approx(p.z, 4.0f));

  mat3 nm = t.to_normal_mat3();
  check(approx(nm[0][0], 0.5f) && approx(nm[1][1], 1.0f) && approx(nm[2][2], 1.0f));

  // PbrScene hierarchy & dirty propagation
  PbrScene scene;
  uint32_t root = scene.create_node(-1, Transform{{10.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}});
  uint32_t child = scene.create_node(int32_t(root), Transform{{0.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}});
  uint32_t grandchild = scene.create_node(int32_t(child), Transform{{0.0f, 0.0f, 2.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}});

  scene.update_transforms();
  vec4 gc_pos = scene.node(grandchild).world_matrix * vec4(0.0f, 0.0f, 0.0f, 1.0f);
  check(approx(gc_pos.x, 10.0f) && approx(gc_pos.y, 5.0f) && approx(gc_pos.z, 2.0f));

  // Moving root propagates dirty flag to child & grandchild
  scene.set_node_translation(root, {20.0f, 0.0f, 0.0f});
  check(scene.node(root).dirty && scene.node(child).dirty && scene.node(grandchild).dirty);
  scene.update_transforms();
  gc_pos = scene.node(grandchild).world_matrix * vec4(0.0f, 0.0f, 0.0f, 1.0f);
  check(approx(gc_pos.x, 20.0f) && approx(gc_pos.y, 5.0f) && approx(gc_pos.z, 2.0f));

  // Re-parenting grandchild directly to root removes child's translation
  scene.set_parent(grandchild, int32_t(root));
  scene.update_transforms();
  gc_pos = scene.node(grandchild).world_matrix * vec4(0.0f, 0.0f, 0.0f, 1.0f);
  check(approx(gc_pos.x, 20.0f) && approx(gc_pos.y, 0.0f) && approx(gc_pos.z, 2.0f));

  // Default ModelAsset is invalid and safely movable
  ModelAsset empty_asset;
  check(!empty_asset.valid());
  ModelAsset moved_asset = std::move(empty_asset);
  check(!moved_asset.valid());

  // ClusterInstancePair layout matches GLSL
  static_assert(sizeof(ClusterInstancePair) == 8);
  check(scene.total_cluster_pairs() == 0);
  check(scene.total_primitive_instances() == 0);
  check(scene.collect_assets().empty());
  check(scene.total_cluster_pairs_for_asset(moved_asset) == 0);
  check(scene.write_cluster_instance_pairs_for_asset(moved_asset, nullptr) == 0);

  // PerspectiveCamera horizontal FOV & ThirdPersonCamera orbit/shoulder math
  {
    PerspectiveCamera fps(vec3(0.0f), 0.0f, 0.0f, float(M_PI_2), 0.1f, 100.0f, 16.0f / 9.0f);
    check(approx(fps.fov_x(), float(M_PI_2)));
    const float expected_fovy = 2.0f * std::atan(std::tan(float(M_PI_2) * 0.5f) / (16.0f / 9.0f));
    check(approx(fps.fov_y(), expected_fovy));

    ThirdPersonCamera tp(vec3(1.0f, 2.0f, 3.0f), 5.0f, vec3(0.5f, 1.0f, 0.0f), 0.0f, 0.0f);
    const vec3 eye = tp.position();
    check(approx(eye.x, 1.5f) && approx(eye.y, 3.0f) && approx(eye.z, 8.0f));
    const vec4 eye_in_view = tp.get_matrix() * vec4(eye.x, eye.y, eye.z, 1.0f);
    check(approx(eye_in_view.x, 0.0f) && approx(eye_in_view.y, 0.0f) && approx(eye_in_view.z, 0.0f));
  }

  // SceneObject & ModelAsset name lookups
  {
    check(moved_asset.find_mesh("missing") == -1);
    check(moved_asset.find_node("missing") == -1);
    check(moved_asset.find_animation("missing") == -1);
    check(moved_asset.find_morph_target("missing") == -1);

    ModelAsset::MeshDesc md;
    md.morph_target_names = {"Blink", "Smile", "BrowUp"};
    check(md.find_morph_target("Smile") == 1);
    check(md.find_morph_target("Frown") == -1);

    SceneObject invalid_obj;
    check(!invalid_obj.valid());
    check(invalid_obj.mesh_instances().empty());
    check(!scene.instantiate_node(moved_asset, "missing").valid());
    check(!scene.instantiate_node(moved_asset, 0).valid());

    SceneObject obj_a = scene.instantiate_model(moved_asset, Transform{{1.0f, 2.0f, 3.0f}});
    SceneObject obj_b = scene.instantiate_model(moved_asset, Transform{{4.0f, 0.0f, 0.0f}});
    check(obj_a.valid() && obj_b.valid());
    check(obj_a.id() != obj_b.id() && obj_a.root_node() != obj_b.root_node());

    obj_b.attach_to(obj_a);
    obj_a.translate({0.0f, 1.0f, 0.0f});
    const vec3 wb = obj_b.world_position();
    check(approx(wb.x, 5.0f) && approx(wb.y, 3.0f) && approx(wb.z, 3.0f));
    check(!obj_b.attach_to_bone(obj_a, "RightHand"));
    check(obj_a.find_node("RightHand") == -1);
    check(!scene.instantiate_node(moved_asset, "Ground").valid());
    check(!scene.instantiate_node(moved_asset, 0u).valid());
  }

  return 0;
}
