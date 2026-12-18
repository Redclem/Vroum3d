# Current Task: Scissor Stack, `Base` Popups, `ScrollArea`, and `Dropdown`

## Goal & Scope
1. Add scissor stack (`push_scissor`, `pop_scissor`, `current_scissor`) and per-command `std::optional<Rect> scissor` to `RenderCommands` (`common.h`), and apply `vkCmdSetScissor` per command in `Base::build_render_buffer()` (`base.cpp`).
2. Add popup overlay support (`m_popup_elem`, `m_popup_owner`, `set_popup_elem`, `close_popup`) to `Base` (`base.h`, `base.cpp`), plus scroll-event bubbling to ancestors in `Base::handle_event`.
3. Implement `ScrollArea` (`element.h`, `element.cpp`) wrapping an arbitrary `Element*` with clipped rendering/hit-testing, mouse wheel scrolling, and draggable scrollbar thumb.
4. Implement `Dropdown` (`element.h`, `element.cpp`) using `Base` popup + `ScrollArea` with surrounding-space awareness (opening downward or upward).
5. Add `examples/gui_dropdown.cpp` (with `Dropdown` + `ScrollArea` keybinding list) and unit tests in `tests/gui_elements.cpp`.

## Plan / Checklist
- [x] Add scissor stack to `common.h` and `vkCmdSetScissor` per command in `base.cpp`
- [x] Add popup overlay & scroll bubbling to `base.h` & `base.cpp`
- [x] Implement `ScrollArea` and `Dropdown` in `element.h` & `element.cpp`
- [x] Add `examples/gui_dropdown.cpp` and unit tests in `tests/gui_elements.cpp`
- [x] Build with `cmake --build build` and run `ctest --test-dir build -R gui_elements --output-on-failure`

## Verification Status
- `cmake --build build --target gui_dropdown test_gui_elements -j` succeeded with 0 warnings.
- `ctest --test-dir build -R gui_elements --output-on-failure`: passed (1/1).
