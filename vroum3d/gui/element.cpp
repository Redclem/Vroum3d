#include "element.h"

#include "../core/vkutil.h"
#include "../volk_wrapper.h"
#include "base.h"
#include "common.h"

#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <algorithm>
#include <cassert>
#include <numeric>

using namespace Vroum3d::Gui;

void Element::init()
{
  base()->register_element(this);
}

void Element::arrange() {}

bool Element::is_hovered() const
{
  return m_base && m_base->hovered_elem() == this;
}

bool Element::is_active() const
{
  return m_base && m_base->active_elem() == this;
}

bool Element::is_text_focused() const
{
  return m_base && m_base->text_focus_elem() == this;
}

void Element::set_visible(bool v)
{
  if(m_visible == v)
    return;
  m_visible = v;
  if(!m_visible && m_base)
    m_base->on_element_hidden(this);
  on_layout_change();
}

void Frame::init()
{
  Element::init();
}

void Frame::upload_buffer(char* buffer_data_ptr)
{
  frame_write_buffer(buffer_data_ptr + Element::c_buffer_size + m_buffer_offset, Rect(position()).shrink(m_margin), m_border);
}

void Frame::record_render_commands(RenderCommands &rc)
{
  frame_render(rc, m_buffer_offset + Element::c_buffer_size, m_color);
}

void Vroum3d::Gui::Image::init()
{
  Element::init();
}

void Vroum3d::Gui::Image::upload_buffer(char* buffer_data_ptr)
{
  RenderData &rd = *reinterpret_cast<RenderData*>(buffer_data_ptr + Element::c_buffer_size + m_buffer_offset);

  auto points = position().rect_points();

  rd.points = {{{points[0], m_texture_offset},
                {points[1], m_texture_offset + Math::vec2{m_texture_extent.x, 0}},
                {points[3], m_texture_offset + Math::vec2{0, m_texture_extent.y}},
                {points[2], m_texture_offset + m_texture_extent}}};
}

void Vroum3d::Gui::Image::record_render_commands(RenderCommands &rc)
{
  rc.texture(m_buffer_offset + Element::c_buffer_size, 4, m_texture->set_index);
}

void Vroum3d::Gui::Image::arrange()
{
  auto w = m_texture->w, h = m_texture->h;

  auto th = m_position.w * h / w;

  if(m_position.h < th) // Image too "tall"
  {
    auto w_red = m_position.w - m_position.h * w / h;
    assert(m_position.w >= m_position.h * w / h);
    m_position.x += w_red / 2;
    m_position.w -= w_red;
  }
  else
  {
    auto h_red = m_position.h - th;
    m_position.y += h_red / 2;
    m_position.h -= h_red;
  }
}

void Label::init()
{
  Element::init();
  if(m_font == nullptr)
    m_font = base()->default_font();
}

void Label::upload_buffer(char* buffer_data_ptr)
{
  m_n_glyphs = text_write_buffer(buffer_data_ptr + Element::c_buffer_size + m_buffer_offset, m_font->glyphs, m_text, m_text_orig);
}

void Label::arrange()
{
  if(!m_font)
    return;

  Rect inner = Rect(position()).shrink(m_padding);
  Rect bbox = m_font->glyphs.compute_text_size(m_text);

  m_text_orig = {inner.x + inner.w / 2 - bbox.w / 2, inner.y + inner.h / 2 - bbox.h / 2};

  m_text_orig -= Math::vec2{bbox.x, bbox.y};
}

void Label::record_render_commands(RenderCommands &rc)
{
  text_render(rc, m_buffer_offset, m_n_glyphs, m_font->set_index, m_color);
}

Extent Label::get_min_dimensions()
{
  Extent e = m_font ? m_font->glyphs.compute_text_size(m_text).extent() : Extent{0.0f, 0.0f};
  e.w += 2.0f * m_padding;
  e.h += 2.0f * m_padding;
  return e;
}

void Grid::init()
{
  Element::init();
  for(auto &elem: m_grid_elements) elem.elem->init();
}

Extent Grid::get_min_dimensions()
{
  compute_min_dimensions();

  return {m_min_width, m_min_height};
}

void Grid::arrange()
{
  if(m_grid_elements.empty())
    return;

  compute_min_dimensions();

  std::size_t n_cols = m_min_col_width.size();
  std::size_t n_rows = m_min_row_height.size();

  auto distribute_sizes = [&](px_t total_size, const std::vector<px_t> &mins, auto weight_fn) {
    std::size_t n = mins.size();
    std::vector<px_t> out(n, 0.0f);

    if(m_weight_mode == WeightMode::RemainingSpace)
    {
      px_t sum_min = std::accumulate(mins.begin(), mins.end(), 0.0f);
      px_t extra = m_respect_min_size ? std::max(0.0f, total_size - sum_min) : (total_size - sum_min);
      float total_w = 0.0f;
      for(std::size_t i = 0; i < n; ++i) total_w += weight_fn(std::uint32_t(i));
      for(std::size_t i = 0; i < n; ++i)
        out[i] = std::max(0.0f, mins[i] + (total_w > 0.0f ? extra * (weight_fn(std::uint32_t(i)) / total_w) : 0.0f));
      return out;
    }

    if(!m_respect_min_size)
    {
      float total_w = 0.0f;
      for(std::size_t i = 0; i < n; ++i) total_w += weight_fn(std::uint32_t(i));
      for(std::size_t i = 0; i < n; ++i) out[i] = (total_w > 0.0f) ? (total_size * (weight_fn(std::uint32_t(i)) / total_w)) : 0.0f;
      return out;
    }

    std::vector<bool> locked(n, false);
    px_t rem_size = total_size;
    for(std::size_t i = 0; i < n; ++i) out[i] = mins[i];

    while(true)
    {
      float rem_weight = 0.0f;
      for(std::size_t i = 0; i < n; ++i)
      {
        if(!locked[i])
          rem_weight += weight_fn(std::uint32_t(i));
      }
      if(rem_weight <= 0.0f)
        break;

      bool changed = false;
      px_t avail = std::max(0.0f, rem_size);
      for(std::size_t i = 0; i < n; ++i)
      {
        if(locked[i])
          continue;
        px_t share = avail * (weight_fn(std::uint32_t(i)) / rem_weight);
        if(share < mins[i])
        {
          out[i] = mins[i];
          locked[i] = true;
          rem_size -= mins[i];
          changed = true;
        }
      }
      if(!changed)
      {
        for(std::size_t i = 0; i < n; ++i)
        {
          if(!locked[i])
            out[i] = avail * (weight_fn(std::uint32_t(i)) / rem_weight);
        }
        break;
      }
    }
    return out;
  };

  std::vector<px_t> col_w = distribute_sizes(position().w, m_min_col_width, [&](std::uint32_t c) { return col_weight(c); });
  std::vector<px_t> row_h = distribute_sizes(position().h, m_min_row_height, [&](std::uint32_t r) { return row_weight(r); });

  std::vector<px_t> col_x(n_cols), row_y(n_rows);
  std::exclusive_scan(col_w.begin(), col_w.end(), col_x.begin(), position().x);
  std::exclusive_scan(row_h.begin(), row_h.end(), row_y.begin(), position().y);

  auto position_with_positionning = [&](PositionOptions::Positionning psing, float init_val, float init_width, float min, float &out_val, float &out_width) {
    switch(psing)
    {
      using enum PositionOptions::Positionning;
    case Fill:
      out_val = init_val;
      out_width = init_width;
      return;
    case Low:
      out_val = init_val;
      out_width = min;
      return;
    case High:
      out_val = init_val + init_width - min;
      out_width = min;
      return;
    case Centered: out_val = init_val + (init_width - min) / 2.0f; out_width = min;
    }
  };

  for(auto &elem: m_grid_elements)
  {
    const PositionOptions &po = elem.pos_options;
    std::uint32_t c_span = std::max<std::uint32_t>(1, po.col_span);
    std::uint32_t r_span = std::max<std::uint32_t>(1, po.row_span);

    px_t cell_w = 0.0f;
    for(std::uint32_t c = elem.col; c < elem.col + c_span; ++c) cell_w += col_w[c];

    px_t cell_h = 0.0f;
    for(std::uint32_t r = elem.row; r < elem.row + r_span; ++r) cell_h += row_h[r];

    float x, y, w, h;
    position_with_positionning(po.horizontal_position, col_x[elem.col] + po.margin, cell_w - 2 * po.margin, elem.get_min_size().w, x, w);
    position_with_positionning(po.vertical_position, row_y[elem.row] + po.margin, cell_h - 2 * po.margin, elem.get_min_size().h, y, h);

    elem.elem->set_position({x, y, w, h});
    elem.elem->arrange();
  }
}

void Grid::record_render_commands(RenderCommands &rc)
{
  if(!visible())
    return;
  for(auto &elem: m_grid_elements)
  {
    if(elem.elem->visible())
      elem.elem->record_render_commands(rc);
  }
}

Element* Grid::hit_test(Point p)
{
  if(!visible())
    return nullptr;
  for(auto it = m_grid_elements.rbegin(); it != m_grid_elements.rend(); ++it)
  {
    if(Element* hit = it->elem->hit_test(p))
      return hit;
  }
  return nullptr;
}

bool Grid::is_or_contains(const Element* target) const
{
  if(this == target)
    return true;
  for(const auto &elem: m_grid_elements)
  {
    if(elem.elem->is_or_contains(target))
      return true;
  }
  return false;
}

void Grid::compute_min_dimensions()
{
  m_min_col_width.clear();
  m_min_row_height.clear();

  for(auto &elem: m_grid_elements)
  {
    std::uint32_t c_span = std::max<std::uint32_t>(1, elem.pos_options.col_span);
    std::uint32_t r_span = std::max<std::uint32_t>(1, elem.pos_options.row_span);

    if(m_min_col_width.size() < elem.col + c_span)
      m_min_col_width.resize(elem.col + c_span, 0.0f);
    if(m_min_row_height.size() < elem.row + r_span)
      m_min_row_height.resize(elem.row + r_span, 0.0f);

    if(!elem.elem->visible())
      continue;

    auto [w, h] = elem.compute_min_size();
    w += 2 * elem.pos_options.margin;
    h += 2 * elem.pos_options.margin;

    if(c_span == 1)
      m_min_col_width[elem.col] = std::max(m_min_col_width[elem.col], w);
    if(r_span == 1)
      m_min_row_height[elem.row] = std::max(m_min_row_height[elem.row], h);
  }

  for(const auto &elem: m_grid_elements)
  {
    if(!elem.elem->visible())
      continue;

    std::uint32_t c_span = std::max<std::uint32_t>(1, elem.pos_options.col_span);
    std::uint32_t r_span = std::max<std::uint32_t>(1, elem.pos_options.row_span);

    if(c_span > 1)
    {
      px_t req_w = elem.min_size.w + 2 * elem.pos_options.margin;
      px_t cur_w = 0.0f;
      for(std::uint32_t c = elem.col; c < elem.col + c_span; ++c) cur_w += m_min_col_width[c];
      if(cur_w < req_w)
      {
        px_t add = (req_w - cur_w) / float(c_span);
        for(std::uint32_t c = elem.col; c < elem.col + c_span; ++c) m_min_col_width[c] += add;
      }
    }

    if(r_span > 1)
    {
      px_t req_h = elem.min_size.h + 2 * elem.pos_options.margin;
      px_t cur_h = 0.0f;
      for(std::uint32_t r = elem.row; r < elem.row + r_span; ++r) cur_h += m_min_row_height[r];
      if(cur_h < req_h)
      {
        px_t add = (req_h - cur_h) / float(r_span);
        for(std::uint32_t r = elem.row; r < elem.row + r_span; ++r) m_min_row_height[r] += add;
      }
    }
  }

  if(m_min_col_width.size() < m_col_weights.size())
    m_min_col_width.resize(m_col_weights.size(), 0.0f);
  if(m_min_row_height.size() < m_row_weights.size())
    m_min_row_height.resize(m_row_weights.size(), 0.0f);

  m_min_width = std::accumulate(m_min_col_width.begin(), m_min_col_width.end(), 0.0f);
  m_min_height = std::accumulate(m_min_row_height.begin(), m_min_row_height.end(), 0.0f);
}

void FramedElement::init()
{
  Frame::init();
  if(m_contained_element)
  {
    m_contained_element->set_parent_element(this);
    m_contained_element->init();
  }
}

Extent FramedElement::get_min_dimensions()
{
  Extent inner = m_contained_element->get_min_dimensions();
  inner.w += 2 * border();
  inner.h += 2 * margin();

  return inner;
}

void FramedElement::record_render_commands(RenderCommands &rc)
{
  if(!visible())
    return;
  Frame::record_render_commands(rc);
  if(m_contained_element && m_contained_element->visible())
    m_contained_element->record_render_commands(rc);
}

void FramedElement::arrange()
{
  auto bord_marg = border() + margin();
  m_contained_element->set_position({position().x + bord_marg, position().y + bord_marg, position().w - 2.0f * bord_marg, position().h - 2.0f * bord_marg});
  m_contained_element->arrange();
}

Element* FramedElement::hit_test(Point p)
{
  if(!visible())
    return nullptr;
  return m_contained_element ? m_contained_element->hit_test(p) : nullptr;
}

bool FramedElement::is_or_contains(const Element* target) const
{
  return this == target || (m_contained_element && m_contained_element->is_or_contains(target));
}

void Button::init()
{
  Frame::init();
  m_label.init();
  m_label.set_parent_element(this);
}

void Button::upload_buffer(char* buffer_data_ptr)
{
  Frame::upload_buffer(buffer_data_ptr);
  rect_write_buffer(buffer_data_ptr + Element::c_buffer_size + m_buffer_offset + Frame::c_buffer_size, Rect(position()).shrink(margin()));
}

Extent Button::get_min_dimensions()
{
  Extent inner = m_label.get_min_dimensions();
  auto bord_marg = border() + margin();
  return {inner.w + 2.0f * bord_marg, inner.h + 2.0f * bord_marg};
}

void Button::arrange()
{
  auto bord_marg = border() + margin();
  m_label.set_position({position().x + bord_marg, position().y + bord_marg, position().w - 2.0f * bord_marg, position().h - 2.0f * bord_marg});
  m_label.arrange();
}

void Button::record_render_commands(RenderCommands &rc)
{
  rect_render(rc, m_buffer_offset + Element::c_buffer_size + Frame::c_buffer_size, m_bg_color);
  Frame::record_render_commands(rc);
  m_label.record_render_commands(rc);
}

bool Button::on_event(const Event &ev)
{
  if(const auto* mb = ev.as<Event::MouseButton>())
  {
    if(mb->button == SDL_BUTTON_LEFT)
    {
      if(mb->pressed)
      {
        m_pressed = true;
        return true;
      }
      bool was_pressed = m_pressed;
      m_pressed = false;
      if(was_pressed && position().contains(mb->pos) && m_on_click)
        m_on_click();
      return true;
    }
  }
  else if(ev.is<Event::LoseFocus>())
  {
    m_pressed = false;
  }
  return false;
}

void ProgressBar::init()
{
  Frame::init();
  m_label.init();
  m_label.set_parent_element(this);
}

void ProgressBar::set_value(float v)
{
  m_value = std::clamp(v, 0.0f, 1.0f);
}

void ProgressBar::upload_buffer(char* buffer_data_ptr)
{
  Frame::upload_buffer(buffer_data_ptr);

  char* base_ptr = buffer_data_ptr + Element::c_buffer_size + m_buffer_offset + Frame::c_buffer_size;
  rect_write_buffer(base_ptr, Rect(position()).shrink(margin()));

  Rect inner = Rect(position()).shrink(margin() + border());
  float t = std::clamp(m_value, 0.0f, 1.0f);
  Rect fill_rect = inner;

  switch(m_direction)
  {
  case FillDirection::LeftToRight: fill_rect.w = inner.w * t; break;
  case FillDirection::RightToLeft:
    fill_rect.x = inner.x + inner.w * (1.0f - t);
    fill_rect.w = inner.w * t;
    break;
  case FillDirection::TopToBottom: fill_rect.h = inner.h * t; break;
  case FillDirection::BottomToTop:
    fill_rect.y = inner.y + inner.h * (1.0f - t);
    fill_rect.h = inner.h * t;
    break;
  }

  rect_write_buffer(base_ptr + sizeof(RectRenderData), fill_rect);
}

Extent ProgressBar::get_min_dimensions()
{
  Extent inner = m_label.get_min_dimensions();
  auto bord_marg = border() + margin();
  return {inner.w + 2.0f * bord_marg, inner.h + 2.0f * bord_marg};
}

void ProgressBar::arrange()
{
  auto bord_marg = border() + margin();
  m_label.set_position({position().x + bord_marg, position().y + bord_marg, position().w - 2.0f * bord_marg, position().h - 2.0f * bord_marg});
  m_label.arrange();
}

void ProgressBar::record_render_commands(RenderCommands &rc)
{
  VkDeviceSize base_ofs = m_buffer_offset + Element::c_buffer_size + Frame::c_buffer_size;
  rect_render(rc, base_ofs, m_bg_color);
  if(m_value > 0.0f)
    rect_render(rc, base_ofs + sizeof(RectRenderData), m_fill_color);
  Frame::record_render_commands(rc);
  m_label.record_render_commands(rc);
}

Slider::Slider(Base* base, float min_val, float max_val, float value, Orientation orientation, px_t border, px_t margin) :
  Frame(base, border, margin), m_min(min_val), m_max(max_val), m_value(value), m_orientation(orientation)
{
  set_range(min_val, max_val);
  set_highlight_color({1.0f, 1.0f, 1.0f, 0.15f});
}

void Slider::set_value(float v)
{
  m_value = std::clamp(v, m_min, m_max);
}

void Slider::set_range(float min_val, float max_val)
{
  if(min_val > max_val)
    std::swap(min_val, max_val);
  m_min = min_val;
  m_max = max_val;
  m_value = std::clamp(m_value, m_min, m_max);
}

float Slider::normalized_value() const
{
  if(m_max <= m_min)
    return 0.0f;
  return std::clamp((m_value - m_min) / (m_max - m_min), 0.0f, 1.0f);
}

void Slider::update_from_point(Point p)
{
  Rect inner = Rect(position()).shrink(margin() + border());
  float t = 0.0f;

  if(m_orientation == Orientation::Horizontal)
  {
    px_t tw = std::min(m_thumb_size, inner.w);
    px_t span = inner.w - tw;
    if(span > 0.0f)
      t = (p.x - (inner.x + tw * 0.5f)) / span;
    else if(inner.w > 0.0f)
      t = (p.x - inner.x) / inner.w;
  }
  else
  {
    px_t th = std::min(m_thumb_size, inner.h);
    px_t span = inner.h - th;
    if(span > 0.0f)
      t = ((inner.y + inner.h - th * 0.5f) - p.y) / span;
    else if(inner.h > 0.0f)
      t = ((inner.y + inner.h) - p.y) / inner.h;
  }

  t = std::clamp(t, 0.0f, 1.0f);
  float new_val = m_min + t * (m_max - m_min);
  if(new_val != m_value)
  {
    m_value = new_val;
    if(m_on_change)
      m_on_change(m_value);
  }
}

void Slider::upload_buffer(char* buffer_data_ptr)
{
  Frame::upload_buffer(buffer_data_ptr);

  char* base_ptr = buffer_data_ptr + Element::c_buffer_size + m_buffer_offset + Frame::c_buffer_size;
  rect_write_buffer(base_ptr, Rect(position()).shrink(margin()));

  Rect inner = Rect(position()).shrink(margin() + border());
  float t = normalized_value();

  Rect fill_rect = inner;
  Rect thumb_rect = inner;

  if(m_orientation == Orientation::Horizontal)
  {
    px_t tw = std::min(m_thumb_size, inner.w);
    px_t span = inner.w - tw;
    px_t thumb_x = inner.x + span * t;

    fill_rect.w = (thumb_x + tw * 0.5f) - inner.x;
    thumb_rect.x = thumb_x;
    thumb_rect.w = tw;
  }
  else
  {
    px_t th = std::min(m_thumb_size, inner.h);
    px_t span = inner.h - th;
    px_t thumb_y = inner.y + span * (1.0f - t);

    fill_rect.y = thumb_y + th * 0.5f;
    fill_rect.h = (inner.y + inner.h) - fill_rect.y;
    thumb_rect.y = thumb_y;
    thumb_rect.h = th;
  }

  rect_write_buffer(base_ptr + sizeof(RectRenderData), fill_rect);
  rect_write_buffer(base_ptr + 2 * sizeof(RectRenderData), thumb_rect);
}

Extent Slider::get_min_dimensions()
{
  auto bord_marg = border() + margin();
  if(m_orientation == Orientation::Horizontal)
    return {2.0f * bord_marg + 40.0f, 2.0f * bord_marg + 16.0f};
  return {2.0f * bord_marg + 16.0f, 2.0f * bord_marg + 40.0f};
}

void Slider::record_render_commands(RenderCommands &rc)
{
  VkDeviceSize base_ofs = m_buffer_offset + Element::c_buffer_size + Frame::c_buffer_size;
  rect_render(rc, base_ofs, m_bg_color);
  if(normalized_value() > 0.0f)
    rect_render(rc, base_ofs + sizeof(RectRenderData), m_fill_color);
  rect_render(rc, base_ofs + 2 * sizeof(RectRenderData), m_thumb_color);
  Frame::record_render_commands(rc);
}

bool Slider::on_event(const Event &ev)
{
  if(const auto* mb = ev.as<Event::MouseButton>())
  {
    if(mb->button == SDL_BUTTON_LEFT)
    {
      if(mb->pressed)
      {
        m_dragging = true;
        update_from_point(mb->pos);
      }
      else
      {
        m_dragging = false;
      }
      return true;
    }
  }
  else if(const auto* mm = ev.as<Event::MouseMove>())
  {
    if(m_dragging)
    {
      update_from_point(mm->pos);
      return true;
    }
  }
  else if(const auto* sc = ev.as<Event::Scroll>())
  {
    if(m_max > m_min && sc->delta.y != 0.0f)
    {
      float step = 0.05f * (m_max - m_min) * sc->delta.y;
      float new_val = std::clamp(m_value + step, m_min, m_max);
      if(new_val != m_value)
      {
        m_value = new_val;
        if(m_on_change)
          m_on_change(m_value);
      }
      return true;
    }
  }
  return false;
}

void LabeledSlider::init()
{
  Slider::init();
  m_label.init();
  m_label.set_parent_element(this);
}

Extent LabeledSlider::get_min_dimensions()
{
  Extent slider_min = Slider::get_min_dimensions();
  Extent inner = m_label.get_min_dimensions();
  auto bord_marg = border() + margin();
  return {std::max(slider_min.w, inner.w + 2.0f * bord_marg), std::max(slider_min.h, inner.h + 2.0f * bord_marg)};
}

void LabeledSlider::arrange()
{
  auto bord_marg = border() + margin();
  m_label.set_position({position().x + bord_marg, position().y + bord_marg, position().w - 2.0f * bord_marg, position().h - 2.0f * bord_marg});
  m_label.arrange();
}

void LabeledSlider::record_render_commands(RenderCommands &rc)
{
  Slider::record_render_commands(rc);
  m_label.record_render_commands(rc);
}

Checkbox::Checkbox(Base* base, bool checked, px_t border, px_t margin) : Frame(base, border, margin), m_checked(checked)
{
  set_highlight_color({1.0f, 1.0f, 1.0f, 0.2f});
}

void Checkbox::set_checked(bool c)
{
  m_checked = c;
}

void Checkbox::toggle()
{
  m_checked = !m_checked;
  if(m_on_change)
    m_on_change(m_checked);
}

void Checkbox::upload_buffer(char* buffer_data_ptr)
{
  Frame::upload_buffer(buffer_data_ptr);

  char* base_ptr = buffer_data_ptr + Element::c_buffer_size + m_buffer_offset + Frame::c_buffer_size;
  rect_write_buffer(base_ptr, Rect(position()).shrink(margin()));
  rect_write_buffer(base_ptr + sizeof(RectRenderData), Rect(position()).shrink(margin() + border() + m_check_padding));
}

Extent Checkbox::get_min_dimensions()
{
  auto bord_marg = border() + margin();
  return {2.0f * bord_marg + 16.0f, 2.0f * bord_marg + 16.0f};
}

void Checkbox::arrange()
{
  px_t side = std::min(m_position.w, m_position.h);
  m_position.x += (m_position.w - side) * 0.5f;
  m_position.y += (m_position.h - side) * 0.5f;
  m_position.w = side;
  m_position.h = side;
}

void Checkbox::record_render_commands(RenderCommands &rc)
{
  VkDeviceSize base_ofs = m_buffer_offset + Element::c_buffer_size + Frame::c_buffer_size;
  rect_render(rc, base_ofs, m_bg_color);
  if(m_checked)
    rect_render(rc, base_ofs + sizeof(RectRenderData), m_check_color);
  Frame::record_render_commands(rc);
}

bool Checkbox::on_event(const Event &ev)
{
  if(const auto* mb = ev.as<Event::MouseButton>())
  {
    if(mb->button == SDL_BUTTON_LEFT)
    {
      if(mb->pressed)
      {
        m_pressed = true;
        return true;
      }
      bool was_pressed = m_pressed;
      m_pressed = false;
      if(was_pressed && position().contains(mb->pos))
        toggle();
      return true;
    }
  }
  else if(ev.is<Event::LoseFocus>())
  {
    m_pressed = false;
  }
  return false;
}

void TextEntry::init()
{
  Frame::init();
  if(m_font == nullptr)
    m_font = base()->default_font();
}

std::size_t TextEntry::prev_utf8_pos(std::size_t pos) const
{
  if(pos == 0)
    return 0;
  --pos;
  while(pos > 0 && (static_cast<unsigned char>(m_text[pos]) & 0xC0) == 0x80) --pos;
  return pos;
}

std::size_t TextEntry::next_utf8_pos(std::size_t pos) const
{
  if(pos >= m_text.size())
    return m_text.size();
  ++pos;
  while(pos < m_text.size() && (static_cast<unsigned char>(m_text[pos]) & 0xC0) == 0x80) ++pos;
  return pos;
}

float TextEntry::cursor_advance() const
{
  if(!m_font || m_cursor_pos == 0)
    return 0.0f;
  float adv = 0.0f;
  m_font->glyphs.iterate_unicode_points(std::string_view(m_text).substr(0, m_cursor_pos), [&](char32_t cp) {
    if(auto it = m_font->glyphs.find(cp); it != m_font->glyphs.end())
      adv += it->second.adv;
  });
  return adv;
}

void TextEntry::update_cursor_from_x(px_t x)
{
  if(!m_font)
  {
    m_cursor_pos = m_text.size();
    return;
  }
  float rel_x = x - m_text_orig.x;
  if(rel_x <= 0.0f)
  {
    m_cursor_pos = 0;
    return;
  }

  float adv = 0.0f;
  std::size_t pos = 0;
  while(pos < m_text.size())
  {
    std::size_t next = next_utf8_pos(pos);
    float glyph_adv = 0.0f;
    m_font->glyphs.iterate_unicode_points(std::string_view(m_text).substr(pos, next - pos), [&](char32_t cp) {
      if(auto it = m_font->glyphs.find(cp); it != m_font->glyphs.end())
        glyph_adv += it->second.adv;
    });
    if(rel_x < adv + glyph_adv * 0.5f)
    {
      m_cursor_pos = pos;
      return;
    }
    adv += glyph_adv;
    pos = next;
  }
  m_cursor_pos = m_text.size();
}

void TextEntry::arrange()
{
  if(!m_font)
    return;

  px_t target_h = m_font->glyphs.font_height() + 2.0f * (border() + margin());
  if(m_position.h > target_h)
  {
    m_position.y += (m_position.h - target_h) * 0.5f;
    m_position.h = target_h;
  }

  Rect inner = Rect(position()).shrink(margin() + border());
  Rect bbox = m_font->glyphs.compute_text_size(m_text);

  float orig_x = (m_align == TextAlign::Centered) ? (inner.x + inner.w * 0.5f - bbox.w * 0.5f - bbox.x) : (inner.x + m_text_padding - bbox.x);
  float orig_y = inner.y + (inner.h - m_font->glyphs.font_height()) * 0.5f + m_font->glyphs.ascent;
  m_text_orig = {orig_x, orig_y};
}

Extent TextEntry::get_min_dimensions()
{
  auto bord_marg = border() + margin();
  px_t font_h = m_font ? m_font->glyphs.font_height() : 24.0f;
  return {2.0f * bord_marg + 120.0f, 2.0f * bord_marg + font_h};
}

void TextEntry::upload_buffer(char* buffer_data_ptr)
{
  Frame::upload_buffer(buffer_data_ptr);

  char* base_ptr = buffer_data_ptr + Element::c_buffer_size + m_buffer_offset + Frame::c_buffer_size;
  rect_write_buffer(base_ptr, Rect(position()).shrink(margin()));

  Rect inner = Rect(position()).shrink(margin() + border());
  px_t cursor_h = std::min(inner.h, m_font ? m_font->glyphs.font_height() : inner.h);
  if(cursor_h < 0.0f)
    cursor_h = 0.0f;
  px_t cursor_x = m_text_orig.x + cursor_advance();
  px_t cursor_y = inner.y + (inner.h - cursor_h) * 0.5f;
  rect_write_buffer(base_ptr + sizeof(RectRenderData), Rect{cursor_x, cursor_y, 2.0f, cursor_h});

  if(m_font)
    m_n_glyphs = text_write_buffer(base_ptr + 2 * sizeof(RectRenderData), m_font->glyphs, m_text, m_text_orig);
  else
    m_n_glyphs = 0;
}

void TextEntry::record_render_commands(RenderCommands &rc)
{
  VkDeviceSize base_ofs = m_buffer_offset + Element::c_buffer_size + Frame::c_buffer_size;
  rect_render(rc, base_ofs, m_bg_color);
  if(is_text_focused())
    rect_render(rc, base_ofs + sizeof(RectRenderData), m_cursor_color);
  Frame::record_render_commands(rc);
  if(m_font)
    text_render(rc, base_ofs + 2 * sizeof(RectRenderData), m_n_glyphs, m_font->set_index, m_text_color);
}

bool TextEntry::on_event(const Event &ev)
{
  if(const auto* ti = ev.as<Event::TextInput>())
  {
    const Font::GlyphAtlas* atlas = m_font ? &m_font->glyphs : nullptr;
    if(m_font && Font::glyph_count(atlas, m_text) + Font::glyph_count(atlas, ti->text) <= m_max_glyphs)
    {
      m_text.insert(m_cursor_pos, ti->text);
      m_cursor_pos += ti->text.size();
      arrange();
      if(m_on_change)
        m_on_change(m_text);
    }
    return true;
  }
  else if(const auto* key = ev.as<Event::Key>())
  {
    if(!key->pressed)
      return false;

    switch(key->keycode)
    {
    case SDLK_BACKSPACE:
      if(m_cursor_pos > 0)
      {
        std::size_t prev = prev_utf8_pos(m_cursor_pos);
        m_text.erase(prev, m_cursor_pos - prev);
        m_cursor_pos = prev;
        arrange();
        if(m_on_change)
          m_on_change(m_text);
      }
      return true;
    case SDLK_DELETE:
      if(m_cursor_pos < m_text.size())
      {
        std::size_t next = next_utf8_pos(m_cursor_pos);
        m_text.erase(m_cursor_pos, next - m_cursor_pos);
        arrange();
        if(m_on_change)
          m_on_change(m_text);
      }
      return true;
    case SDLK_LEFT: m_cursor_pos = prev_utf8_pos(m_cursor_pos); return true;
    case SDLK_RIGHT: m_cursor_pos = next_utf8_pos(m_cursor_pos); return true;
    case SDLK_HOME: m_cursor_pos = 0; return true;
    case SDLK_END: m_cursor_pos = m_text.size(); return true;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
      if(m_on_submit)
        m_on_submit(m_text);
      return true;
    case SDLK_ESCAPE:
      if(m_base)
        m_base->clear_text_focus();
      return true;
    default: return false;
    }
  }
  else if(const auto* mb = ev.as<Event::MouseButton>())
  {
    if(mb->button == SDL_BUTTON_LEFT && mb->pressed)
    {
      update_cursor_from_x(mb->pos.x);
      return true;
    }
  }
  return false;
}

void TextArea::init()
{
  Frame::init();
  if(m_font == nullptr)
    m_font = base()->default_font();
}

Extent TextArea::get_min_dimensions()
{
  auto bord_marg = border() + margin();
  px_t line_h = m_font ? m_font->glyphs.line_height : 24.0f;
  return {2.0f * (bord_marg + m_padding) + 160.0f, 2.0f * (bord_marg + m_padding) + line_h * 2.0f};
}

void TextArea::arrange()
{
  m_lines.clear();
  if(!m_font || m_text.empty())
    return;

  Rect inner = Rect(position()).shrink(margin() + border());
  px_t max_w = std::max(0.0f, inner.w - 2.0f * m_padding);

  auto measure_width = [&](std::string_view sv) -> px_t {
    float adv = 0.0f;
    m_font->glyphs.iterate_unicode_points(sv, [&](char32_t cp) {
      if(auto it = m_font->glyphs.find(cp); it != m_font->glyphs.end())
        adv += it->second.adv;
    });
    return adv;
  };

  std::vector<std::string> raw_lines;
  std::size_t start = 0;
  while(start <= m_text.size())
  {
    std::size_t nl = m_text.find('\n', start);
    if(nl == std::string::npos)
    {
      raw_lines.emplace_back(m_text.substr(start));
      break;
    }
    raw_lines.emplace_back(m_text.substr(start, nl - start));
    start = nl + 1;
  }

  std::vector<std::string> wrapped_lines;
  for(const auto &para: raw_lines)
  {
    if(!m_word_wrap || max_w <= 0.0f || para.empty())
    {
      wrapped_lines.push_back(para);
      continue;
    }

    std::string current;
    std::size_t pos = 0;
    while(pos < para.size())
    {
      while(pos < para.size() && para[pos] == ' ') ++pos;
      if(pos >= para.size())
        break;

      std::size_t word_end = para.find(' ', pos);
      if(word_end == std::string::npos)
        word_end = para.size();

      std::string_view word(para.data() + pos, word_end - pos);
      std::string candidate = current.empty() ? std::string(word) : (current + " " + std::string(word));

      if(current.empty() || measure_width(candidate) <= max_w)
      {
        current = std::move(candidate);
      }
      else
      {
        wrapped_lines.push_back(std::move(current));
        current = std::string(word);
      }
      pos = word_end;
    }
    wrapped_lines.push_back(std::move(current));
  }

  px_t font_h = m_font->glyphs.font_height();
  px_t line_h = m_font->glyphs.line_height * m_line_spacing;
  px_t total_h = wrapped_lines.empty() ? 0.0f : (float(wrapped_lines.size() - 1) * line_h + font_h);

  px_t start_y = inner.y + m_padding;
  switch(m_v_align)
  {
  case VerticalAlign::Top: start_y = inner.y + m_padding; break;
  case VerticalAlign::Centered: start_y = inner.y + (inner.h - total_h) * 0.5f; break;
  case VerticalAlign::Bottom: start_y = inner.y + inner.h - m_padding - total_h; break;
  }

  m_lines.reserve(wrapped_lines.size());
  for(std::size_t i = 0; i < wrapped_lines.size(); ++i)
  {
    const auto &line = wrapped_lines[i];
    Rect bbox = m_font->glyphs.compute_text_size(line);

    px_t orig_x = inner.x + m_padding - bbox.x;
    switch(m_h_align)
    {
    case HorizontalAlign::Left: orig_x = inner.x + m_padding - bbox.x; break;
    case HorizontalAlign::Centered: orig_x = inner.x + (inner.w - bbox.w) * 0.5f - bbox.x; break;
    case HorizontalAlign::Right: orig_x = inner.x + inner.w - m_padding - bbox.w - bbox.x; break;
    }

    px_t orig_y = start_y + float(i) * line_h + m_font->glyphs.ascent;
    m_lines.push_back({line, {orig_x, orig_y}});
  }
}

void TextArea::upload_buffer(char* buffer_data_ptr)
{
  Frame::upload_buffer(buffer_data_ptr);

  char* base_ptr = buffer_data_ptr + Element::c_buffer_size + m_buffer_offset + Frame::c_buffer_size;
  rect_write_buffer(base_ptr, Rect(position()).shrink(margin()));

  if(!m_font || m_lines.empty() || m_max_glyphs == 0)
  {
    m_n_glyphs = 0;
    return;
  }

  auto* glyph_out_iter = reinterpret_cast<GlyphData*>(base_ptr + sizeof(RectRenderData));
  std::uint32_t total_glyphs = 0;

  for(const auto &line: m_lines)
  {
    float adv = 0.0f;
    m_font->glyphs.iterate_unicode_points(line.text, [&](char32_t cp) {
      if(total_glyphs >= m_max_glyphs)
        return;
      auto iter = m_font->glyphs.find(cp);
      if(iter == m_font->glyphs.end())
        return;

      const auto &g = iter->second;
      glyph_out_iter->pts[0] = {{adv + line.origin.x + g.offset.x, g.offset.y + line.origin.y}, g.start};
      glyph_out_iter->pts[1] = {{adv + line.origin.x + g.offset.x + g.w, g.offset.y + line.origin.y}, {g.end.x, g.start.y}};
      glyph_out_iter->pts[2] = {{adv + line.origin.x + g.offset.x, g.offset.y + g.h + line.origin.y}, {g.start.x, g.end.y}};
      glyph_out_iter->pts[3] = {{adv + line.origin.x + g.offset.x + g.w, g.offset.y + g.h + line.origin.y}, g.end};

      ++glyph_out_iter;
      adv += g.adv;
      ++total_glyphs;
    });
  }

  auto* index_iter = reinterpret_cast<std::uint16_t*>(glyph_out_iter);
  std::uint16_t idx = 0;
  for(std::uint32_t g = 0; g < total_glyphs; ++g)
  {
    if(g)
      *(index_iter++) = 0xFFFF;
    *(index_iter++) = idx++;
    *(index_iter++) = idx++;
    *(index_iter++) = idx++;
    *(index_iter++) = idx++;
  }

  m_n_glyphs = total_glyphs;
}

void TextArea::record_render_commands(RenderCommands &rc)
{
  VkDeviceSize base_ofs = m_buffer_offset + Element::c_buffer_size + Frame::c_buffer_size;
  rect_render(rc, base_ofs, m_bg_color);
  Frame::record_render_commands(rc);
  if(m_font)
    text_render(rc, base_ofs + sizeof(RectRenderData), m_n_glyphs, m_font->set_index, m_text_color);
}

ScrollArea::ScrollArea(Base* base, Element* content, px_t border, px_t margin, px_t content_margin) :
  Frame(base, border, margin), m_content(content), m_content_margin(content_margin)
{
  if(m_content)
    m_content->set_parent_element(this);
}

void ScrollArea::init()
{
  Frame::init();
  if(m_content)
  {
    m_content->set_parent_element(this);
    m_content->init();
  }
}

void ScrollArea::set_content(Element* content)
{
  m_content = content;
  if(m_content)
    m_content->set_parent_element(this);
  m_scroll_offset = 0.0f;
  on_layout_change();
}

px_t ScrollArea::max_scroll() const
{
  Rect inner = Rect(position()).shrink(margin() + border());
  return std::max(0.0f, m_content_height - inner.h);
}

bool ScrollArea::needs_scrollbar() const
{
  Rect inner = Rect(position()).shrink(margin() + border());
  return m_content_height > inner.h && inner.h > 0.0f;
}

void ScrollArea::set_scroll_offset(px_t offset)
{
  px_t clamped = std::clamp(offset, 0.0f, max_scroll());
  if(clamped == m_scroll_offset)
    return;
  m_scroll_offset = clamped;
  arrange();
}

Rect ScrollArea::content_rect() const
{
  Rect inner = Rect(position()).shrink(margin() + border());
  if(needs_scrollbar())
    inner.w = std::max(0.0f, inner.w - m_scrollbar_width);
  return inner;
}

Rect ScrollArea::scrollbar_rect() const
{
  Rect inner = Rect(position()).shrink(margin() + border());
  px_t w = std::min(m_scrollbar_width, inner.w);
  return {inner.x + inner.w - w, inner.y, w, inner.h};
}

Rect ScrollArea::thumb_rect() const
{
  Rect track = scrollbar_rect();
  if(m_content_height <= 0.0f || track.h <= 0.0f)
    return track;
  px_t thumb_h = std::max(16.0f, track.h * (track.h / m_content_height));
  thumb_h = std::min(thumb_h, track.h);
  px_t max_off = max_scroll();
  px_t ratio = (max_off > 0.0f) ? (m_scroll_offset / max_off) : 0.0f;
  px_t thumb_y = track.y + (track.h - thumb_h) * ratio;
  return {track.x, thumb_y, track.w, thumb_h};
}

Extent ScrollArea::get_min_dimensions()
{
  auto bord_marg = border() + margin();
  Extent content_min = m_content ? m_content->get_min_dimensions() : Extent{0.0f, 0.0f};
  content_min.w += 2.0f * m_content_margin;
  content_min.h += 2.0f * m_content_margin;
  return {2.0f * bord_marg + content_min.w + m_scrollbar_width, 2.0f * bord_marg + std::min(content_min.h, 48.0f)};
}

void ScrollArea::arrange()
{
  Rect inner = Rect(position()).shrink(margin() + border());
  if(!m_content)
  {
    m_content_height = 0.0f;
    m_scroll_offset = 0.0f;
    return;
  }

  Extent content_min = m_content->get_min_dimensions();
  m_content_height = std::max(inner.h, content_min.h + 2.0f * m_content_margin);
  m_scroll_offset = std::clamp(m_scroll_offset, 0.0f, max_scroll());

  Rect view = content_rect();
  m_content->set_position({view.x + m_content_margin, view.y + m_content_margin - m_scroll_offset, std::max(0.0f, view.w - 2.0f * m_content_margin),
                           std::max(0.0f, m_content_height - 2.0f * m_content_margin)});
  m_content->arrange();
}

void ScrollArea::upload_buffer(char* buffer_data_ptr)
{
  Frame::upload_buffer(buffer_data_ptr);

  char* base_ptr = buffer_data_ptr + Element::c_buffer_size + m_buffer_offset + Frame::c_buffer_size;
  rect_write_buffer(base_ptr, Rect(position()).shrink(margin()));
  rect_write_buffer(base_ptr + sizeof(RectRenderData), scrollbar_rect());
  rect_write_buffer(base_ptr + 2 * sizeof(RectRenderData), thumb_rect());
}

void ScrollArea::record_render_commands(RenderCommands &rc)
{
  if(!visible())
    return;

  VkDeviceSize base_ofs = m_buffer_offset + Element::c_buffer_size + Frame::c_buffer_size;
  rect_render(rc, base_ofs, m_bg_color);

  if(m_content && m_content->visible())
  {
    rc.push_scissor(content_rect());
    m_content->record_render_commands(rc);
    rc.pop_scissor();
  }

  if(needs_scrollbar())
  {
    rect_render(rc, base_ofs + sizeof(RectRenderData), m_track_color);
    rect_render(rc, base_ofs + 2 * sizeof(RectRenderData), m_thumb_color);
  }

  Frame::record_render_commands(rc);
}

Element* ScrollArea::hit_test(Point p)
{
  if(!visible() || !position().contains(p))
    return nullptr;

  if(needs_scrollbar() && scrollbar_rect().contains(p))
    return this;

  if(m_content && content_rect().contains(p))
  {
    if(Element* hit = m_content->hit_test(p))
      return hit;
  }

  return this;
}

bool ScrollArea::is_or_contains(const Element* target) const
{
  return this == target || (m_content && m_content->is_or_contains(target));
}

bool ScrollArea::on_event(const Event &ev)
{
  if(const auto* sc = ev.as<Event::Scroll>())
  {
    if(needs_scrollbar() && sc->delta.y != 0.0f)
    {
      set_scroll_offset(m_scroll_offset - sc->delta.y * m_scroll_step);
      return true;
    }
    return false;
  }
  else if(const auto* mb = ev.as<Event::MouseButton>())
  {
    if(mb->button == SDL_BUTTON_LEFT)
    {
      if(mb->pressed && needs_scrollbar() && scrollbar_rect().contains(mb->pos))
      {
        m_dragging_thumb = true;
        m_drag_start_y = mb->pos.y;
        m_drag_start_offset = m_scroll_offset;
        return true;
      }
      if(!mb->pressed && m_dragging_thumb)
      {
        m_dragging_thumb = false;
        return true;
      }
    }
  }
  else if(const auto* mm = ev.as<Event::MouseMove>())
  {
    if(m_dragging_thumb && needs_scrollbar())
    {
      Rect track = scrollbar_rect();
      Rect thumb = thumb_rect();
      px_t movable = track.h - thumb.h;
      if(movable > 0.0f)
      {
        px_t dy = mm->pos.y - m_drag_start_y;
        set_scroll_offset(m_drag_start_offset + (dy / movable) * max_scroll());
      }
      return true;
    }
  }
  return false;
}

Dropdown::Dropdown(Base* base, std::uint32_t max_glyphs, px_t border, px_t margin) :
  Frame(base, border, margin), m_label(base, max_glyphs, ""), m_popup_grid(base), m_popup_scroll(base, &m_popup_grid, border, 0)
{
  m_label.set_parent_element(this);
  m_label.set_color({1.0f, 1.0f, 1.0f, 1.0f});
  m_popup_scroll.set_parent_element(this);
  m_popup_grid.set_col_weight(0, 1.0f);
  set_highlight_color({1.0f, 1.0f, 1.0f, 0.2f});
}

void Dropdown::init()
{
  Frame::init();
  m_label.init();
  m_label.set_parent_element(this);
  m_popup_scroll.init();
  m_popup_scroll.set_parent_element(this);
}

void Dropdown::add_item(const std::string &text)
{
  std::size_t idx = m_items.size();
  m_items.push_back(text);

  m_item_buttons.emplace_back(m_base, text, px_t(1), px_t(0), m_item_bg_color);
  Button &btn = m_item_buttons.back();
  btn.set_text_color(m_label.color());
  btn.set_on_click([this, idx]() {
    select(idx);
    close_popup();
  });

  m_popup_grid.set_row_weight(std::uint32_t(idx), 0.0f);
  m_popup_grid.add_element(&btn, 0, std::uint32_t(idx));

  if(idx == 0)
  {
    m_selected_index = 0;
    m_label.set_text(text);
  }
}

void Dropdown::select(std::size_t index)
{
  if(index >= m_items.size())
    return;
  m_selected_index = index;
  m_label.set_text(m_items[index]);
  if(m_on_select)
    m_on_select(m_selected_index, m_items[m_selected_index]);
}

const std::string &Dropdown::selected_text() const
{
  static const std::string c_empty;
  return (m_selected_index < m_items.size()) ? m_items[m_selected_index] : c_empty;
}

void Dropdown::set_text_color(const Math::vec4 &c)
{
  m_label.set_color(c);
  for(auto &btn: m_item_buttons) btn.set_text_color(c);
}

void Dropdown::set_item_bg_color(const Math::vec4 &c)
{
  m_item_bg_color = c;
  for(auto &btn: m_item_buttons) btn.set_bg_color(c);
}

Extent Dropdown::get_min_dimensions()
{
  Extent max_item = m_label.get_min_dimensions();
  for(auto &btn: m_item_buttons)
  {
    Extent e = btn.get_min_dimensions();
    max_item.w = std::max(max_item.w, e.w);
    max_item.h = std::max(max_item.h, e.h);
  }
  auto bord_marg = border() + margin();
  return {max_item.w + 2.0f * bord_marg + 20.0f, max_item.h + 2.0f * bord_marg};
}

void Dropdown::arrange()
{
  auto bord_marg = border() + margin();
  px_t inner_w = std::max(0.0f, position().w - 2.0f * bord_marg - 16.0f);
  px_t inner_h = std::max(0.0f, position().h - 2.0f * bord_marg);
  m_label.set_position({position().x + bord_marg, position().y + bord_marg, inner_w, inner_h});
  m_label.arrange();

  if(is_open())
    open_popup();
}

void Dropdown::upload_buffer(char* buffer_data_ptr)
{
  Frame::upload_buffer(buffer_data_ptr);

  char* base_ptr = buffer_data_ptr + Element::c_buffer_size + m_buffer_offset + Frame::c_buffer_size;
  Rect inner = Rect(position()).shrink(margin());
  rect_write_buffer(base_ptr, inner);

  px_t ind_size = 6.0f;
  px_t ind_x = inner.x + inner.w - border() - ind_size - 6.0f;
  px_t ind_y = inner.y + (inner.h - ind_size) * 0.5f;
  rect_write_buffer(base_ptr + sizeof(RectRenderData), Rect{ind_x, ind_y, ind_size, ind_size});
}

void Dropdown::record_render_commands(RenderCommands &rc)
{
  if(!visible())
    return;
  VkDeviceSize base_ofs = m_buffer_offset + Element::c_buffer_size + Frame::c_buffer_size;
  rect_render(rc, base_ofs, m_bg_color);
  rect_render(rc, base_ofs + sizeof(RectRenderData), m_label.color());
  Frame::record_render_commands(rc);
  m_label.record_render_commands(rc);
}

bool Dropdown::is_or_contains(const Element* target) const
{
  return this == target || m_popup_scroll.is_or_contains(target);
}

bool Dropdown::is_open() const
{
  return m_base && m_base->popup_elem() == &m_popup_scroll;
}

void Dropdown::open_popup()
{
  if(!m_base || m_items.empty())
    return;

  px_t win_h = float(m_base->instance()->h());
  px_t space_below = std::max(0.0f, win_h - (position().y + position().h));
  px_t space_above = std::max(0.0f, position().y);

  px_t content_h = m_popup_grid.get_min_dimensions().h + 2.0f * (m_popup_scroll.border() + m_popup_scroll.margin());
  px_t desired_h = std::min(m_max_popup_height, content_h);

  px_t popup_h = 0.0f;
  px_t popup_y = 0.0f;
  if(space_below >= desired_h || space_below >= space_above)
  {
    popup_h = std::min(desired_h, space_below);
    popup_y = position().y + position().h;
  }
  else
  {
    popup_h = std::min(desired_h, space_above);
    popup_y = position().y - popup_h;
  }

  m_popup_scroll.set_position({position().x, popup_y, position().w, popup_h});
  m_popup_scroll.arrange();
  m_base->set_popup_elem(&m_popup_scroll, this);
}

void Dropdown::close_popup()
{
  if(m_base && m_base->popup_elem() == &m_popup_scroll)
    m_base->close_popup();
}

bool Dropdown::on_event(const Event &ev)
{
  if(const auto* mb = ev.as<Event::MouseButton>())
  {
    if(mb->button == SDL_BUTTON_LEFT)
    {
      if(mb->pressed)
      {
        m_pressed = true;
        return true;
      }
      bool was_pressed = m_pressed;
      m_pressed = false;
      if(was_pressed && position().contains(mb->pos))
      {
        if(is_open())
          close_popup();
        else
          open_popup();
      }
      return true;
    }
  }
  else if(ev.is<Event::LoseFocus>())
  {
    m_pressed = false;
  }
  return false;
}

void FoldableSection::init()
{
  Frame::init();
  m_label.init();
  m_label.set_parent_element(this);
  if(m_content)
  {
    m_content->set_parent_element(this);
    m_content->init();
  }
}

px_t FoldableSection::header_height() const
{
  Extent label_min = const_cast<Label &>(m_label).get_min_dimensions();
  return std::max(label_min.h, 20.0f) + 2.0f * (border() + margin());
}

Rect FoldableSection::header_rect() const
{
  return {position().x, position().y, position().w, std::min(position().h, header_height())};
}

Rect FoldableSection::highlight_rect() const
{
  return Rect(header_rect()).shrink(margin() + border());
}

void FoldableSection::set_folded(bool f)
{
  if(m_folded == f)
    return;
  m_folded = f;
  if(m_folded && m_content && m_base)
    m_base->on_element_hidden(m_content);
  if(m_on_toggle)
    m_on_toggle(m_folded);
  on_layout_change();
}

void FoldableSection::set_content(Element* content)
{
  if(m_content && m_base)
    m_base->on_element_hidden(m_content);
  m_content = content;
  if(m_content)
    m_content->set_parent_element(this);
  on_layout_change();
}

Extent FoldableSection::get_min_dimensions()
{
  Extent label_min = m_label.get_min_dimensions();
  auto bord_marg = border() + margin();
  px_t tri_area = 20.0f;
  px_t w = label_min.w + tri_area + 2.0f * bord_marg;
  px_t h = header_height();

  if(!m_folded && m_content)
  {
    Extent c_min = m_content->get_min_dimensions();
    w = std::max(w, c_min.w + m_content_indent);
    h += m_content_spacing + c_min.h;
  }

  return {w, h};
}

void FoldableSection::arrange()
{
  Rect hdr = header_rect();
  auto bord_marg = border() + margin();
  px_t tri_area = 20.0f;
  px_t inner_x = hdr.x + bord_marg + tri_area;
  px_t inner_w = std::max(0.0f, hdr.w - 2.0f * bord_marg - tri_area);
  px_t inner_h = std::max(0.0f, hdr.h - 2.0f * bord_marg);

  m_label.set_position({inner_x, hdr.y + bord_marg, inner_w, inner_h});
  m_label.arrange();

  if(!m_folded && m_content)
  {
    px_t cy = hdr.y + hdr.h + m_content_spacing;
    px_t cw = std::max(0.0f, position().w - m_content_indent);
    px_t ch = std::max(0.0f, position().y + position().h - cy);
    m_content->set_position({position().x + m_content_indent, cy, cw, ch});
    m_content->arrange();
  }
}

void FoldableSection::upload_buffer(char* buffer_data_ptr)
{
  Rect hdr = header_rect();
  frame_write_buffer(buffer_data_ptr + Element::c_buffer_size + m_buffer_offset, Rect(hdr).shrink(margin()), border());

  char* base_ptr = buffer_data_ptr + Element::c_buffer_size + m_buffer_offset + Frame::c_buffer_size;
  rect_write_buffer(base_ptr, Rect(hdr).shrink(margin()));

  Point* tri = reinterpret_cast<Point*>(base_ptr + sizeof(RectRenderData));
  px_t cx = hdr.x + border() + margin() + 10.0f;
  px_t cy = hdr.y + hdr.h * 0.5f;
  px_t r = 5.0f;
  if(m_folded)
  {
    tri[0] = {cx - r * 0.6f, cy - r};
    tri[1] = {cx + r * 0.8f, cy};
    tri[2] = {cx - r * 0.6f, cy + r};
  }
  else
  {
    tri[0] = {cx - r, cy - r * 0.6f};
    tri[1] = {cx + r, cy - r * 0.6f};
    tri[2] = {cx, cy + r * 0.8f};
  }
}

void FoldableSection::record_render_commands(RenderCommands &rc)
{
  if(!visible())
    return;

  VkDeviceSize base_ofs = m_buffer_offset + Element::c_buffer_size + Frame::c_buffer_size;
  rect_render(rc, base_ofs, m_header_bg_color);
  rc.fill(base_ofs + sizeof(RectRenderData), 3, m_triangle_color);
  Frame::record_render_commands(rc);
  m_label.record_render_commands(rc);

  if(!m_folded && m_content && m_content->visible())
    m_content->record_render_commands(rc);
}

Element* FoldableSection::hit_test(Point p)
{
  if(!visible() || !position().contains(p))
    return nullptr;

  if(header_rect().contains(p))
    return this;

  if(!m_folded && m_content)
    return m_content->hit_test(p);

  return nullptr;
}

bool FoldableSection::is_or_contains(const Element* target) const
{
  return this == target || (m_content && m_content->is_or_contains(target));
}

bool FoldableSection::on_event(const Event &ev)
{
  if(const auto* mb = ev.as<Event::MouseButton>())
  {
    if(mb->button == SDL_BUTTON_LEFT)
    {
      if(mb->pressed && header_rect().contains(mb->pos))
      {
        m_pressed = true;
        return true;
      }
      bool was_pressed = m_pressed;
      m_pressed = false;
      if(was_pressed && header_rect().contains(mb->pos))
        toggle_fold();
      return true;
    }
  }
  else if(ev.is<Event::LoseFocus>())
  {
    m_pressed = false;
  }
  return false;
}
