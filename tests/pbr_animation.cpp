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
  static_assert(sizeof(SkinVertex) == 32);
  static_assert(sizeof(MorphDelta) == 36);

  // 1. AnimationSampler: STEP, LINEAR, CUBICSPLINE
  {
    AnimationSampler s;
    s.inputs = {0.0f, 1.0f};
    s.outputs = {0.0f, 0.0f, 0.0f, 10.0f, 20.0f, 30.0f};
    s.value_stride = 3;

    s.interpolation = AnimationSampler::Interpolation::LINEAR;
    vec3 v = s.sample_vec3(0.5f);
    check(approx(v.x, 5.0f) && approx(v.y, 10.0f) && approx(v.z, 15.0f));

    s.interpolation = AnimationSampler::Interpolation::STEP;
    vec3 vs = s.sample_vec3(0.9f);
    check(approx(vs.x, 0.0f) && approx(vs.y, 0.0f) && approx(vs.z, 0.0f));

    // CUBICSPLINE with zero tangents should pass through endpoints & midpoint smoothly
    AnimationSampler cs;
    cs.interpolation = AnimationSampler::Interpolation::CUBICSPLINE;
    cs.inputs = {0.0f, 2.0f};
    cs.value_stride = 3;
    cs.outputs = {
      0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, // k0: [a0, v0, b0]
      0.0f, 0.0f, 0.0f, 4.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, // k1: [a1, v1, b1]
    };
    vec3 vc = cs.sample_vec3(1.0f);
    check(approx(vc.x, 2.0f) && approx(vc.y, 0.0f) && approx(vc.z, 0.0f));
  }

  // 2. AnimationSampler: quaternion slerp
  {
    AnimationSampler rq;
    rq.interpolation = AnimationSampler::Interpolation::LINEAR;
    rq.inputs = {0.0f, 1.0f};
    rq.value_stride = 4;
    const float s45 = std::sin(0.78539816f); // 90 deg / 2
    const float c45 = std::cos(0.78539816f);
    rq.outputs = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, s45, 0.0f, c45};
    vec4 q = rq.sample_quat(0.5f);
    const float s225 = std::sin(0.39269908f);
    const float c225 = std::cos(0.39269908f);
    check(approx(q.x, 0.0f) && approx(q.y, s225) && approx(q.z, 0.0f) && approx(q.w, c225));
  }

  // 3. AnimationSampler: morph weights
  {
    AnimationSampler ws;
    ws.interpolation = AnimationSampler::Interpolation::LINEAR;
    ws.inputs = {0.0f, 1.0f};
    ws.value_stride = 2;
    ws.outputs = {0.0f, 1.0f, 1.0f, 0.0f};
    std::vector<float> out;
    ws.sample_weights(0.25f, out);
    check(out.size() == 2 && approx(out[0], 0.25f) && approx(out[1], 0.75f));
  }

  // 4. AnimationPlayer updating PbrScene
  {
    PbrScene scene;
    uint32_t root = scene.create_node();
    AnimationClip clip;
    clip.duration = 2.0f;
    clip.samplers.push_back(AnimationSampler{
      {0.0f, 2.0f},
      {0.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f},
      3,
      AnimationSampler::Interpolation::LINEAR,
    });
    clip.channels.push_back(AnimationChannel{0, 0, AnimationChannel::Path::TRANSLATION});

    AnimationPlayer player;
    player.bind(clip, {root});
    player.advance(1.0f, scene);
    scene.update_transforms();
    check(approx(scene.node(root).world_matrix[0][3], 5.0f));
  }

  // 5. GeometryProcessor remapping skin + morphs and marking dynamic GpuClusters
  {
    GeometryProcessor gp;
    gp.positions() = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}};
    gp.normals() = {{0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}};
    gp.tangents() = {{1.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}};
    gp.uvs() = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}};
    gp.indices() = {0, 1, 2, 3, 2, 4};
    gp.skin_vertices() = {
      {{0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}},
      {{1, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}},
      {{2, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}},
      {{3, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}}, // different joint -> must NOT be welded with vertex 0!
      {{4, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}},
    };
    gp.morph_targets().resize(1);
    gp.morph_targets()[0] = {
      {{0.0f, 0.5f, 0.0f}, {}, {}},
      {{0.0f, 0.5f, 0.0f}, {}, {}},
      {{0.0f, 0.5f, 0.0f}, {}, {}},
      {{0.0f, 0.5f, 0.0f}, {}, {}},
      {{0.0f, 0.5f, 0.0f}, {}, {}},
    };

    GeometryProcessConfig cfg;
    cfg.log_optimization_stats = false;
    gp.process(mat4::identity(), mat3::identity(), cfg);

    check(gp.vertex_count() == 5);
    check(gp.skin_vertices().size() == 5);
    check(gp.morph_targets().size() == 1 && gp.morph_targets()[0].size() == 5);
    check(gp.cluster_count() > 0);

    std::vector<GpuCluster> gpu_clusters(gp.cluster_count());
    gp.export_gpu_clusters(gpu_clusters.data(), 0, 0, 0, 0, 0);
    for(const auto &gc: gpu_clusters)
    {
      check(gc.lod_level == 0);
      check(gc.cull_radius < 0.0f);
      check(gc.cone_cutoff >= 1.0f);
    }
  }

  // 6. Sparse accessor decoding (both buffer_view == -1 and dense base + sparse overrides)
  {
    uint16_t sp_indices[2] = {1, 3};
    vec3 sp_vals[2] = {{1.0f, 2.0f, 3.0f}, {-1.0f, 0.5f, 4.0f}};
    vec3 base_vals[4] = {{10.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 0.0f}};

    tg3_buffer bufs[3]{};
    bufs[0].data.data = reinterpret_cast<const uint8_t*>(sp_indices);
    bufs[0].data.count = sizeof(sp_indices);
    bufs[1].data.data = reinterpret_cast<const uint8_t*>(sp_vals);
    bufs[1].data.count = sizeof(sp_vals);
    bufs[2].data.data = reinterpret_cast<const uint8_t*>(base_vals);
    bufs[2].data.count = sizeof(base_vals);

    tg3_buffer_view bvs[3]{};
    bvs[0].buffer = 0;
    bvs[0].byte_length = sizeof(sp_indices);
    bvs[1].buffer = 1;
    bvs[1].byte_length = sizeof(sp_vals);
    bvs[2].buffer = 2;
    bvs[2].byte_length = sizeof(base_vals);

    tg3_model mdl{};
    mdl.buffers = bufs;
    mdl.buffers_count = 3;
    mdl.buffer_views = bvs;
    mdl.buffer_views_count = 3;

    tg3_accessor acc{};
    acc.buffer_view = -1;
    acc.component_type = TG3_COMPONENT_TYPE_FLOAT;
    acc.count = 4;
    acc.type = TG3_TYPE_VEC3;
    acc.sparse.is_sparse = 1;
    acc.sparse.count = 2;
    acc.sparse.indices = {0, 0, TG3_COMPONENT_TYPE_UNSIGNED_SHORT, {}};
    acc.sparse.values = {1, 0, {}};

    std::vector<vec3> out(4, vec3(99.0f));
    GltfLoader::load_attribute<float>(&mdl, &acc, reinterpret_cast<char*>(out.data()), sizeof(vec3));
    check(approx(out[0].x, 0.0f) && approx(out[0].y, 0.0f) && approx(out[0].z, 0.0f));
    check(approx(out[1].x, 1.0f) && approx(out[1].y, 2.0f) && approx(out[1].z, 3.0f));
    check(approx(out[2].x, 0.0f) && approx(out[2].y, 0.0f) && approx(out[2].z, 0.0f));
    check(approx(out[3].x, -1.0f) && approx(out[3].y, 0.5f) && approx(out[3].z, 4.0f));

    // Also verify dense base buffer_view + sparse overrides
    acc.buffer_view = 2;
    GltfLoader::load_attribute<float>(&mdl, &acc, reinterpret_cast<char*>(out.data()), sizeof(vec3));
    check(approx(out[0].x, 10.0f) && approx(out[1].x, 1.0f) && approx(out[2].x, 10.0f) && approx(out[3].x, -1.0f));
  }

  // 7. BoneMorphClip registration and lookup on ModelAsset
  {
    ModelAsset ma;
    BoneMorphClip bm;
    bm.name = "BM_WideShoulders";
    bm.channels.push_back(BoneMorphChannel{0, {0.2f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {0.5f, 0.0f, 0.0f}, true, false, true});
    ma.add_bone_morph(std::move(bm));
    check(ma.bone_morphs().size() == 1);
    check(ma.find_bone_morph("BM_WideShoulders") == 0);
    check(ma.find_bone_morph("Missing") == -1);

    // extract_bone_morph on empty asset safely ignores out-of-range node channels
    AnimationClip clip;
    clip.name = "BM_Empty";
    clip.samplers.push_back(AnimationSampler{{0.0f}, {1.0f, 2.0f, 3.0f}, 3, AnimationSampler::Interpolation::STEP});
    clip.channels.push_back(AnimationChannel{0, 0, AnimationChannel::Path::TRANSLATION});
    BoneMorphClip extracted = extract_bone_morph(clip, ma);
    check(extracted.name == "BM_Empty" && extracted.channels.empty());
  }

  // 8. Multi-layer animation mixing (including 1-frame clip) and crossfade with sync_phase
  {
    PbrScene scene;
    uint32_t root = scene.create_node();

    // 1-frame pose clip at x = 0, identity rotation
    AnimationClip idle_pose;
    idle_pose.duration = 0.0f;
    idle_pose.samplers.push_back(AnimationSampler{{0.0f}, {0.0f, 0.0f, 0.0f}, 3, AnimationSampler::Interpolation::STEP});
    idle_pose.samplers.push_back(AnimationSampler{{0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, 4, AnimationSampler::Interpolation::STEP});
    idle_pose.channels.push_back(AnimationChannel{0, 0, AnimationChannel::Path::TRANSLATION});
    idle_pose.channels.push_back(AnimationChannel{0, 1, AnimationChannel::Path::ROTATION});

    // 2-second walk clip moving x: 0 -> 10, with negated-hemisphere identity quat at t=0..2 to test NLERP sign alignment
    AnimationClip walk_clip;
    walk_clip.duration = 2.0f;
    walk_clip.samplers.push_back(AnimationSampler{{0.0f, 2.0f}, {0.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f}, 3, AnimationSampler::Interpolation::LINEAR});
    walk_clip.samplers.push_back(
      AnimationSampler{{0.0f, 2.0f}, {0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, -1.0f}, 4, AnimationSampler::Interpolation::LINEAR});
    walk_clip.channels.push_back(AnimationChannel{0, 0, AnimationChannel::Path::TRANSLATION});
    walk_clip.channels.push_back(AnimationChannel{0, 1, AnimationChannel::Path::ROTATION});

    AnimationPlayer player;
    player.set_binding({root});
    std::size_t l_idle = player.add_layer(idle_pose, 0.5f, true, 1.0f);
    std::size_t l_walk = player.add_layer(walk_clip, 0.5f, true, 1.0f);
    player.advance(1.0f, scene); // walk at t=1.0 -> x=5.0; 50/50 blend with x=0.0 -> x=2.5
    scene.update_transforms();
    check(approx(scene.node(root).world_matrix[0][3], 2.5f));
    check(approx(std::abs(scene.node(root).local.rotation.w), 1.0f));

    player.set_layer_weight(l_idle, 0.0f);
    player.set_layer_weight(l_walk, 1.0f);
    player.advance(0.0f, scene);
    scene.update_transforms();
    check(approx(scene.node(root).world_matrix[0][3], 5.0f));

    // Crossfade with sync_phase from walk (at t=1.0 / duration=2.0 -> phase 0.5) to run_clip (duration=1.0 -> start_time=0.5)
    AnimationClip run_clip;
    run_clip.duration = 1.0f;
    run_clip.samplers.push_back(AnimationSampler{{0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f}, 3, AnimationSampler::Interpolation::LINEAR});
    run_clip.channels.push_back(AnimationChannel{0, 0, AnimationChannel::Path::TRANSLATION});

    player.crossfade(run_clip, 0.4f, true, 1.0f, true);
    check(player.layer_count() == 3); // idle (w=0), walk (w=1), run (w=0, time=0.5)
    player.advance(0.2f, scene);      // midpoint of 0.4s fade: walk w=0.5 (t=1.2 -> x=6.0), run w=0.5 (t=0.7 -> x=14.0) => x=10.0
    scene.update_transforms();
    check(approx(scene.node(root).world_matrix[0][3], 10.0f));

    player.advance(0.2f, scene); // fade complete: idle & walk pruned, only run remains at w=1.0 (t=0.9 -> x=18.0)
    scene.update_transforms();
    check(player.layer_count() == 1);
    check(approx(scene.node(root).world_matrix[0][3], 18.0f));
  }

  return 0;
}
