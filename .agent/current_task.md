# Current Task: `Spacer` Element, `Grid` Weights, and Col/Row Spanning

## Goal & Scope
1. Add `Spacer` element (`element.h`, `element.cpp`) with configurable minimum `Extent` (default `{0.0f, 0.0f}`), `buffer_size() == 0`, no-op `upload_buffer` / `record_render_commands`.
2. Add `col_span = 1` and `row_span = 1` to `Grid::PositionOptions` (`element.h`).
3. Add `set_col_weight`, `set_row_weight`, `col_weight`, `row_weight` (default `1.0f`) to `Grid`.
4. Update `Grid::compute_min_dimensions()` (fix `std::min` -> `std::max`, handle `col_span`/`row_span`, compute `m_min_width`/`m_min_height`) and `Grid::arrange()` (weighted extra-space distribution and spanned cell bounds).
5. Update `examples/gui_layers.cpp` (e.g., use `Spacer` + weights + `col_span` for clean HUD/dialogue layout) and add unit tests in `tests/gui_elements.cpp`.

## Plan / Checklist
- [x] Add `Spacer`, `Grid` weights, and `col_span`/`row_span` in `element.h`
- [x] Implement `Spacer` and updated `Grid::compute_min_dimensions()` / `Grid::arrange()` in `element.cpp`
- [x] Update `examples/gui_layers.cpp` and `tests/gui_elements.cpp`
- [x] Build with `cmake --build build -j` and run `ctest --test-dir build -R gui_elements --output-on-failure`

## Verification Status
- `cmake --build build -j` succeeded with 0 warnings.
- `ctest --test-dir build -R gui_elements --output-on-failure`: passed (1/1).
