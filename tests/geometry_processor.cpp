#include <debug.h>
#include <vroum3d.h>

#include <vector>

using namespace Vroum3d;
using namespace Vroum3d::Math;
using namespace Vroum3d::Pbr;

int main(int, char*[])
{
  GeometryProcessor gp;

  // Two triangles forming a unit quad in XY plane with duplicate shared vertices to test welding
  gp.positions() = {
    {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
  };
  gp.uvs() = {
    {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f},
    {0.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
  };
  gp.indices() = {0, 1, 2, 3, 4, 5};

  GeometryProcessConfig cfg;
  cfg.log_optimization_stats = false;
  cfg.generate_missing_normals = true;
  cfg.generate_missing_tangents = true;
  cfg.weld_vertices = true;
  cfg.generate_meshlets = true;

  gp.process(mat4::identity(), mat3::identity(), cfg);

  check(gp.vertex_count() == 4);
  check(gp.index_count() == 6);
  check(gp.has_normals());
  check(gp.has_tangents());
  check(gp.cluster_count() >= 1);
  check(gp.cluster_index_count() == 6);
  check(gp.aabb().min == vec3(0.0f, 0.0f, 0.0f));
  check(gp.aabb().max == vec3(1.0f, 1.0f, 0.0f));

  std::vector<PackedVertex> packed(gp.vertex_count());
  gp.pack_interleaved_vertices(packed.data());

  std::vector<geometry_index_t> indices(gp.index_count());
  gp.export_indices(indices.data(), 10);
  for(auto idx: indices)
    check(idx >= 10 && idx < 10 + gp.vertex_count());

  std::vector<GpuCluster> gpu_clusters(gp.cluster_count());
  gp.export_gpu_clusters(gpu_clusters.data(), 0, 10, 3, 0, 0);
  check(gpu_clusters[0].vertex_offset == 10);
  check(gpu_clusters[0].instance_id == 3);
  check(gpu_clusters[0].index_count == 6);

  // When apply_transforms is false, AABB must remain in local space even if transform has scale/translation
  cfg.apply_transforms = false;
  gp.process(translate(vec3(10.0f, 0.0f, 0.0f)) * mat4(scale(vec3(5.0f, 5.0f, 5.0f))), mat3::identity(), cfg);
  check(gp.aabb().min == vec3(0.0f, 0.0f, 0.0f));
  check(gp.aabb().max == vec3(1.0f, 1.0f, 0.0f));

  return 0;
}
