#include "element.h"

#include "../core/vkutil.h"
#include "base.h"
#include "common.h"

#include <cassert>
#include <numeric>
#include <vulkan/vulkan_core.h>

using namespace Vroum3d::Gui;

void Element::init()
{
  base()->register_element(this);
}

void Element::arrange() {}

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
  frame_render(rc, m_buffer_offset + Element::c_buffer_size);
}

void Image::init()
{
  Element::init();
}

void Image::upload_buffer(char* buffer_data_ptr)
{
  RenderData &rd = *reinterpret_cast<RenderData*>(buffer_data_ptr + Element::c_buffer_size + m_buffer_offset);

  auto points = position().rect_points();

  rd.points = {{{points[0], m_texture_offset},
                {points[1], m_texture_offset + Math::vec2{m_texture_extent.x, 0}},
                {points[3], m_texture_offset + Math::vec2{0, m_texture_extent.y}},
                {points[2], m_texture_offset + m_texture_extent}}};
}

void Image::record_render_commands(RenderCommands &rc)
{
  rc.texture(m_buffer_offset + Element::c_buffer_size, 4, m_texture->set_index);
}

void Image::arrange()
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
  Rect bbox = m_font->glyphs.compute_text_size(m_text);

  m_text_orig = {position().x + position().w / 2 - bbox.w / 2, position().y + position().h / 2 - bbox.h / 2};

  m_text_orig -= Math::vec2{bbox.x, bbox.y};
}

void Label::record_render_commands(RenderCommands &rc)
{
  text_render(rc, m_buffer_offset, m_n_glyphs, m_font->set_index);
}

Extent Label::get_min_dimensions()
{
  return m_font->glyphs.compute_text_size(m_text).extent();
}

void Grid::init()
{
  Element::init();
  for(auto &elem: m_grid_elements) elem.elem->init();
}

Extent Grid::get_min_dimensions()
{
  if(!min_dimensions_computed())
    compute_min_dimensions();

  m_min_width = std::accumulate(m_min_col_width.begin(), m_min_col_width.end(), 0.0f);
  m_min_height = std::accumulate(m_min_row_height.begin(), m_min_row_height.end(), 0.0f);

  return {m_min_width, m_min_height};
}

void Grid::arrange()
{
  if(!min_dimensions_computed())
    compute_min_dimensions();

  px_t exceed_w_per_col = (position().w - m_min_width) / float(m_min_col_width.size());
  px_t exceed_h_per_row = (position().h - m_min_height) / float(m_min_row_height.size());

  std::vector<px_t> col_x(m_min_col_width.size()), row_y(m_min_row_height.size());

  std::exclusive_scan(m_min_col_width.begin(), m_min_col_width.end(), col_x.begin(), position().x,
                      [exceed_w_per_col](auto a, auto b) { return a + b + exceed_w_per_col; });

  std::exclusive_scan(m_min_row_height.begin(), m_min_row_height.end(), row_y.begin(), position().y,
                      [exceed_h_per_row](auto a, auto b) { return a + b + exceed_h_per_row; });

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

    float x, y, w, h;
    position_with_positionning(po.horizontal_position, col_x[elem.col] + elem.pos_options.margin,
                               m_min_col_width[elem.col] + exceed_w_per_col - 2 * elem.pos_options.margin, elem.get_min_size().w, x, w);
    position_with_positionning(po.vertical_position, row_y[elem.row] + elem.pos_options.margin,
                               m_min_row_height[elem.row] + exceed_h_per_row - 2 * elem.pos_options.margin, elem.get_min_size().h, y, h);

    elem.elem->set_position({x, y, w, h});

    elem.elem->arrange();
  }
}

void Grid::record_render_commands(RenderCommands &rc)
{
  for(auto &elem: m_grid_elements) elem.elem->record_render_commands(rc);
}

void Grid::compute_min_dimensions()
{
  m_min_col_width.clear();
  m_min_row_height.clear();

  for(auto &elem: m_grid_elements)
  {
    auto [w, h] = elem.compute_min_size();

    w += 2 * elem.pos_options.margin;
    h += 2 * elem.pos_options.margin;

    if(m_min_col_width.size() <= elem.col)
      m_min_col_width.resize(elem.col + 1);
    if(m_min_row_height.size() <= elem.row)
      m_min_row_height.resize(elem.row + 1);

    m_min_col_width[elem.col] = std::min(m_min_col_width[elem.col], w);
    m_min_row_height[elem.row] = std::min(m_min_row_height[elem.row], h);
  }
}

void FramedElement::init()
{
  Frame::init();
  m_contained_element->init();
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
  Frame::record_render_commands(rc);
  m_contained_element->record_render_commands(rc);
}

void FramedElement::arrange()
{
  auto bord_marg = border() + margin();
  m_contained_element->set_position({position().x + bord_marg, position().y + bord_marg, position().w - 2.0f * bord_marg, position().h - 2.0f * bord_marg});
  m_contained_element->arrange();
}
