#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <array>
#include <debug.h>
#include <gui/base.h>
#include <gui/common.h>
#include <gui/element.h>
#include <vroum3d.h>

using namespace Vroum3d;
using namespace Vroum3d::Gui;
using namespace Vroum3d::Math;

int main(int, char*[])
{
  // text_byte_size(0) must not underflow
  check(Element::text_byte_size(0) == 0);
  check(Element::text_byte_size(1) == sizeof(Element::GlyphData) + 4 * sizeof(std::uint16_t));

  // rect_write_buffer produces triangle-strip quad {top-left, top-right, bottom-left, bottom-right}
  std::array<char, sizeof(Element::RectRenderData)> buf{};
  Element::rect_write_buffer(buf.data(), Rect{10.0f, 20.0f, 100.0f, 50.0f});
  const auto &rd = *reinterpret_cast<const Element::RectRenderData*>(buf.data());
  check(rd.points[0].x == 10.0f && rd.points[0].y == 20.0f);
  check(rd.points[1].x == 110.0f && rd.points[1].y == 20.0f);
  check(rd.points[2].x == 10.0f && rd.points[2].y == 70.0f);
  check(rd.points[3].x == 110.0f && rd.points[3].y == 70.0f);

  // RenderCommands stores per-command colors for fills and texts
  RenderCommands rc;
  vec4 red{1.0f, 0.0f, 0.0f, 1.0f};
  vec4 white{1.0f, 1.0f, 1.0f, 1.0f};
  Element::rect_render(rc, 64, red);
  Element::frame_render(rc, 128);
  Element::text_render(rc, 256, 3, 2, white);

  check(rc.fills.size() == 2);
  check(rc.fills[0].buffer_ofs == 64 && rc.fills[0].n_vertex == 4 && rc.fills[0].color == red);
  check(rc.fills[1].buffer_ofs == 128 && rc.fills[1].n_vertex == 10 && rc.fills[1].color == vec4(0.0f, 0.0f, 0.0f, 1.0f));

  check(rc.texts.size() == 1);
  check(rc.texts[0].vertex_buffer_ofs == 256 && rc.texts[0].n_index == 14 && rc.texts[0].texture_id == 2 && rc.texts[0].color == white);

  // Rect::contains checks bounds inclusively
  Rect r{10.0f, 20.0f, 100.0f, 50.0f};
  check(r.contains({10.0f, 20.0f}));
  check(r.contains({110.0f, 70.0f}));
  check(r.contains({50.0f, 40.0f}));
  check(!r.contains({9.9f, 40.0f}));
  check(!r.contains({50.0f, 70.1f}));

  // Event variant helpers
  Event ev_mb{Event::MouseButton{{25.0f, 35.0f}, 1, true, 1}};
  check(ev_mb.is<Event::MouseButton>());
  check(!ev_mb.is<Event::AcquireFocus>());
  const auto* mb = ev_mb.as<Event::MouseButton>();
  check(mb != nullptr && mb->pos.x == 25.0f && mb->pos.y == 35.0f && mb->button == 1 && mb->pressed && mb->clicks == 1);

  Event ev_focus{Event::AcquireFocus{}};
  check(ev_focus.is<Event::AcquireFocus>());

  // Slider range, drag, and scroll behavior (Base* = nullptr is safe for non-Label widgets)
  Slider slider(nullptr, 0.0f, 100.0f, 25.0f);
  slider.set_position({0.0f, 0.0f, 114.0f, 24.0f}); // border=2 -> inner {2, 2, 110, 20}, thumb=10 -> span=100
  check(slider.is_interactive());
  check(slider.hit_test({50.0f, 10.0f}) == &slider);
  check(slider.hit_test({200.0f, 10.0f}) == nullptr);

  float last_slider_val = -1.0f;
  slider.set_on_change([&](float v) { last_slider_val = v; });

  // Click at center (x = 2 + 5 + 50 = 57) -> value 50
  check(slider.on_event(Event{Event::MouseButton{{57.0f, 10.0f}, SDL_BUTTON_LEFT, true, 1}}));
  check(slider.value() == 50.0f && last_slider_val == 50.0f);
  // Drag beyond right edge -> clamps to 100
  check(slider.on_event(Event{Event::MouseMove{{500.0f, 10.0f}, {10.0f, 0.0f}}}));
  check(slider.value() == 100.0f && last_slider_val == 100.0f);
  check(slider.on_event(Event{Event::MouseButton{{500.0f, 10.0f}, SDL_BUTTON_LEFT, false, 1}}));

  // Checkbox square arrange and toggle on click
  Checkbox cb(nullptr, false, 2, 0);
  cb.set_position({0.0f, 0.0f, 60.0f, 20.0f});
  cb.arrange();
  check(cb.position().w == 20.0f && cb.position().h == 20.0f && cb.position().x == 20.0f);

  bool cb_state = false;
  cb.set_on_change([&](bool c) { cb_state = c; });
  check(cb.on_event(Event{Event::MouseButton{{25.0f, 10.0f}, SDL_BUTTON_LEFT, true, 1}}));
  check(cb.on_event(Event{Event::MouseButton{{25.0f, 10.0f}, SDL_BUTTON_LEFT, false, 1}}));
  check(cb.checked() && cb_state);

  // TextEntry alignment, text focus events, and editing without font/Base
  TextEntry te(nullptr, 64, "ab", TextEntry::TextAlign::Centered, 2, 0);
  check(te.wants_text_input());
  check(te.is_interactive());
  check(te.text_align() == TextEntry::TextAlign::Centered);
  te.set_text_align(TextEntry::TextAlign::Left);
  check(te.text_align() == TextEntry::TextAlign::Left);

  std::string submitted;
  te.set_on_submit([&](const std::string &s) { submitted = s; });
  check(te.on_event(Event{Event::Key{SDLK_LEFT, 0, true}}));
  check(te.on_event(Event{Event::Key{SDLK_BACKSPACE, 0, true}}));
  check(te.text() == "b");
  check(te.on_event(Event{Event::Key{SDLK_END, 0, true}}));
  check(te.on_event(Event{Event::Key{SDLK_BACKSPACE, 0, true}}));
  check(te.text().empty());
  te.set_text("hello");
  check(te.on_event(Event{Event::Key{SDLK_RETURN, 0, true}}));
  check(submitted == "hello");

  Event ev_ti{Event::TextInput{"xyz"}};
  check(ev_ti.is<Event::TextInput>() && ev_ti.as<Event::TextInput>()->text == "xyz");

  // DialogueBox alignment, properties, and buffer size
  TextArea dlg(nullptr, 256, "Line 1\nLine 2", TextArea::HorizontalAlign::Centered, TextArea::VerticalAlign::Bottom, 2, 4);
  check(dlg.buffer_size() == Frame::c_buffer_size + sizeof(Element::RectRenderData) + Element::text_byte_size(256));
  check(dlg.horizontal_align() == TextArea::HorizontalAlign::Centered);
  check(dlg.vertical_align() == TextArea::VerticalAlign::Bottom);
  check(dlg.text() == "Line 1\nLine 2");
  dlg.set_horizontal_align(TextArea::HorizontalAlign::Right);
  dlg.set_vertical_align(TextArea::VerticalAlign::Top);
  dlg.set_word_wrap(false);
  check(dlg.horizontal_align() == TextArea::HorizontalAlign::Right);
  check(dlg.vertical_align() == TextArea::VerticalAlign::Top);
  check(!dlg.word_wrap());

  // Visibility, hit_test gating, and container is_or_contains
  check(slider.visible());
  slider.hide();
  check(!slider.visible());
  check(slider.hit_test({50.0f, 10.0f}) == nullptr);
  slider.toggle();
  check(slider.visible());
  check(slider.hit_test({50.0f, 10.0f}) == &slider);

  Grid grid(nullptr);
  grid.add_element(&slider, 0, 0);
  check(grid.is_or_contains(&grid));
  check(grid.is_or_contains(&slider));
  check(!grid.is_or_contains(&cb));
  grid.hide();
  check(grid.hit_test({50.0f, 10.0f}) == nullptr);

  // Spacer, Grid weights, and col/row spanning
  Spacer s_top(nullptr, 100.0f, 20.0f);
  Spacer s_mid(nullptr);
  Spacer s_bot(nullptr, 50.0f, 30.0f);
  check(s_mid.buffer_size() == 0);
  check(s_mid.get_min_dimensions().w == 0.0f && s_mid.get_min_dimensions().h == 0.0f);

  Grid wg(nullptr);
  wg.set_row_weight(0, 0.0f);
  wg.set_row_weight(1, 1.0f);
  wg.set_row_weight(2, 0.0f);
  wg.set_col_weight(0, 1.0f);
  wg.set_col_weight(1, 3.0f);

  wg.add_element(&s_top, 0, 0);
  wg.add_element(&s_mid, 1, 1);
  Grid::PositionOptions span_opts;
  span_opts.col_span = 2;
  wg.add_element(&s_bot, 0, 2, span_opts);

  wg.set_position({0.0f, 0.0f, 300.0f, 250.0f});
  wg.arrange();

  // Row 0 keeps min height 20, Row 2 keeps min height 30, Row 1 absorbs remaining 200
  check(s_top.position().y == 0.0f && s_top.position().h == 20.0f);
  check(s_mid.position().y == 20.0f && s_mid.position().h == 200.0f);
  check(s_bot.position().y == 220.0f && s_bot.position().h == 30.0f);
  // s_bot spans both columns -> full 300px width; col 0 (min 100, weight 1) + col 1 (min 0, weight 3) over 200 extra -> 150 + 150
  check(s_bot.position().x == 0.0f && s_bot.position().w == 300.0f);
  check(s_top.position().w == 150.0f);
  check(s_mid.position().x == 150.0f && s_mid.position().w == 150.0f);

  // Empty trailing/intermediate weighted rows and columns impact layout without elements
  Spacer s_corner(nullptr, 40.0f, 20.0f);
  Grid empty_weighted(nullptr);
  empty_weighted.set_col_weight(0, 0.0f);
  empty_weighted.set_col_weight(2, 1.0f); // col 1 (default 1.0) and col 2 (1.0) have no elements
  empty_weighted.set_row_weight(0, 1.0f);
  empty_weighted.set_row_weight(1, 0.0f); // element is in row 1, pushed to bottom by empty row 0
  empty_weighted.add_element(&s_corner, 0, 1);
  empty_weighted.set_position({0.0f, 0.0f, 240.0f, 120.0f});
  empty_weighted.arrange();
  check(s_corner.position().x == 0.0f && s_corner.position().w == 40.0f);
  check(s_corner.position().y == 100.0f && s_corner.position().h == 20.0f);

  // Scissor stack intersection and RenderCommands capture
  RenderCommands scissor_rc;
  scissor_rc.push_scissor({10.0f, 10.0f, 100.0f, 100.0f});
  scissor_rc.push_scissor({50.0f, 60.0f, 100.0f, 100.0f});
  scissor_rc.fill(0, 4);
  check(scissor_rc.fills.size() == 1 && scissor_rc.fills[0].scissor.has_value());
  check(scissor_rc.fills[0].scissor->x == 50.0f && scissor_rc.fills[0].scissor->y == 60.0f);
  check(scissor_rc.fills[0].scissor->w == 60.0f && scissor_rc.fills[0].scissor->h == 50.0f);
  scissor_rc.pop_scissor();
  scissor_rc.pop_scissor();
  scissor_rc.fill(4, 4);
  check(!scissor_rc.fills[1].scissor.has_value());

  // ScrollArea scroll clamping, wheel scrolling, and clipped hit_test
  Spacer tall_child_top(nullptr, 80.0f, 100.0f);
  Spacer tall_child_bot(nullptr, 80.0f, 100.0f);
  Grid tall_grid(nullptr);
  tall_grid.set_row_weight(0, 0.0f);
  tall_grid.set_row_weight(1, 0.0f);
  tall_grid.add_element(&tall_child_top, 0, 0);
  tall_grid.add_element(&tall_child_bot, 0, 1);

  ScrollArea sa(nullptr, &tall_grid, 2.0f, 0.0f);
  sa.set_position({0.0f, 0.0f, 100.0f, 84.0f}); // inner height = 80, content height = 200 -> max_scroll = 120
  sa.arrange();
  check(sa.needs_scrollbar());
  check(sa.max_scroll() == 120.0f);
  check(sa.scroll_offset() == 0.0f);
  check(tall_grid.position().y == 2.0f);

  // Scroll down by 2 steps (delta.y = -2 * 24 = +48 offset)
  check(sa.on_event(Event{Event::Scroll{{50.0f, 40.0f}, {0.0f, -2.0f}}}));
  check(sa.scroll_offset() == 48.0f);
  check(tall_grid.position().y == 2.0f - 48.0f);

  // Clamp beyond max_scroll
  sa.set_scroll_offset(999.0f);
  check(sa.scroll_offset() == 120.0f);

  // ScrollArea content_margin insets content and increases scrollable height
  sa.set_scroll_offset(0.0f);
  sa.set_content_margin(5.0f);
  check(sa.max_scroll() == 130.0f);
  check(tall_grid.position().x == 7.0f && tall_grid.position().y == 7.0f);
  check(tall_grid.position().w == 100.0f - 4.0f - sa.scrollbar_width() - 10.0f);

  // Automatic layout propagation through FramedElement -> Grid
  Spacer inner_sp(nullptr, 20.0f, 10.0f);
  Spacer sibling_sp(nullptr, 20.0f, 10.0f);
  FramedElement framed(nullptr, &inner_sp, 2.0f, 0.0f);
  check(inner_sp.parent_element() == &framed);

  Grid prop_grid(nullptr);
  prop_grid.set_col_weight(0, 0.0f);
  prop_grid.set_col_weight(1, 1.0f);
  prop_grid.add_element(&framed, 0, 0);
  prop_grid.add_element(&sibling_sp, 1, 0);
  prop_grid.set_position({0.0f, 0.0f, 200.0f, 50.0f});
  prop_grid.arrange();
  check(framed.position().w == 24.0f && sibling_sp.position().x == 24.0f);

  // Updating inner_sp min size or framed border propagates through on_layout_change()
  inner_sp.set_min_size({60.0f, 10.0f});
  check(framed.position().w == 64.0f && sibling_sp.position().x == 64.0f);

  framed.set_border(5.0f);
  check(framed.position().w == 70.0f && sibling_sp.position().x == 70.0f);

  // Changing Grid weight dynamically re-arranges
  prop_grid.set_col_weight(0, 1.0f);
  prop_grid.set_col_weight(1, 1.0f);
  check(framed.position().w > 70.0f);

  // Font::glyph_count with nullptr atlas uses pack_ranges
  check(Font::glyph_count(nullptr, "Hello!") == 6);
  check(Font::glyph_count(nullptr, "A\nB") == 2); // '\n' is outside pack_ranges
  Label null_font_lbl(nullptr, "Test");
  check(null_font_lbl.buffer_size() == Element::text_byte_size(4));

  // FoldableSection fold/unfold, header click, hit_test, and min dimensions
  Spacer fold_child(nullptr, 100.0f, 60.0f);
  FoldableSection fs(nullptr, std::uint32_t(16), "Section", &fold_child, false, 2.0f, 0.0f);
  check(!fs.folded());
  Extent open_min = fs.get_min_dimensions();
  fs.set_position({0.0f, 0.0f, 150.0f, open_min.h});
  fs.arrange();
  check(fs.highlight_rect().h < open_min.h);
  check(fs.hit_test({10.0f, 5.0f}) == &fs);

  // Click header to fold
  check(fs.on_event(Event{Event::MouseButton{{10.0f, 5.0f}, SDL_BUTTON_LEFT, true, 1}}));
  check(fs.on_event(Event{Event::MouseButton{{10.0f, 5.0f}, SDL_BUTTON_LEFT, false, 1}}));
  check(fs.folded());
  Extent folded_min = fs.get_min_dimensions();
  check(folded_min.h < open_min.h);
  check(fs.hit_test({50.0f, folded_min.h + 10.0f}) == nullptr);

  // Programmatic unfold
  fs.unfold();
  check(!fs.folded());

  // Frame::highlight_rect excludes margin and border
  Frame hl_frame(nullptr, 2.0f, 4.0f);
  hl_frame.set_position({0.0f, 0.0f, 100.0f, 40.0f});
  Rect hl_r = hl_frame.highlight_rect();
  check(hl_r.x == 6.0f && hl_r.y == 6.0f && hl_r.w == 88.0f && hl_r.h == 28.0f);

  // Grid WeightMode::Proportional with and without respect_min_size
  Spacer p_small(nullptr, 40.0f, 20.0f);
  Spacer p_large(nullptr, 220.0f, 20.0f);
  Grid pgrid(nullptr);
  pgrid.set_weight_mode(Grid::WeightMode::Proportional);
  pgrid.set_col_weight(0, 1.0f);
  pgrid.set_col_weight(1, 1.0f);
  pgrid.add_element(&p_small, 0, 0);
  pgrid.add_element(&p_large, 1, 0);
  pgrid.set_position({0.0f, 0.0f, 300.0f, 40.0f});
  pgrid.arrange();

  // respect_min_size == true (default): p_large (min 220 > 150) clamps to 220, p_small gets 80
  check(p_large.position().w == 220.0f && p_small.position().w == 80.0f);

  // When both fit within their proportional share (total 500 -> 250 each), they are equal
  pgrid.set_position({0.0f, 0.0f, 500.0f, 40.0f});
  pgrid.arrange();
  check(p_small.position().w == 250.0f && p_large.position().w == 250.0f);

  // respect_min_size == false: pure proportional even below min size
  pgrid.set_position({0.0f, 0.0f, 300.0f, 40.0f});
  pgrid.set_respect_min_size(false);
  check(p_small.position().w == 150.0f && p_large.position().w == 150.0f);

  // Invisible elements skip min_size and margin in Grid::compute_min_dimensions(), while weights still apply
  Spacer vis_sp(nullptr, 50.0f, 20.0f);
  Spacer hid_sp(nullptr, 80.0f, 40.0f);
  hid_sp.hide();

  Grid vis_grid(nullptr);
  Grid::PositionOptions marg_opts;
  marg_opts.margin = 10.0f;
  vis_grid.set_col_weight(0, 1.0f);
  vis_grid.set_col_weight(1, 1.0f);
  vis_grid.add_element(&vis_sp, 0, 0, marg_opts);
  vis_grid.add_element(&hid_sp, 1, 0, marg_opts);

  Extent vis_min = vis_grid.get_min_dimensions();
  check(vis_min.w == 70.0f && vis_min.h == 40.0f); // only vis_sp (50+20, 20+20), hid_sp skipped
  vis_grid.set_position({0.0f, 0.0f, 170.0f, 40.0f});
  vis_grid.arrange();
  // Remaining 100px split equally (weight 1:1) -> col 0 gets 70+50=120 (vis_sp=100), col 1 gets 0+50=50
  check(vis_sp.position().w == 100.0f);

  return 0;
}
