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

  return 0;
}
