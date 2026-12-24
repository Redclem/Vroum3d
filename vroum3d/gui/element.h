#ifndef VROUM3D_GUI_ELEMENT_H_INCLUDED
#define VROUM3D_GUI_ELEMENT_H_INCLUDED

#include "../math/vec.hpp"
#include "../volk_wrapper.h"
#include "base.h"
#include "common.h"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <vector>

namespace Vroum3d::Gui
{

/** @brief Bordered rectangular frame element with configurable thickness, outer margin, and color. */
class Frame : public Element {
  px_t m_border, m_margin;
  Math::vec4 m_color = {0.0f, 0.0f, 0.0f, 1.0f};

  using RenderData = FrameRenderData;

public:
  /** @brief Return the frame border thickness in pixels. */
  auto border() const { return m_border; }

  /** @brief Return the outer margin in pixels. */
  auto margin() const { return m_margin; }

  /** @brief Set border thickness and notify layout. */
  void set_border(px_t b)
  {
    m_border = b;
    on_layout_change();
  }

  /** @brief Set outer margin and notify layout. */
  void set_margin(px_t m)
  {
    m_margin = m;
    on_layout_change();
  }

  /** @brief Return the border color. */
  const Math::vec4 &color() const { return m_color; }

  /** @brief Set the border color. */
  void set_color(const Math::vec4 &c) { m_color = c; }

  /** @brief Construct a Frame with optional @p border, @p margin, and @p color. */
  Frame(Base* base, px_t border = 0, px_t margin = 0, const Math::vec4 &color = {0.0f, 0.0f, 0.0f, 1.0f}) :
    Element(base), m_border(border), m_margin(margin), m_color(color)
  {}

  static constexpr VkDeviceSize c_buffer_size = sizeof(RenderData);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;

  virtual Extent get_min_dimensions() override { return {m_border + m_margin, m_border + m_margin}; }

  virtual void record_render_commands(RenderCommands &rc) override;

  virtual Rect highlight_rect() const override { return Rect(position()).shrink(m_margin + m_border); }
};

/** @brief Textured quad element that aspect-fits an image inside its assigned bounds. */
class Image : public Element {
  Math::vec2 m_texture_offset, m_texture_extent;

  struct RenderData
  { std::array<TexturedPoint, 4> points; };

  Base::texture_ptr_t m_texture;

public:
  /** @brief Construct an Image referencing texture at path @p pth (loaded during Base::init()). */
  Image(Base* base, const char* pth) : Element::Element(base), m_texture_offset(0.0f, 0.0f), m_texture_extent(1.0f, 1.0f), m_texture(base->require_texture(pth)) {}

  static constexpr VkDeviceSize c_buffer_size = sizeof(RenderData);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual void record_render_commands(RenderCommands &rc) override;
  virtual void arrange() override;
};

/** @brief Single-line centered UTF-8 text element with configurable padding and color. */
class Label : public Element {
private:
  std::string m_text;
  Base::font_ptr_t m_font;

  Math::vec2 m_text_orig;
  Math::vec4 m_color = {0.0f, 0.0f, 0.0f, 1.0f};
  px_t m_padding = c_default_padding;

protected:
  std::size_t m_n_glyphs = 0;
  std::size_t m_max_glyphs = 0;

public:
  static constexpr px_t c_default_padding = 4.0f;

  /** Init label with fixed text. Max glyph count is glyph count in passed test
   */
  template<typename T, std::enable_if_t<std::is_convertible_v<T, std::string>, bool> = true>
  Label(Base* base, T &&text, px_t padding = c_default_padding) :
    Element::Element(base), m_text(std::forward<T>(text)), m_font(base ? base->default_font() : nullptr), m_padding(padding),
    m_max_glyphs(Font::glyph_count(m_font ? &m_font->glyphs : nullptr, m_text))
  {}

  /** Init label with max glyph count and optional text */
  template<typename T = const char*>
  Label(Base* base, std::uint32_t max_glyphs, T &&text = "", px_t padding = c_default_padding) :
    Element::Element(base), m_text(std::forward<T>(text)), m_font(base ? base->default_font() : nullptr), m_padding(padding),
    m_n_glyphs(Font::glyph_count(m_font ? &m_font->glyphs : nullptr, m_text)), m_max_glyphs(max_glyphs)
  {}

  /** @brief Update the displayed text and notify layout. */
  template<typename Text>
  void set_text(Text &&t)
  {
    m_text = std::forward<Text>(t);
    on_layout_change();
  }

  /** @brief Return the text color. */
  const Math::vec4 &color() const { return m_color; }

  /** @brief Set the text color. */
  void set_color(const Math::vec4 &c) { m_color = c; }

  /** @brief Return the inner padding around the text in pixels. */
  px_t padding() const { return m_padding; }

  /** @brief Set inner padding around the text and notify layout. */
  void set_padding(px_t p)
  {
    m_padding = p;
    on_layout_change();
  }

  virtual VkDeviceSize buffer_size() const override { return text_byte_size(m_max_glyphs); }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual void record_render_commands(RenderCommands &rc) override;
  virtual void arrange() override;

  virtual Extent get_min_dimensions() override;

  virtual void on_layout_change() override
  {
    arrange();
    Element::on_layout_change();
  }
};

/** @brief Grid layout container supporting per-cell alignment, margins, col/row spans, and row/column weights. */
class Grid : public Element {
public:
  /** @brief Strategy for distributing column and row sizes from weights. */
  enum class WeightMode : std::uint8_t
  {
    RemainingSpace = 0, ///< Weights distribute only extra space beyond minimum sizes.
    Proportional        ///< Weights distribute the full Grid size proportionally.
  };

  /** @brief Per-cell positioning, margin, and span options for Grid::add_element(). */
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
    std::uint32_t col_span = 1;
    std::uint32_t row_span = 1;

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
  virtual bool is_or_contains(const Element* target) const override;

  /** @brief Recompute minimum column widths and row heights from child elements and weights. */
  void compute_min_dimensions();

  /** @brief Set the stretch weight for column @p col (0 keeps minimum width; default is 1). */
  void set_col_weight(std::uint32_t col, float weight)
  {
    if(m_col_weights.size() <= col)
    {
      m_col_weights.resize(col + 1, 1.0f);
      m_min_col_width.clear();
    }
    m_col_weights[col] = weight < 0.0f ? 0.0f : weight;
    on_layout_change();
  }

  /** @brief Set the stretch weight for row @p row (0 keeps minimum height; default is 1). */
  void set_row_weight(std::uint32_t row, float weight)
  {
    if(m_row_weights.size() <= row)
    {
      m_row_weights.resize(row + 1, 1.0f);
      m_min_row_height.clear();
    }
    m_row_weights[row] = weight < 0.0f ? 0.0f : weight;
    on_layout_change();
  }

  /** @brief Return the stretch weight for column @p col (defaults to 1.0f). */
  float col_weight(std::uint32_t col) const { return col < m_col_weights.size() ? m_col_weights[col] : 1.0f; }

  /** @brief Return the stretch weight for row @p row (defaults to 1.0f). */
  float row_weight(std::uint32_t row) const { return row < m_row_weights.size() ? m_row_weights[row] : 1.0f; }

  /** @brief Return how column and row weights are applied (RemainingSpace or Proportional). */
  WeightMode weight_mode() const { return m_weight_mode; }

  /** @brief Set how column and row weights are applied and notify layout. */
  void set_weight_mode(WeightMode mode)
  {
    m_weight_mode = mode;
    on_layout_change();
  }

  /** @brief Return whether minimum element sizes are enforced during layout. */
  bool respect_min_size() const { return m_respect_min_size; }

  /** @brief Enable or disable minimum element size enforcement and notify layout. */
  void set_respect_min_size(bool respect)
  {
    m_respect_min_size = respect;
    on_layout_change();
  }

  /** @brief Insert @p elem at cell (@p col, @p row) with @p opts and bind its parent to this Grid. */
  grid_elements_t::iterator add_element(Element* elem, std::uint32_t col, std::uint32_t row, const PositionOptions &opts = PositionOptions{})
  {
    m_grid_elements.push_back(GridElement(elem, col, row, opts));
    elem->set_parent_element(this);
    on_layout_change();
    return std::prev(m_grid_elements.end());
  }

  virtual void on_layout_change() override
  {
    compute_min_dimensions();
    arrange();
    Element::on_layout_change();
  }

private:
  bool min_dimensions_computed() const
  { return m_grid_elements.empty() || (!m_min_col_width.empty() && m_min_col_width.size() >= m_col_weights.size() && m_min_row_height.size() >= m_row_weights.size()); }

  grid_elements_t m_grid_elements;
  std::vector<px_t> m_min_col_width, m_min_row_height;
  std::vector<float> m_col_weights, m_row_weights;

  px_t m_min_width = 0.0f, m_min_height = 0.0f;
  WeightMode m_weight_mode = WeightMode::RemainingSpace;
  bool m_respect_min_size = true;
};

/** Non-rendering layout spacer with a configurable minimum size. */
class Spacer : public Element {
public:
  Spacer(Base* base, Extent min_size = {0.0f, 0.0f}) : Element(base), m_min_size(min_size) {}

  Spacer(Base* base, px_t min_w, px_t min_h) : Element(base), m_min_size{min_w, min_h} {}

  virtual VkDeviceSize buffer_size() const override { return 0; }

  virtual void upload_buffer(char*) override {}

  virtual void record_render_commands(RenderCommands &) override {}

  virtual Extent get_min_dimensions() override { return m_min_size; }

  const Extent &min_size() const { return m_min_size; }

  void set_min_size(Extent s)
  {
    m_min_size = s;
    on_layout_change();
  }

private:
  Extent m_min_size;
};

/** @brief Frame wrapper that insets a single child Element inside its border and margin. */
class FramedElement : public Frame {
public:
  /** @brief Construct a FramedElement wrapping @p contained_elem and forwarding @p frame_args to Frame. */
  template<typename... FArgs>
  FramedElement(Base* b, Element* contained_elem, FArgs... frame_args) : Frame::Frame(b, std::forward<FArgs>(frame_args)...), m_contained_element(contained_elem)
  {
    if(m_contained_element) m_contained_element->set_parent_element(this);
  }

  virtual void init() override;
  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &rc) override;
  virtual Element* hit_test(Point p) override;
  virtual bool is_or_contains(const Element* target) const override;

  virtual void on_layout_change() override
  {
    arrange();
    Frame::on_layout_change();
  }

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

  /** @brief Set the click callback invoked when left mouse button is released inside the button. */
  void set_on_click(std::function<void()> cb) { m_on_click = std::move(cb); }

  virtual void on_layout_change() override
  {
    arrange();
    Frame::on_layout_change();
  }

  /** @brief Update the button label text and notify layout. */
  template<typename Text>
  void set_text(Text &&t)
  {
    m_label.set_text(std::forward<Text>(t));
    on_layout_change();
  }

  /** @brief Return the button background color. */
  const Math::vec4 &bg_color() const { return m_bg_color; }

  /** @brief Set the button background color. */
  void set_bg_color(const Math::vec4 &c) { m_bg_color = c; }

  /** @brief Return the button label text color. */
  const Math::vec4 &text_color() const { return m_label.color(); }

  /** @brief Set the button label text color. */
  void set_text_color(const Math::vec4 &c) { m_label.set_color(c); }

  /** @brief Access the inner Label widget. */
  Label &label() { return m_label; }

  /** @brief Access the inner Label widget (const). */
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
              px_t margin = 0) : Frame(base, border, margin), m_label(base, max_glyphs, std::forward<T>(text)), m_value(value), m_direction(dir)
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

  /** @brief Return the current normalized fill ratio in [0, 1]. */
  float value() const { return m_value; }

  /** @brief Set the fill ratio, clamped to [0, 1]. */
  void set_value(float v);

  /** @brief Return the bar fill direction. */
  FillDirection direction() const { return m_direction; }

  /** @brief Set the bar fill direction. */
  void set_direction(FillDirection dir) { m_direction = dir; }

  /** @brief Return the unfilled background color. */
  const Math::vec4 &bg_color() const { return m_bg_color; }

  /** @brief Set the unfilled background color. */
  void set_bg_color(const Math::vec4 &c) { m_bg_color = c; }

  /** @brief Return the filled portion color. */
  const Math::vec4 &fill_color() const { return m_fill_color; }

  /** @brief Set the filled portion color. */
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

/** Framed interactive slider without text. */
class Slider : public Frame {
public:
  enum class Orientation : std::uint8_t
  {
    Horizontal = 0,
    Vertical
  };

  Slider(Base* base, float min_val = 0.0f, float max_val = 1.0f, float value = 0.0f, Orientation orientation = Orientation::Horizontal, px_t border = 2, px_t margin = 0);

  static constexpr VkDeviceSize c_buffer_size = Frame::c_buffer_size + 3 * sizeof(RectRenderData);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual Extent get_min_dimensions() override;
  virtual void record_render_commands(RenderCommands &rc) override;

  virtual bool is_interactive() const override { return true; }

  virtual bool on_event(const Event &ev) override;

  /** @brief Return the current slider value. */
  float value() const { return m_value; }

  /** @brief Set the slider value, clamped to [min_value(), max_value()]. */
  void set_value(float v);

  /** @brief Return the minimum slider value. */
  float min_value() const { return m_min; }

  /** @brief Return the maximum slider value. */
  float max_value() const { return m_max; }

  /** @brief Set the allowed [min_val, max_val] range (swaps if inverted) and re-clamp value. */
  void set_range(float min_val, float max_val);

  /** @brief Return the current value normalized to [0, 1]. */
  float normalized_value() const;

  /** @brief Return the slider orientation (Horizontal or Vertical). */
  Orientation orientation() const { return m_orientation; }

  /** @brief Set the slider orientation and notify layout. */
  void set_orientation(Orientation o)
  {
    m_orientation = o;
    on_layout_change();
  }

  /** @brief Return the draggable thumb size along the slider axis in pixels. */
  px_t thumb_size() const { return m_thumb_size; }

  /** @brief Set the draggable thumb size in pixels. */
  void set_thumb_size(px_t s) { m_thumb_size = s; }

  /** @brief Return the slider track background color. */
  const Math::vec4 &bg_color() const { return m_bg_color; }

  /** @brief Set the slider track background color. */
  void set_bg_color(const Math::vec4 &c) { m_bg_color = c; }

  /** @brief Return the active track fill color. */
  const Math::vec4 &fill_color() const { return m_fill_color; }

  /** @brief Set the active track fill color. */
  void set_fill_color(const Math::vec4 &c) { m_fill_color = c; }

  /** @brief Return the thumb color. */
  const Math::vec4 &thumb_color() const { return m_thumb_color; }

  /** @brief Set the thumb color. */
  void set_thumb_color(const Math::vec4 &c) { m_thumb_color = c; }

  /** @brief Set the callback invoked whenever the slider value changes via user input. */
  void set_on_change(std::function<void(float)> cb) { m_on_change = std::move(cb); }

private:
  /** @brief Update slider value from pointer coordinate @p p and invoke on_change if modified. */
  void update_from_point(Point p);

  float m_min = 0.0f, m_max = 1.0f, m_value = 0.0f;
  Orientation m_orientation = Orientation::Horizontal;
  px_t m_thumb_size = 10.0f;
  Math::vec4 m_bg_color = {0.2f, 0.2f, 0.2f, 1.0f};
  Math::vec4 m_fill_color = {0.25f, 0.55f, 0.85f, 1.0f};
  Math::vec4 m_thumb_color = {0.9f, 0.9f, 0.9f, 1.0f};
  std::function<void(float)> m_on_change;
  bool m_dragging = false;
};

/** Framed interactive slider with centered label text. */
class LabeledSlider : public Slider {
public:
  template<typename T, std::enable_if_t<std::is_convertible_v<T, std::string>, bool> = true>
  LabeledSlider(Base* base, T &&text, float min_val = 0.0f, float max_val = 1.0f, float value = 0.0f, Orientation orientation = Orientation::Horizontal, px_t border = 2,
                px_t margin = 0) : Slider(base, min_val, max_val, value, orientation, border, margin), m_label(base, std::forward<T>(text))
  {}

  template<typename T = const char*>
  LabeledSlider(Base* base, std::uint32_t max_glyphs, T &&text = "", float min_val = 0.0f, float max_val = 1.0f, float value = 0.0f,
                Orientation orientation = Orientation::Horizontal, px_t border = 2, px_t margin = 0) :
    Slider(base, min_val, max_val, value, orientation, border, margin), m_label(base, max_glyphs, std::forward<T>(text))
  {}

  virtual void init() override;
  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &rc) override;

  virtual void on_layout_change() override
  {
    arrange();
    Slider::on_layout_change();
  }

  template<typename Text>
  void set_text(Text &&t)
  { m_label.set_text(std::forward<Text>(t)); }

  const Math::vec4 &text_color() const { return m_label.color(); }

  void set_text_color(const Math::vec4 &c) { m_label.set_color(c); }

  Label &label() { return m_label; }

  const Label &label() const { return m_label; }

private:
  Label m_label;
};

/** Framed square toggle checkbox without text. */
class Checkbox : public Frame {
public:
  Checkbox(Base* base, bool checked = false, px_t border = 2, px_t margin = 0);

  static constexpr VkDeviceSize c_buffer_size = Frame::c_buffer_size + 2 * sizeof(RectRenderData);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &rc) override;

  virtual bool is_interactive() const override { return true; }

  virtual bool on_event(const Event &ev) override;

  /** @brief Return whether the checkbox is currently checked. */
  bool checked() const { return m_checked; }

  /** @brief Set the checked state without invoking the change callback. */
  void set_checked(bool c);

  /** @brief Flip the checked state and invoke the change callback if set. */
  void toggle();

  /** @brief Return the inner padding around the check indicator in pixels. */
  px_t check_padding() const { return m_check_padding; }

  /** @brief Set the inner padding around the check indicator in pixels. */
  void set_check_padding(px_t p) { m_check_padding = p; }

  /** @brief Return the checkbox background color. */
  const Math::vec4 &bg_color() const { return m_bg_color; }

  /** @brief Set the checkbox background color. */
  void set_bg_color(const Math::vec4 &c) { m_bg_color = c; }

  /** @brief Return the inner check indicator color. */
  const Math::vec4 &check_color() const { return m_check_color; }

  /** @brief Set the inner check indicator color. */
  void set_check_color(const Math::vec4 &c) { m_check_color = c; }

  /** @brief Set the callback invoked when the checkbox is toggled by user click or toggle(). */
  void set_on_change(std::function<void(bool)> cb) { m_on_change = std::move(cb); }

private:
  bool m_checked = false;
  bool m_pressed = false;
  px_t m_check_padding = 3.0f;
  Math::vec4 m_bg_color = {0.2f, 0.2f, 0.2f, 1.0f};
  Math::vec4 m_check_color = {0.2f, 0.8f, 0.35f, 1.0f};
  std::function<void(bool)> m_on_change;
};

/** Single-line interactive text entry widget with configurable text alignment. */
class TextEntry : public Frame {
public:
  enum class TextAlign : std::uint8_t
  {
    Left = 0,
    Centered
  };

  template<typename T = const char*>
  TextEntry(Base* base, std::uint32_t max_glyphs = 128, T &&initial_text = "", TextAlign align = TextAlign::Left, px_t border = 2, px_t margin = 0) :
    Frame(base, border, margin), m_text(std::forward<T>(initial_text)), m_font(base ? base->default_font() : nullptr), m_max_glyphs(max_glyphs),
    m_cursor_pos(m_text.size()), m_align(align)
  { set_highlight_color({1.0f, 1.0f, 1.0f, 0.12f}); }

  virtual VkDeviceSize buffer_size() const override { return Frame::c_buffer_size + 2 * sizeof(RectRenderData) + text_byte_size(m_max_glyphs); }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &rc) override;

  virtual bool is_interactive() const override { return true; }

  virtual bool wants_text_input() const override { return true; }

  virtual bool on_event(const Event &ev) override;

  virtual void on_layout_change() override
  {
    arrange();
    Frame::on_layout_change();
  }

  /** @brief Return the current text string. */
  const std::string &text() const { return m_text; }

  /** @brief Replace the text, move the cursor to the end, and notify layout. */
  template<typename Text>
  void set_text(Text &&t)
  {
    m_text = std::forward<Text>(t);
    m_cursor_pos = m_text.size();
    on_layout_change();
  }

  /** @brief Return the horizontal text alignment (Left or Centered). */
  TextAlign text_align() const { return m_align; }

  /** @brief Set the horizontal text alignment and notify layout. */
  void set_text_align(TextAlign align)
  {
    m_align = align;
    on_layout_change();
  }

  /** @brief Return horizontal padding inside the frame in pixels. */
  px_t text_padding() const { return m_text_padding; }

  /** @brief Set horizontal padding inside the frame and notify layout. */
  void set_text_padding(px_t p)
  {
    m_text_padding = p;
    on_layout_change();
  }

  /** @brief Return the background fill color. */
  const Math::vec4 &bg_color() const { return m_bg_color; }

  /** @brief Set the background fill color. */
  void set_bg_color(const Math::vec4 &c) { m_bg_color = c; }

  /** @brief Return the text color. */
  const Math::vec4 &text_color() const { return m_text_color; }

  /** @brief Set the text color. */
  void set_text_color(const Math::vec4 &c) { m_text_color = c; }

  /** @brief Return the text cursor color. */
  const Math::vec4 &cursor_color() const { return m_cursor_color; }

  /** @brief Set the text cursor color. */
  void set_cursor_color(const Math::vec4 &c) { m_cursor_color = c; }

  /** @brief Set the callback invoked whenever text is modified by user input. */
  void set_on_change(std::function<void(const std::string &)> cb) { m_on_change = std::move(cb); }

  /** @brief Set the callback invoked when Return/Enter is pressed while focused. */
  void set_on_submit(std::function<void(const std::string &)> cb) { m_on_submit = std::move(cb); }

private:
  /** @brief Return the byte offset of the previous UTF-8 codepoint before @p pos. */
  std::size_t prev_utf8_pos(std::size_t pos) const;

  /** @brief Return the byte offset of the next UTF-8 codepoint after @p pos. */
  std::size_t next_utf8_pos(std::size_t pos) const;

  /** @brief Compute horizontal pixel advance from text origin to the current cursor byte offset. */
  float cursor_advance() const;

  /** @brief Move the cursor to the closest glyph boundary for screen coordinate @p x. */
  void update_cursor_from_x(px_t x);

  std::string m_text;
  Base::font_ptr_t m_font = nullptr;
  std::uint32_t m_n_glyphs = 0;
  std::uint32_t m_max_glyphs = 0;
  std::size_t m_cursor_pos = 0;
  Math::vec2 m_text_orig{0.0f, 0.0f};
  px_t m_text_padding = 6.0f;
  TextAlign m_align = TextAlign::Left;
  Math::vec4 m_bg_color = {0.15f, 0.15f, 0.15f, 1.0f};
  Math::vec4 m_text_color = {1.0f, 1.0f, 1.0f, 1.0f};
  Math::vec4 m_cursor_color = {1.0f, 1.0f, 1.0f, 1.0f};
  std::function<void(const std::string &)> m_on_change;
  std::function<void(const std::string &)> m_on_submit;
};

/** Framed multiline dialogue / text area with plain background, word wrapping, and custom text alignment. */
class TextArea : public Frame {
public:
  enum class HorizontalAlign : std::uint8_t
  {
    Left = 0,
    Centered,
    Right
  };

  enum class VerticalAlign : std::uint8_t
  {
    Top = 0,
    Centered,
    Bottom
  };

  template<typename T = const char*>
  TextArea(Base* base, std::uint32_t max_glyphs = 512, T &&text = "", HorizontalAlign h_align = HorizontalAlign::Left, VerticalAlign v_align = VerticalAlign::Top,
           px_t border = 2, px_t margin = 0) :
    Frame(base, border, margin), m_text(std::forward<T>(text)), m_font(base ? base->default_font() : nullptr), m_max_glyphs(max_glyphs), m_h_align(h_align),
    m_v_align(v_align)
  {}

  virtual VkDeviceSize buffer_size() const override { return Frame::c_buffer_size + sizeof(RectRenderData) + text_byte_size(m_max_glyphs); }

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

  /** @brief Return the displayed multiline text string. */
  const std::string &text() const { return m_text; }

  /** @brief Set the displayed text and re-wrap/re-align lines. */
  template<typename Text>
  void set_text(Text &&t)
  {
    m_text = std::forward<Text>(t);
    on_layout_change();
  }

  /** @brief Return the horizontal text alignment (Left, Centered, or Right). */
  HorizontalAlign horizontal_align() const { return m_h_align; }

  /** @brief Set the horizontal text alignment and notify layout. */
  void set_horizontal_align(HorizontalAlign align)
  {
    m_h_align = align;
    on_layout_change();
  }

  /** @brief Return the vertical text alignment (Top, Centered, or Bottom). */
  VerticalAlign vertical_align() const { return m_v_align; }

  /** @brief Set the vertical text alignment and notify layout. */
  void set_vertical_align(VerticalAlign align)
  {
    m_v_align = align;
    on_layout_change();
  }

  /** @brief Return whether automatic word wrapping is enabled. */
  bool word_wrap() const { return m_word_wrap; }

  /** @brief Enable or disable automatic word wrapping and notify layout. */
  void set_word_wrap(bool wrap)
  {
    m_word_wrap = wrap;
    on_layout_change();
  }

  /** @brief Return inner text padding in pixels. */
  px_t padding() const { return m_padding; }

  /** @brief Set inner text padding in pixels and notify layout. */
  void set_padding(px_t p)
  {
    m_padding = p;
    on_layout_change();
  }

  /** @brief Return the line spacing multiplier applied to the font's line_height. */
  float line_spacing() const { return m_line_spacing; }

  /** @brief Set the line spacing multiplier and notify layout. */
  void set_line_spacing(float s)
  {
    m_line_spacing = s;
    on_layout_change();
  }

  /** @brief Return the background fill color. */
  const Math::vec4 &bg_color() const { return m_bg_color; }

  /** @brief Set the background fill color. */
  void set_bg_color(const Math::vec4 &c) { m_bg_color = c; }

  /** @brief Return the text color. */
  const Math::vec4 &text_color() const { return m_text_color; }

  /** @brief Set the text color. */
  void set_text_color(const Math::vec4 &c) { m_text_color = c; }

private:
  struct LineLayout
  {
    std::string text;
    Math::vec2 origin;
  };

  std::string m_text;
  Base::font_ptr_t m_font = nullptr;
  std::uint32_t m_n_glyphs = 0;
  std::uint32_t m_max_glyphs = 0;
  HorizontalAlign m_h_align = HorizontalAlign::Left;
  VerticalAlign m_v_align = VerticalAlign::Top;
  bool m_word_wrap = true;
  px_t m_padding = 8.0f;
  float m_line_spacing = 1.0f;
  Math::vec4 m_bg_color = {0.12f, 0.12f, 0.12f, 1.0f};
  Math::vec4 m_text_color = {1.0f, 1.0f, 1.0f, 1.0f};
  std::vector<LineLayout> m_lines;
};

/** Framed scrollable container clipping arbitrary child content with a scissor rect and scrollbar. */
class ScrollArea : public Frame {
public:
  ScrollArea(Base* base, Element* content = nullptr, px_t border = 2, px_t margin = 0, px_t content_margin = 0);

  static constexpr VkDeviceSize c_buffer_size = Frame::c_buffer_size + 3 * sizeof(RectRenderData);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &rc) override;
  virtual Element* hit_test(Point p) override;
  virtual bool is_or_contains(const Element* target) const override;

  virtual std::optional<Rect> child_clip_rect() const override { return content_rect(); }

  virtual bool is_interactive() const override { return true; }

  virtual bool on_event(const Event &ev) override;

  virtual void on_layout_change() override
  {
    arrange();
    Frame::on_layout_change();
  }

  /** @brief Return the scrolled child element, or nullptr. */
  Element* content() const { return m_content; }

  /** @brief Set the scrolled child element, reset scroll offset to 0, and notify layout. */
  void set_content(Element* content);

  /** @brief Return the current vertical scroll offset in pixels. */
  px_t scroll_offset() const { return m_scroll_offset; }

  /** @brief Set the vertical scroll offset (clamped to [0, max_scroll()]) and re-arrange content. */
  void set_scroll_offset(px_t offset);

  /** @brief Return the maximum vertical scroll offset in pixels. */
  px_t max_scroll() const;

  /** @brief Return true if content height exceeds the visible viewport height. */
  bool needs_scrollbar() const;

  /** @brief Return the pixel delta scrolled per mouse wheel notch. */
  px_t scroll_step() const { return m_scroll_step; }

  /** @brief Set the pixel delta scrolled per mouse wheel notch. */
  void set_scroll_step(px_t step) { m_scroll_step = step; }

  /** @brief Return the scrollbar width in pixels. */
  px_t scrollbar_width() const { return m_scrollbar_width; }

  /** @brief Set the scrollbar width in pixels and notify layout. */
  void set_scrollbar_width(px_t w)
  {
    m_scrollbar_width = w;
    on_layout_change();
  }

  /** @brief Return the inner margin around the scrolled content in pixels. */
  px_t content_margin() const { return m_content_margin; }

  /** @brief Set the inner margin around the scrolled content and notify layout. */
  void set_content_margin(px_t m)
  {
    m_content_margin = m;
    on_layout_change();
  }

  /** @brief Return the background fill color. */
  const Math::vec4 &bg_color() const { return m_bg_color; }

  /** @brief Set the background fill color. */
  void set_bg_color(const Math::vec4 &c) { m_bg_color = c; }

  /** @brief Return the scrollbar track color. */
  const Math::vec4 &track_color() const { return m_track_color; }

  /** @brief Set the scrollbar track color. */
  void set_track_color(const Math::vec4 &c) { m_track_color = c; }

  /** @brief Return the draggable scrollbar thumb color. */
  const Math::vec4 &thumb_color() const { return m_thumb_color; }

  /** @brief Set the draggable scrollbar thumb color. */
  void set_thumb_color(const Math::vec4 &c) { m_thumb_color = c; }

private:
  /** @brief Return the visible viewport rectangle for content (excluding scrollbar if active). */
  Rect content_rect() const;

  /** @brief Return the scrollbar track rectangle. */
  Rect scrollbar_rect() const;

  /** @brief Return the draggable scrollbar thumb rectangle. */
  Rect thumb_rect() const;

  Element* m_content = nullptr;
  px_t m_scroll_offset = 0.0f;
  px_t m_scroll_step = 24.0f;
  px_t m_scrollbar_width = 8.0f;
  px_t m_content_margin = 0.0f;
  px_t m_content_height = 0.0f;
  bool m_dragging_thumb = false;
  px_t m_drag_start_y = 0.0f;
  px_t m_drag_start_offset = 0.0f;
  Math::vec4 m_bg_color = {0.14f, 0.14f, 0.14f, 1.0f};
  Math::vec4 m_track_color = {0.08f, 0.08f, 0.08f, 1.0f};
  Math::vec4 m_thumb_color = {0.55f, 0.55f, 0.55f, 1.0f};
};

/** Framed dropdown selector with scrollable popup list and surrounding-space awareness. */
class Dropdown : public Frame {
public:
  Dropdown(Base* base, std::uint32_t max_glyphs = 64, px_t border = 2, px_t margin = 0);

  static constexpr VkDeviceSize c_buffer_size = Frame::c_buffer_size + 2 * sizeof(RectRenderData);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &rc) override;
  virtual bool is_or_contains(const Element* target) const override;

  virtual bool is_interactive() const override { return true; }

  virtual bool on_event(const Event &ev) override;

  virtual void on_layout_change() override
  {
    arrange();
    Frame::on_layout_change();
  }

  /** @brief Append a selectable option @p text to the dropdown list (must be called before Base::init()). */
  void add_item(const std::string &text);

  /** @brief Programmatically select item at @p index and invoke on_select if set. */
  void select(std::size_t index);

  /** @brief Return the number of items in the dropdown. */
  std::size_t item_count() const { return m_items.size(); }

  /** @brief Return the index of the currently selected item. */
  std::size_t selected_index() const { return m_selected_index; }

  /** @brief Return the text of the currently selected item (empty string if none). */
  const std::string &selected_text() const;

  /** @brief Return the maximum popup list height in pixels before scrolling activates. */
  px_t max_popup_height() const { return m_max_popup_height; }

  /** @brief Set the maximum popup list height in pixels. */
  void set_max_popup_height(px_t h) { m_max_popup_height = h; }

  /** @brief Return the header background color. */
  const Math::vec4 &bg_color() const { return m_bg_color; }

  /** @brief Set the header background color. */
  void set_bg_color(const Math::vec4 &c) { m_bg_color = c; }

  /** @brief Return the header and item text color. */
  const Math::vec4 &text_color() const { return m_label.color(); }

  /** @brief Set the text color for both the header and all popup items. */
  void set_text_color(const Math::vec4 &c);

  /** @brief Return the popup item background color. */
  const Math::vec4 &item_bg_color() const { return m_item_bg_color; }

  /** @brief Set the background color for all popup items. */
  void set_item_bg_color(const Math::vec4 &c);

  /** @brief Set the callback invoked when an item is selected: cb(index, text). */
  void set_on_select(std::function<void(std::size_t, const std::string &)> cb) { m_on_select = std::move(cb); }

  /** @brief Open the popup list, choosing downward or upward placement from available window space. */
  void open_popup();

  /** @brief Close the popup list if currently open. */
  void close_popup();

  /** @brief Return true if this dropdown's popup list is currently active on Base. */
  bool is_open() const;

private:
  Label m_label;
  Grid m_popup_grid;
  ScrollArea m_popup_scroll;
  std::vector<std::string> m_items;
  std::deque<Button> m_item_buttons;
  std::size_t m_selected_index = 0;
  px_t m_max_popup_height = 160.0f;
  bool m_pressed = false;
  Math::vec4 m_bg_color = {0.22f, 0.22f, 0.22f, 1.0f};
  Math::vec4 m_item_bg_color = {0.18f, 0.18f, 0.18f, 1.0f};
  std::function<void(std::size_t, const std::string &)> m_on_select;
};

/** Framed foldable section with a triangle indicator, title label, and collapsible child element. */
class FoldableSection : public Frame {
public:
  template<typename T, std::enable_if_t<std::is_convertible_v<T, std::string>, bool> = true>
  FoldableSection(Base* base, T &&title, Element* content = nullptr, bool folded = false, px_t border = 2, px_t margin = 0) :
    Frame(base, border, margin), m_label(base, std::forward<T>(title)), m_content(content), m_folded(folded)
  {
    m_label.set_parent_element(this);
    m_label.set_color({1.0f, 1.0f, 1.0f, 1.0f});
    if(m_content)
      m_content->set_parent_element(this);
    set_highlight_color({1.0f, 1.0f, 1.0f, 0.15f});
  }

  template<typename T = const char*>
  FoldableSection(Base* base, std::uint32_t max_glyphs, T &&title = "", Element* content = nullptr, bool folded = false, px_t border = 2, px_t margin = 0) :
    Frame(base, border, margin), m_label(base, max_glyphs, std::forward<T>(title)), m_content(content), m_folded(folded)
  {
    m_label.set_parent_element(this);
    m_label.set_color({1.0f, 1.0f, 1.0f, 1.0f});
    if(m_content)
      m_content->set_parent_element(this);
    set_highlight_color({1.0f, 1.0f, 1.0f, 0.15f});
  }

  static constexpr VkDeviceSize c_buffer_size = Frame::c_buffer_size + sizeof(RectRenderData) + 3 * sizeof(Point);

  virtual VkDeviceSize buffer_size() const override { return c_buffer_size; }

  virtual void init() override;
  virtual void upload_buffer(char* buffer_data_ptr) override;
  virtual Extent get_min_dimensions() override;
  virtual void arrange() override;
  virtual void record_render_commands(RenderCommands &rc) override;
  virtual Element* hit_test(Point p) override;
  virtual bool is_or_contains(const Element* target) const override;
  virtual Rect highlight_rect() const override;

  virtual bool is_interactive() const override { return true; }

  virtual bool on_event(const Event &ev) override;

  virtual void on_layout_change() override
  {
    arrange();
    Frame::on_layout_change();
  }

  /** @brief Return true if the section is currently folded (content hidden). */
  bool folded() const { return m_folded; }

  /** @brief Set the folded state, clearing child focus if folding and notifying layout. */
  void set_folded(bool f);

  /** @brief Fold the section (hide content). */
  void fold() { set_folded(true); }

  /** @brief Unfold the section (show content). */
  void unfold() { set_folded(false); }

  /** @brief Toggle between folded and unfolded states. */
  void toggle_fold() { set_folded(!m_folded); }

  /** @brief Return the collapsible child element, or nullptr. */
  Element* content() const { return m_content; }

  /** @brief Set the collapsible child element and notify layout. */
  void set_content(Element* content);

  /** @brief Update the section header title text and notify layout. */
  template<typename Text>
  void set_title(Text &&t)
  { m_label.set_text(std::forward<Text>(t)); }

  /** @brief Return horizontal indentation of the child content in pixels. */
  px_t content_indent() const { return m_content_indent; }

  /** @brief Set horizontal indentation of the child content and notify layout. */
  void set_content_indent(px_t indent)
  {
    m_content_indent = indent;
    on_layout_change();
  }

  /** @brief Return vertical spacing between header and child content in pixels. */
  px_t content_spacing() const { return m_content_spacing; }

  /** @brief Set vertical spacing between header and child content and notify layout. */
  void set_content_spacing(px_t s)
  {
    m_content_spacing = s;
    on_layout_change();
  }

  /** @brief Return the header background color. */
  const Math::vec4 &header_bg_color() const { return m_header_bg_color; }

  /** @brief Set the header background color. */
  void set_header_bg_color(const Math::vec4 &c) { m_header_bg_color = c; }

  /** @brief Return the header title text color. */
  const Math::vec4 &text_color() const { return m_label.color(); }

  /** @brief Set the header title text color. */
  void set_text_color(const Math::vec4 &c) { m_label.set_color(c); }

  /** @brief Return the fold/unfold triangle indicator color. */
  const Math::vec4 &triangle_color() const { return m_triangle_color; }

  /** @brief Set the fold/unfold triangle indicator color. */
  void set_triangle_color(const Math::vec4 &c) { m_triangle_color = c; }

  /** @brief Set the callback invoked when the folded state changes: cb(folded). */
  void set_on_toggle(std::function<void(bool)> cb) { m_on_toggle = std::move(cb); }

private:
  /** @brief Return the bounding rectangle of the clickable header bar. */
  Rect header_rect() const;

  /** @brief Compute the header bar height from the title label and frame border/margin. */
  px_t header_height() const;

  Label m_label;
  Element* m_content = nullptr;
  bool m_folded = false;
  bool m_pressed = false;
  px_t m_content_indent = 12.0f;
  px_t m_content_spacing = 4.0f;
  Math::vec4 m_header_bg_color = {0.22f, 0.22f, 0.22f, 1.0f};
  Math::vec4 m_triangle_color = {1.0f, 1.0f, 1.0f, 1.0f};
  std::function<void(bool)> m_on_toggle;
};

} // namespace Vroum3d::Gui

#endif
