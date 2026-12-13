#ifndef VROUM3D_GUI_ELEMENT_H_INCLUDED
#define VROUM3D_GUI_ELEMENT_H_INCLUDED

#include "../math/vec.hpp"
#include "base.h"
#include "common.h"

#include <array>
#include <cstdint>
#include <functional>
#include <list>
#include <vector>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_core.h>

namespace Vroum3d::Gui
{

class Frame : public Element {
  px_t m_border, m_margin;
  Math::vec4 m_color = {0.0f, 0.0f, 0.0f, 1.0f};

  using RenderData = FrameRenderData;

public:
  auto border() const { return m_border; }

  auto margin() const { return m_margin; }

  const Math::vec4 &color() const { return m_color; }

  void set_border(px_t b) { m_border = b; }

  void set_margin(px_t m) { m_margin = m; }

  void set_color(const Math::vec4 &c) { m_color = c; }

  Frame(Base* base, px_t border = 0, px_t margin = 0, const Math::vec4 &color = {0.0f, 0.0f, 0.0f, 1.0f}) :
    Element(base), m_border(border), m_margin(margin), m_color(color)
  {}

  static constexpr VkDeviceSize c_buffer_size = sizeof(RenderData);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;

  virtual Extent get_min_dimensions() override { return {m_border + m_margin, m_border + m_margin}; }

  virtual void record_render_commands(RenderCommands &rc) override;
};

class Image : public Element {
  Math::vec2 m_texture_offset, m_texture_extent;

  struct RenderData
  {
    std::array<TexturedPoint, 4> points;
  };

  Base::texture_ptr_t m_texture;

public:
  Image(Base* base, const char* pth) : Element::Element(base), m_texture_offset(0.0f, 0.0f), m_texture_extent(1.0f, 1.0f), m_texture(base->require_texture(pth)) {}

  static constexpr VkDeviceSize c_buffer_size = sizeof(RenderData);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual void record_render_commands(RenderCommands &rc) override;
  virtual void arrange() override;
};

class Label : public Element {
private:
  std::string m_text;
  Base::font_ptr_t m_font;

  Math::vec2 m_text_orig;
  Math::vec4 m_color = {0.0f, 0.0f, 0.0f, 1.0f};

protected:
  std::size_t m_n_glyphs = 0;
  std::size_t m_max_glyphs = 0;

public:
  /** Init label with fixed text. Max glyph count is glyph count in passed test
   */
  template<typename T, std::enable_if_t<std::is_convertible_v<T, std::string>, bool> = true>
  Label(Base* base, T &&text) : Element::Element(base), m_text(std::forward<T>(text)), m_font(base->default_font()), m_max_glyphs(m_font->glyphs.glyph_count(text))
  {}

  /** Init label with max glyph count and optional text */
  template<typename T = const char*>
  Label(Base* base, std::uint32_t max_glyphs, T &&text = "") :
    Element::Element(base), m_text(std::forward<T>(text)), m_font(base->default_font()), m_n_glyphs(m_font->glyphs.glyph_count(m_text)), m_max_glyphs(max_glyphs)
  {}

  template<typename Text>
  void set_text(Text &&t)
  {
    m_text = std::forward<Text>(t);
    on_layout_change();
  }

  const Math::vec4 &color() const { return m_color; }

  void set_color(const Math::vec4 &c) { m_color = c; }

  virtual VkDeviceSize buffer_size() const override { return text_byte_size(m_max_glyphs); }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual void record_render_commands(RenderCommands &rc) override;
  virtual void arrange() override;

  virtual Extent get_min_dimensions() override;
};

class Grid : public Element {
public:
  struct PositionOptions
  {
    enum class Positionning : std::uint32_t
    {
      Centered = 0,
      Low,
      High,
      Fill
    };
    Positionning horizontal_position : 2 = Positionning::Fill;
    Positionning vertical_position : 2 = Positionning::Fill;

    px_t margin = 0;

    PositionOptions() {}
  };

  struct GridElement
  {
  private:
    Element* elem;
    std::uint32_t col, row;
    PositionOptions pos_options;

    Extent min_size;

    GridElement(Element* _elem, std::uint32_t _col, std::uint32_t _row, const PositionOptions &po) : elem(_elem), col(_col), row(_row), pos_options(po) {}

    const Extent &compute_min_size()
    {
      min_size = elem->get_min_dimensions();
      return min_size;
    }

  public:
    friend class Grid;

    const Extent &get_min_size() { return min_size; }
  };

  using grid_element_t = GridElement;
  using grid_elements_t = std::list<grid_element_t>;

  Grid(Base* b) : Element::Element(b) {}

  virtual void init() override;

  virtual VkDeviceSize buffer_size() const override { return 0; }

  virtual void upload_buffer(char*) override {}

  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &) override;
  virtual Element* hit_test(Point p) override;

  void compute_min_dimensions();

  grid_elements_t::iterator add_element(Element* elem, std::uint32_t col, std::uint32_t row, const PositionOptions &opts = PositionOptions{})
  {
    m_grid_elements.push_back(GridElement(elem, col, row, opts));
    elem->set_parent_element(this);
    return std::prev(m_grid_elements.end());
  }

  virtual void on_layout_change() override
  {
    compute_min_dimensions();
    arrange();
    Element::on_layout_change();
  }

private:
  bool min_dimensions_computed() const { return m_grid_elements.empty() || !m_min_col_width.empty(); }

  grid_elements_t m_grid_elements;
  std::vector<px_t> m_min_col_width, m_min_row_height;

  px_t m_min_width, m_min_height;
};

class FramedElement : public Frame {
public:
  template<typename... FArgs>
  FramedElement(Base* b, Element* contained_elem, FArgs... frame_args) : Frame::Frame(b, std::forward<FArgs>(frame_args)...), m_contained_element(contained_elem)
  {}

  virtual void init() override;
  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &rc) override;
  virtual Element* hit_test(Point p) override;

private:
  Element* m_contained_element;
};

/** Framed button element with a background color and centered label text. */
class Button : public Frame {
public:
  template<typename T, std::enable_if_t<std::is_convertible_v<T, std::string>, bool> = true>
  Button(Base* base, T &&text, px_t border = 2, px_t margin = 0, const Math::vec4 &bg_color = {0.8f, 0.8f, 0.8f, 1.0f}) :
    Frame(base, border, margin), m_label(base, std::forward<T>(text)), m_bg_color(bg_color)
  { set_highlight_color({1.0f, 1.0f, 1.0f, 0.2f}); }

  template<typename T = const char*>
  Button(Base* base, std::uint32_t max_glyphs, T &&text = "", px_t border = 2, px_t margin = 0, const Math::vec4 &bg_color = {0.8f, 0.8f, 0.8f, 1.0f}) :
    Frame(base, border, margin), m_label(base, max_glyphs, std::forward<T>(text)), m_bg_color(bg_color)
  { set_highlight_color({1.0f, 1.0f, 1.0f, 0.2f}); }

  static constexpr VkDeviceSize c_buffer_size = Frame::c_buffer_size + sizeof(RectRenderData);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &rc) override;

  virtual bool is_interactive() const override { return true; }

  virtual bool on_event(const Event &ev) override;

  void set_on_click(std::function<void()> cb) { m_on_click = std::move(cb); }

  virtual void on_layout_change() override
  {
    arrange();
    Frame::on_layout_change();
  }

  template<typename Text>
  void set_text(Text &&t)
  { m_label.set_text(std::forward<Text>(t)); }

  const Math::vec4 &bg_color() const { return m_bg_color; }

  void set_bg_color(const Math::vec4 &c) { m_bg_color = c; }

  const Math::vec4 &text_color() const { return m_label.color(); }

  void set_text_color(const Math::vec4 &c) { m_label.set_color(c); }

  Label &label() { return m_label; }

  const Label &label() const { return m_label; }

private:
  Label m_label;
  Math::vec4 m_bg_color;
  std::function<void()> m_on_click;
  bool m_pressed = false;
};

/** Framed progress/status bar (e.g. health or stamina) with variable fill, direction, and centered label. */
class ProgressBar : public Frame {
public:
  enum class FillDirection : std::uint8_t
  {
    LeftToRight = 0,
    RightToLeft,
    BottomToTop,
    TopToBottom
  };

  template<typename T, std::enable_if_t<std::is_convertible_v<T, std::string>, bool> = true>
  ProgressBar(Base* base, T &&text, float value = 1.0f, FillDirection dir = FillDirection::LeftToRight, px_t border = 2, px_t margin = 0) :
    Frame(base, border, margin), m_label(base, std::forward<T>(text)), m_value(value), m_direction(dir)
  {}

  template<typename T = const char*>
  ProgressBar(Base* base, std::uint32_t max_glyphs = 64, T &&text = "", float value = 1.0f, FillDirection dir = FillDirection::LeftToRight, px_t border = 2,
              px_t margin = 0) :
    Frame(base, border, margin), m_label(base, max_glyphs, std::forward<T>(text)), m_value(value), m_direction(dir)
  {}

  static constexpr VkDeviceSize c_buffer_size = Frame::c_buffer_size + 2 * sizeof(RectRenderData);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &rc) override;

  virtual void on_layout_change() override
  {
    arrange();
    Frame::on_layout_change();
  }

  float value() const { return m_value; }

  void set_value(float v);

  FillDirection direction() const { return m_direction; }

  void set_direction(FillDirection dir) { m_direction = dir; }

  const Math::vec4 &bg_color() const { return m_bg_color; }

  void set_bg_color(const Math::vec4 &c) { m_bg_color = c; }

  const Math::vec4 &fill_color() const { return m_fill_color; }

  void set_fill_color(const Math::vec4 &c) { m_fill_color = c; }

  const Math::vec4 &text_color() const { return m_label.color(); }

  void set_text_color(const Math::vec4 &c) { m_label.set_color(c); }

  template<typename Text>
  void set_text(Text &&t)
  { m_label.set_text(std::forward<Text>(t)); }

  Label &label() { return m_label; }

  const Label &label() const { return m_label; }

private:
  Label m_label;
  float m_value = 1.0f;
  FillDirection m_direction = FillDirection::LeftToRight;
  Math::vec4 m_bg_color = {0.2f, 0.2f, 0.2f, 1.0f};
  Math::vec4 m_fill_color = {0.2f, 0.75f, 0.2f, 1.0f};
};

} // namespace Vroum3d::Gui

#endif
