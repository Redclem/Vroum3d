#ifndef VROUM3D_GUI_COMMON_H_INCLUDED
#define VROUM3D_GUI_COMMON_H_INCLUDED

#include "../volk_wrapper.h"
#include "../math/vec.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

namespace Vroum3d::Gui
{

using px_t = float;

/** @brief 2D extent (width and height) in GUI pixel coordinates. */
struct Extent
{
  px_t w = 0, h = 0;

  /** @brief Add another extent component-wise. */
  Extent &operator+=(const Extent &rhs)
  {
    w += rhs.w;
    h += rhs.h;
    return *this;
  }

  /** @brief Subtract another extent component-wise. */
  Extent &operator-=(const Extent &rhs)
  {
    w -= rhs.w;
    h -= rhs.h;
    return *this;
  }
};

/** @brief 2D point (x, y) in GUI pixel coordinates. */
struct Point
{
  px_t x = 0, y = 0;

  /** @brief Translate this point by @p rhs. */
  Point &operator+=(const Point &rhs)
  {
    x += rhs.x;
    y += rhs.y;
    return *this;
  }

  /** @brief Translate this point by -@p rhs. */
  Point &operator-=(const Point &rhs)
  {
    x -= rhs.x;
    y -= rhs.y;
    return *this;
  }
};

/** @brief Vertex payload pairing a 2D pixel position with texture UV coordinates. */
struct TexturedPoint
{
  Point pos;
  Vroum3d::Math::vec2 uv;
};

inline Point operator+(Point lhs, const Point &rhs)
{ return lhs += rhs; }

inline Point operator-(Point lhs, const Point &rhs)
{ return lhs -= rhs; }

inline Extent operator+(Extent lhs, const Extent &rhs)
{ return lhs += rhs; }

inline Extent operator-(Extent lhs, const Extent &rhs)
{ return lhs -= rhs; }

using rect_points_t = std::array<Point, 4>;

/** @brief Axis-aligned rectangle defined by origin (x, y) and extent (w, h). */
struct Rect : Point,
              Extent
{

  constexpr Rect(px_t _x, px_t _y, px_t _w, px_t _h) : Point(_x, _y), Extent(_w, _h) {}

  constexpr Rect(std::uint32_t _x, std::uint32_t _y, std::uint32_t _w, std::uint32_t _h) : Point(_x, _y), Extent(_w, _h) {}

  constexpr Rect(Point p, Extent e) : Point(p), Extent(e) {}

  constexpr Rect() {}

  /** @brief Inset all four sides of the rectangle by @p amount, clamping dimensions to zero. */
  Rect &shrink(px_t amount)
  {
    if(amount * 2 <= w)
      x += amount, w -= 2 * amount;
    else
    {
      x += w / 2;
      w = 0;
    }

    if(amount * 2 <= h)
      y += amount, h -= 2 * amount;
    else
    {
      y += h / 2;
      h = 0;
    }
    return *this;
  }

  /** @brief Access the top-left origin as a mutable Point. */
  Point &origin() { return static_cast<Point &>(*this); }

  /** @brief Access the top-left origin as a const Point. */
  const Point &origin() const { return static_cast<const Point &>(*this); }

  /** @brief Access the size as a mutable Extent. */
  Extent &extent() { return static_cast<Extent &>(*this); }

  /** @brief Access the size as a const Extent. */
  const Extent &extent() const { return static_cast<const Extent &>(*this); }

  // Export triangle points in order : {up right, up left, down left, down right}
  rect_points_t rect_points() const { return {{{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}}; }

  /** @brief Test whether point @p p lies inside or on the boundary of this rectangle. */
  constexpr bool contains(Point p) const { return p.x >= x && p.x <= x + w && p.y >= y && p.y <= y + h; }
};

/** @brief Tagged GUI input/focus event dispatched to interactive elements. */
struct Event
{
  struct AcquireFocus
  {};

  struct LoseFocus
  {};

  struct MouseMove
  {
    Point pos;
    Point delta;
  };

  struct MouseButton
  {
    Point pos;
    std::uint8_t button = 0;
    bool pressed = false;
    std::uint8_t clicks = 0;
  };

  struct Scroll
  {
    Point pos;
    Vroum3d::Math::vec2 delta;
  };

  struct Key
  {
    std::uint32_t keycode = 0;
    std::uint16_t mod = 0;
    bool pressed = false;
  };

  struct AcquireTextFocus
  {};

  struct LoseTextFocus
  {};

  struct TextInput
  { std::string_view text; };

  using data_t = std::variant<AcquireFocus, LoseFocus, MouseMove, MouseButton, Scroll, Key, AcquireTextFocus, LoseTextFocus, TextInput>;
  data_t data;

  /** @brief Check whether this event holds payload type @p T. */
  template<typename T>
  bool is() const
  { return std::holds_alternative<T>(data); }

  /** @brief Return a pointer to payload @p T if active, or nullptr otherwise. */
  template<typename T>
  const T* as() const
  { return std::get_if<T>(&data); }
};

/** @brief Per-layer draw command lists and scissor stack collected during GUI command recording. */
struct RenderCommands
{
  struct Fill
  {
    VkDeviceSize buffer_ofs, n_vertex;
    Vroum3d::Math::vec4 color = {0.0f, 0.0f, 0.0f, 1.0f};
    std::optional<Rect> scissor = std::nullopt;
  };

  struct Textured
  {
    VkDeviceSize buffer_ofs, n_vertex;
    std::uint32_t texture_id;
    std::optional<Rect> scissor = std::nullopt;
  };

  struct Text
  {
    VkDeviceSize vertex_buffer_ofs, index_buffer_ofs, n_index;
    std::uint32_t texture_id;
    Vroum3d::Math::vec4 color = {0.0f, 0.0f, 0.0f, 1.0f};
    std::optional<Rect> scissor = std::nullopt;
  };

  std::vector<Fill> fills;
  std::vector<Textured> textures;
  std::vector<Text> texts;
  std::vector<Rect> scissor_stack;

  /** @brief Compute the intersection of two rectangles (clamped to non-negative extent). */
  static Rect intersect_rects(const Rect &a, const Rect &b)
  {
    px_t x0 = std::max(a.x, b.x);
    px_t y0 = std::max(a.y, b.y);
    px_t x1 = std::min(a.x + a.w, b.x + b.w);
    px_t y1 = std::min(a.y + a.h, b.y + b.h);
    return {x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
  }

  /** @brief Push a scissor rectangle onto the stack, intersecting with the current top if present. */
  void push_scissor(const Rect &r)
  {
    if(scissor_stack.empty())
      scissor_stack.push_back(r);
    else
      scissor_stack.push_back(intersect_rects(scissor_stack.back(), r));
  }

  /** @brief Pop the top scissor rectangle from the stack. */
  void pop_scissor()
  {
    if(!scissor_stack.empty())
      scissor_stack.pop_back();
  }

  /** @brief Return the active scissor rectangle, or std::nullopt if the stack is empty. */
  std::optional<Rect> current_scissor() const
  {
    if(scissor_stack.empty())
      return std::nullopt;
    return scissor_stack.back();
  }

  /** @brief Record a solid-color fill draw command using the active scissor. */
  void fill(VkDeviceSize buffer_ofs, VkDeviceSize n_vertex, const Vroum3d::Math::vec4 &color = {0.0f, 0.0f, 0.0f, 1.0f})
  { fills.push_back({buffer_ofs, n_vertex, color, current_scissor()}); }

  /** @brief Record a textured quad draw command using the active scissor. */
  void texture(VkDeviceSize buffer_ofs, VkDeviceSize n_vertex, std::uint32_t texture_id)
  { textures.push_back({buffer_ofs, n_vertex, texture_id, current_scissor()}); }

  /** @brief Record an indexed text draw command using the active scissor. */
  void text(VkDeviceSize vertex_buffer_ofs, VkDeviceSize index_buffer_ofs, VkDeviceSize n_index, std::uint32_t texture_id,
            const Vroum3d::Math::vec4 &color = {0.0f, 0.0f, 0.0f, 1.0f})
  { texts.push_back({vertex_buffer_ofs, index_buffer_ofs, n_index, texture_id, color, current_scissor()}); }

  /** @brief Clear all recorded commands and reset the scissor stack. */
  void clear()
  {
    fills.clear();
    textures.clear();
    texts.clear();
    scissor_stack.clear();
  }
};

} // namespace Vroum3d::Gui

#endif
