# Current Task: Add `FoldableSection` Widget

## Goal & Scope
1. Add `virtual Rect highlight_rect() const { return m_position; }` on `Element` (`base.h`, `base.cpp`) so `FoldableSection` highlights only its header bar.
2. Implement `FoldableSection` (`element.h`, `element.cpp`):
   - Inherits `Frame`, displays a clickable header with a fold/unfold triangle (`▶` / `▼`) beside a `Label` title.
   - Shows/hides an arbitrary child `Element* m_content` underneath, with optional indent/margin.
   - Click on header toggles fold state; also controllable via `set_folded(bool)`, `fold()`, `unfold()`, `toggle_fold()`, and `folded()`.
   - Hiding child clears stale focus via `Base::on_element_hidden()` and triggers `on_layout_change()` so parent `Grid` / `ScrollArea` updates immediately.
3. Add a `FoldableSection` to `examples/gui_dropdown.cpp` (inside `ScrollArea`) and unit tests in `tests/gui_elements.cpp`.

## Plan / Checklist
- [ ] Add `Element::highlight_rect()` in `base.h` & `base.cpp`
- [ ] Declare and implement `FoldableSection` in `element.h` & `element.cpp`
- [ ] Add `FoldableSection` to `examples/gui_dropdown.cpp` and unit tests in `tests/gui_elements.cpp`
- [ ] Build with `cmake --build build` and run `ctest --test-dir build -R gui_elements --output-on-failure`

## Verification Status
- Pending implementation.
