# Current Task: Shared Render Pass Support for `Gui::Base` and `PbrRenderer`

## Goal & Scope
1. Add `Gui::Base::upload_buffers()` and `Gui::Base::record_draws(Core::CommandBufferRef<> cmd_buf)` in `vroum3d/gui/base.h` and `base.cpp`, refactoring `build_render_buffer()` to reuse them without duplicating draw-recording logic.
2. Add `bool end_render_pass = true` to `PbrRenderer::render(...)` and `render_internal(...)` in `vroum3d/pbr/pbr_renderer.h` and `pbr_renderer.cpp` so callers can leave the final main screen render pass open (even with Hi-Z enabled on frame 0 or subsequent frames), record `gui.record_draws(cmd_buf)`, and call `cmd_buf.end_rendering(inst, true)`.
3. Build all targets (`cmake --build build -j`) with zero warnings and run `ctest --test-dir build -R gui_elements --output-on-failure`.

## Plan / Checklist
- [x] Add `upload_buffers()` and `record_draws()` to `Gui::Base` (`base.h`, `base.cpp`)
- [x] Add `bool end_render_pass = true` to `PbrRenderer` (`pbr_renderer.h`, `pbr_renderer.cpp`)
- [x] Build and verify with `cmake --build build -j` and `ctest`

## Verification Status
- `vroum3d`, all GUI examples, `pbr_scene`, `pbr_animation`, and test targets compiled with 0 warnings (pre-existing `examples/pbr_player.cpp` failed `-Werror=unused-but-set-variable` on `npc_id`, untouched).
- `ctest --test-dir /home/redclem/devl/Vroum3d/build -R "gui_elements|pbr_scene|pbr_animation" --output-on-failure`: 3/3 passed.
