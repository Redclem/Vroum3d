# Current Task: Phase 3 — glTF Animations, Skinning, and Morph Targets

## Goal & Scope
Implement glTF skinning, unlimited sparse morph targets, and keyframe animations across `GltfLoader`, `ModelAsset`, `GeometryProcessor`, `PbrScene`, `AnimationPlayer`, and `PbrRenderer` (via a compute pre-deformation pass `shaders/skin_morph.comp`).

## Plan / Checklist
- [x] Add `SkinVertex` & `MorphDelta` (`geometry_types.hpp`) and `SkinDesc`, `AnimationSampler`, `AnimationChannel`, `AnimationClip`, `AnimationPlayer` (`animation.h`, `animation.cpp`)
- [x] Parse `JOINTS_0`, `WEIGHTS_0`, `primitive.targets`, `mesh.weights`, `node.skin`, `node.weights`, `model.skins`, and `model.animations` (`gltf.h`, `gltf.cpp`, `model_asset.h`, `model_asset.cpp`)
- [x] Remap skinning & morph attributes across `GeometryProcessor` welding/optimization and emit leaf-only bypass-cull `GpuCluster`s for dynamic primitives (`geometry_processor.h`, `geometry_processor.cpp`)
- [x] Link `PbrScene::instantiate_model()` skin nodes & default morph weights, and add `compute_skin_matrices()` (`scene.h`, `scene.cpp`)
- [x] Implement `shaders/skin_morph.comp` + `PbrRenderer::prepare_dynamic_instances()` + `pbr.vert` / `shadow.vert` / `shadow_uv.vert` / `cluster_cull.comp` integration
- [x] Add `tests/pbr_animation.cpp`, build (`cmake --build build -j`), and run headless `ctest`

## Verification Status
- `cmake --build build -j`: succeeded with 0 errors and 0 warnings (including `shader_skin_morph.comp`, `vroum3d`, examples, and tests).
- `ctest --test-dir build -R "^(allocator_log|allocator|allocator_nooverlap|allocator_fsb|bag_simple|buffer|vecs|mats|large_buffers|submit_semaphore|gui_elements|geometry_processor|pbr_scene|pbr_animation)$" --output-on-failure`: **14/14 passed** (`Display`-opening tests `pipeline`, `descriptor_sets`, `compute_pipeline` and `ktx-software` tests excluded in headless environment).
