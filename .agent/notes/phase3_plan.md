# Phase 3 Plan: glTF Animations, Skinning, and Morph Targets

## Confirmed Design Direction & Decisions

### 1. Deformation Evaluation: Compute Pre-Deformation Pass
- **Decision:** Run a compute pre-deformation pass (`shaders/skin_morph.comp`) once per frame for active animated/morphed `MeshInstance`s, writing deformed `PackedVertex` data into a pooled deformed-vertex buffer.
- **Rationale:**
  - Avoids re-evaluating 4-bone skinning and morph targets in every vertex shader invocation across Phase 1, Phase 2 (Hi-Z recovery), and every shadow map light/cubemap face (6 faces per point light).
  - Keeps `pbr.vert`, `shadow.vert`, and `shadow_uv.vert` simple (reading plain `PackedVertex`).
  - Dynamic objects are relatively few and low-to-moderate poly, so the memory footprint of the deformed vertex pool is small.

### 2. Culling & LoD for Dynamic (Skinned/Morphed) Meshes
- **Decision:** Disable backface cone culling (`cone_cutoff >= 1.0f`) and skip DAG LoD simplification (leaf meshlets only, `lod_level = 0`) on skinned/morphed primitives. Also bypass frustum/Hi-Z culling (or use a conservative/bypass flag in `cluster_cull.comp`) for dynamic meshes so large morphs or skeletal poses never cause false culling.
- **Rationale:** Low-to-moderate poly dynamic meshes have negligible culling savings compared to the risk of stale rest-pose bounds or flipped normals under deformation.

### 3. `GeometryProcessor` Welding & Attribute Remapping
- **Context:** MikkTSpace generates tangents on unindexed/split corners, after which `meshoptimizer` welds duplicate vertices and optimizes vertex cache (`optimize_vertex_cache`) and fetch (`optimize_vertex_fetch`).
- **Decision:**
  - Whenever `optimize_vertex_fetch` / `weld_vertices` runs on a skinned or morphed primitive, **all per-vertex skinning (`JOINTS_0`, `WEIGHTS_0`) and morph target delta arrays must be remapped using the same `remap` table**.
  - When `weld_vertices` is enabled (needed after unindexed tangent generation), use `meshopt_generateVertexRemapMulti` (or equivalent multi-stream key) so vertices are only welded if their `pos`, `uv`, `normal`, `tangent`, `joints`, `weights`, and morph deltas all match—or allow skipping `weld_vertices` for dynamic meshes that already have tangents.
  - Do not bake node transforms (`apply_transforms`) into skinned/morphed rest vertices; keep them in local mesh space so skinning/morphing operates in bind/local space.

### 4. Unlimited Morph Targets (Sparse Active-Weight Evaluation)
- **Requirement:** Modular character system with a potentially large number of morph targets (e.g. 50–200+ face morphs per head/body).
- **Decision:**
  - Store morph target deltas in a flat per-asset GPU buffer (`MorphDelta`: `pos_delta`, `nrm_delta`, `tan_delta` per vertex per target).
  - At runtime, upload a **sparse list of non-zero `(target_index, weight)` pairs** per morphed primitive instance (skipping targets with `|weight| <= 1e-5f`).
  - `skin_morph.comp` iterates only over the active non-zero morph entries for that instance before applying skeletal skinning, supporting an arbitrary number of morph targets with runtime cost proportional only to active morphs.

---

## Implementation Checklist

### 3.1 glTF Parsing & `ModelAsset` (`gltf.h`, `gltf.cpp`, `model_asset.h`, `model_asset.cpp`)
- [ ] Parse `model.skins`: `joints` node indices, `inverseBindMatrices` (`mat4[]`), optional `skeleton` root node.
- [ ] Parse `JOINTS_0` (promoting `UNSIGNED_BYTE`/`UNSIGNED_SHORT` to `uvec4` / `u16x4`) and `WEIGHTS_0` (normalizing `UNSIGNED_BYTE`/`UNSIGNED_SHORT`/`FLOAT` to `vec4` summing to `1.0`).
- [ ] Parse `primitive.targets` (`POSITION`, `NORMAL`, `TANGENT` deltas) and `mesh.weights` (default morph weights).
- [ ] Parse `model.animations`: `AnimationSampler` (timestamps, values, `STEP` / `LINEAR` / `CUBICSPLINE`) and `AnimationChannel` (target node, path: `translation` / `rotation` / `scale` / `weights`).
- [ ] Store skinning & morph GPU buffers (or offsets in `ModelAsset` / auxiliary `ModelAsset` buffers) and metadata (`SkinDesc`, `AnimationClip`, per-primitive morph count & offsets).

### 3.2 `GeometryProcessor` & `GpuCluster` (`geometry_processor.h`, `geometry_processor.cpp`, `geometry_types.hpp`)
- [ ] Add optional skinning (`joints`, `weights`) and morph target delta streams to `GeometryProcessor`.
- [ ] Weld with multi-stream safety (`meshopt_generateVertexRemapMulti`) and remap skinning + morph deltas identically during `optimize_vertex_fetch`.
- [ ] Mark dynamic primitives so `GpuCluster` uses `lod_level = 0` leaf meshlets, `cone_cutoff = 2.0f`, and a bypass/conservative culling flag.

### 3.3 `PbrScene` & `AnimationPlayer` (`scene.h`, `scene.cpp`, new `animation.h`/`animation.cpp` if clean)
- [ ] Link `instantiate_model()` skinned `MeshInstance`s to their instantiated `SceneNode` joint indices (`skin_nodes`).
- [ ] Add per-instance `morph_weights` on `MeshInstance`.
- [ ] Implement `AnimationPlayer` / clip sampler (`STEP`, `LINEAR` + quaternion `slerp`, `CUBICSPLINE`, looping, optional cross-fade blending) writing into `PbrScene` node T/R/S and `MeshInstance::morph_weights`.
- [ ] Compute per-instance joint skinning matrices (`inverse(mesh_world) * joint_world * inverse_bind_matrix`) and sparse active `(target_idx, weight)` morph lists.

### 3.4 Compute Pre-Deformation & `PbrRenderer` (`shaders/skin_morph.comp`, `pbr_renderer.h`, `pbr_renderer.cpp`)
- [ ] Add `shaders/skin_morph.comp` and register via `add_shader` in `CMakeLists.txt`.
- [ ] Add per-frame deformed vertex pool, joint matrix SSBO, and sparse morph weight SSBO in `PbrRenderer`.
- [ ] Dispatch `skin_morph.comp` before shadow passes and main culling/draw pass, with `COMPUTE_SHADER_BIT -> VERTEX_INPUT_BIT` barrier.
- [ ] Bind deformed vertex buffer (or per-draw `vertex_offset` into deformed pool) for dynamic `MeshInstance`s in both main PBR draws and shadow map passes.

### 3.5 Tests & Example
- [ ] Unit tests (`tests/pbr_animation.cpp`): `STEP`/`LINEAR`/`CUBICSPLINE` sampling, quaternion slerp, skin matrix computation, and `GeometryProcessor` skin/morph remapping.
- [ ] Example / verification with an animated + morphed glTF model.
