# Current Task: Multi-`ModelAsset` Support in `PbrScene`, `ShadowMapManager`, and `PbrRenderer`

## Goal & Scope
Allow a single `PbrScene` and `PbrRenderer` to render multiple independent `ModelAsset`s (e.g. world + characters + props) without per-frame descriptor rebuilds:
1. `PbrScene` (`scene.h`, `scene.cpp`): add `collect_assets()`, `total_cluster_pairs_for_asset()`, and `write_cluster_instance_pairs_for_asset()` (preserving global `instance_id` indexing).
2. `ShadowMapManager` (`shadow_maps.hpp`): update `record_shadow_passes` to iterate all `ModelAsset`s present in `PbrScene` within a single `vkCmdBeginRendering` pass per light/face.
3. `PbrRenderer` (`pbr_renderer.h`, `pbr_renderer.cpp`):
   - Add `init(max_instances, max_cluster_pairs, max_lights)` and `register_asset(const ModelAsset&)` (plus lazy registration in `render` / `bake_static_shadows` / `render_dynamic_shadows`, while keeping `init(asset, ...)` working).
   - Move per-asset descriptor sets (`pbr_set1`, `pbr_set2`, per-frame `pbr_set3`, `shadow_set1`, `cull_set`, `cull_set_p2`) and per-asset cull/indirect buffers into `AssetData`.
   - Batch all active assets' compute culls and indirect draws in Phase 1 and Phase 2 inside the single `begin_rendering` / `end_rendering` pass.
4. Update `tests/pbr_scene.cpp` and verify build + `ctest`.

## Plan / Checklist
- [x] Add per-asset helpers to `PbrScene` (`scene.h`, `scene.cpp`)
- [x] Update `ShadowMapManager::record_shadow_passes` for multi-asset scenes (`shadow_maps.hpp`)
- [x] Refactor `PbrRenderer` for multi-asset `register_asset` + batched cull/draw (`pbr_renderer.h`, `pbr_renderer.cpp`)
- [x] Add multi-asset API checks in `tests/pbr_scene.cpp`
- [x] Build (`cmake --build build -j`) and run headless `ctest`

## Decisions & Findings
- `pbr_set0`, `cull_uniform_buf`, and `cull_uniform_p2_buf` live on `PbrRenderer::AssetFrameData` (per asset, per frame) because `pbr.vert` reads `visible_draws[]` from `set = 0, binding = 4` and `cluster_cull.comp` reads `cull.cluster_count` from `set = 0, binding = 5`. Keeping them per-asset avoids any mid-command-buffer descriptor mutations and requires zero shader changes.
- `register_asset` binds shadow samplers/images immediately if `m_shadows_bound` is already true, and `update_shadow_descriptors()` updates `pbr_set0` across all registered assets.

## Verification Status
- `cmake --build build -j`: succeeded with 0 errors and 0 warnings.
- `ctest --test-dir build -R "^(allocator_log|allocator|allocator_nooverlap|allocator_fsb|bag_simple|buffer|vecs|mats|large_buffers|submit_semaphore|gui_elements|geometry_processor|pbr_scene)$" --output-on-failure`: 13/13 passed. (Display-opening tests `pipeline`, `descriptor_sets`, `compute_pipeline` and `ktx-software` tests were excluded in this headless environment.)
