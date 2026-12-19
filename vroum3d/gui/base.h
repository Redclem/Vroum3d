#ifndef VROUM3D_GUI_BASE_H_INCLUDED
#define VROUM3D_GUI_BASE_H_INCLUDED

#include "../core/allocator.h"
#include "../core/instance.h"
#include "../core/objects.h"
#include "../core/pipeline.h"
#include "../volk_wrapper.h"
#include "bitmap.hpp"
#include "common.h"
#include "font.h"

#include <SDL3/SDL_events.h>
#include <map>
#include <stb_image.h>
#include <string_view>

namespace Vroum3d::Gui
{

class Base;

class Element {
  friend class Base;

protected:
  Base* m_base;
  Rect m_position;
  VkDeviceSize m_buffer_offset;
  Element* m_next_element;
  Element* m_parent_element = nullptr; // Parent element, i.e. the element managing this element's position
  Math::vec4 m_highlight_color = {0.0f, 0.0f, 0.0f, 0.0f};
  bool m_visible = true;

public:
  auto next_element() const { return m_next_element; }

  void set_buffer_offset(VkDeviceSize offset) { m_buffer_offset = offset; }

  constexpr Element(Base* base) : m_base(base) {}

  Base* base() const { return m_base; }

  static constexpr VkDeviceSize c_buffer_size = 0;

  /** Get required buffer size for this element
   * Does not include child elements!
   * Should be constant or at least fixed after init */
  constexpr virtual VkDeviceSize buffer_size() const { return c_buffer_size; };

  /** Init Element :
   * - Call ancestor's init function (including if deriving directly from Element !)
   * - Init child elements
   * - Require needed textures from base using require_texture
   * - Build required vk objects
   */
  virtual void init();

  /** Record upload commands for data upload on initialization / size change
   * Do not call on child elements
   * \param buffer_data_ptr Pointer to area of memory mapped to buffer. Does not account of offset of current element.
   */
  virtual void upload_buffer(char* buffer_data_ptr) = 0;

  /** Get minimal element dimension.
   * This function is usually called before arrange to gather information about sizes of child elements.
   */
  virtual Extent get_min_dimensions() { return {0, 0}; }

  /** Update inner state on position change.
   * Should arrange child elements / elements contained */
  virtual void arrange();

  const Rect &position() const { return m_position; }

  void set_position(const Rect &p) { m_position = p; }

  /** Record render commands in given struct
   * Also record appropriate child commands */
  virtual void record_render_commands(RenderCommands &rc) = 0;

  /**
   * Utility functions and structs for rendering
   * Frame structure
   */

  // Data required to render a frame
  struct FrameRenderData
  { std::array<Point, 10> points; };

  /**
   * Write data for frame rendering
   *
   * @param rd render data
   * @param out_pos Rectangle describing the outside of the frame
   * @param width Frame width
   *
   */
  static void frame_write_buffer(char* buffer_data_ptr, Rect outer_pos, px_t width)
  {
    FrameRenderData &rd = *reinterpret_cast<FrameRenderData*>(buffer_data_ptr);

    auto pts_outer = outer_pos.rect_points();
    outer_pos.shrink(width);
    auto pts_inner = outer_pos.rect_points();

    rd.points[0] = pts_outer[0];
    rd.points[1] = pts_inner[0];
    rd.points[2] = pts_outer[1];
    rd.points[3] = pts_inner[1];
    rd.points[4] = pts_outer[2];
    rd.points[5] = pts_inner[2];
    rd.points[6] = pts_outer[3];
    rd.points[7] = pts_inner[3];
    rd.points[8] = pts_outer[0];
    rd.points[9] = pts_inner[0];
  }

  static void frame_render(RenderCommands &rc, VkDeviceSize offset, const Math::vec4 &color = {0.0f, 0.0f, 0.0f, 1.0f}) { rc.fill(offset, 10, color); }

  struct RectRenderData
  { std::array<Point, 4> points; };

  /**
   * Write data for filled rectangle rendering
   *
   * @param buffer_data_ptr Pointer to buffer space receiving data
   * @param pos Rectangle bounds
   */
  static void rect_write_buffer(char* buffer_data_ptr, const Rect &pos)
  {
    RectRenderData &rd = *reinterpret_cast<RectRenderData*>(buffer_data_ptr);
    auto pts = pos.rect_points();
    rd.points = {{pts[0], pts[1], pts[3], pts[2]}};
  }

  static void rect_render(RenderCommands &rc, VkDeviceSize offset, const Math::vec4 &color = {0.0f, 0.0f, 0.0f, 1.0f}) { rc.fill(offset, 4, color); }

  /**
   * Text utility functions
   */

  struct GlyphData
  { TexturedPoint pts[4]; };

  /**
   * Compute buffer size to reserve to render text
   *
   * @param glyphs Glyphs to use to check if code point is rendered
   * @param str The UTF-8 string to be rendered
   *
   */
  static VkDeviceSize text_byte_size(const Font::GlyphAtlas* glyphs, std::string_view str) { return text_byte_size(Font::glyph_count(glyphs, str)); }

  static VkDeviceSize text_byte_size(const Font::GlyphAtlas &glyphs, std::string_view str) { return text_byte_size(Font::glyph_count(&glyphs, str)); }

  /**
   * Compute buffer size to reserve to render text
   *
   * @param n_glyphs number of rendered glyphs
   *
   */
  static VkDeviceSize text_byte_size(std::uint32_t n_glyphs)
  {
    if(n_glyphs == 0) return 0;
    return n_glyphs * (sizeof(Element::GlyphData) + 5 * sizeof(std::uint16_t)) - sizeof(std::uint16_t);
  }

  /**
   * Export text buffer data
   *
   * @param glyphs Glyphs to use
   * @param str String to be rendered
   * @param buffer_data_ptr Pointer to buffer space receiving data. Minimal size can be computed using text_byte_size
   * @param text_origin Origin of the text (position of first glyph)
   * @return The number of glyphs to render
   *
   */
  static std::uint32_t text_write_buffer(char* buffer_data_ptr, const Font::GlyphAtlas &glyphs, std::string_view str, Math::vec2 text_origin)
  {
    auto* glyph_out_iter(reinterpret_cast<GlyphData*>(buffer_data_ptr));

    std::uint16_t idx(0);

    float adv(0.0f);

    std::uint32_t n_glyphs = 0;

    auto proc_vert = [&](char32_t point) {
      auto iter = glyphs.find(point);
      if(iter == glyphs.end()) return;

      const auto &g = iter->second;

      glyph_out_iter->pts[0] = {{adv + text_origin.x + g.offset.x, g.offset.y + text_origin.y}, g.start};
      glyph_out_iter->pts[1] = {{adv + text_origin.x + g.offset.x + g.w, g.offset.y + text_origin.y}, {g.end.x, g.start.y}};
      glyph_out_iter->pts[2] = {{adv + text_origin.x + g.offset.x, g.offset.y + g.h + text_origin.y}, {g.start.x, g.end.y}};
      glyph_out_iter->pts[3] = {{adv + text_origin.x + g.offset.x + g.w, g.offset.y + g.h + text_origin.y}, g.end};

      glyph_out_iter++;
      adv += g.adv;
      n_glyphs++;
    };

    glyphs.iterate_unicode_points(str, proc_vert);

    std::uint16_t* index_iter = reinterpret_cast<std::uint16_t*>(glyph_out_iter);

    for(std::size_t g(0); g != n_glyphs; ++g)
    {
      if(g) *(index_iter++) = 0xFFFF;

      *(index_iter++) = idx++;
      *(index_iter++) = idx++;
      *(index_iter++) = idx++;
      *(index_iter++) = idx++;
    }

    return n_glyphs;
  }

  /**
   * Record label render commands
   *
   * @param rc RenderCommands to record into
   * @param buffer offset for label data
   * @param n_glyphs number of glyphs to render
   * @param set_index index of the glyph atlas into the descriptor set
   * @return Type and description of the returned value.
   */
  static void text_render(RenderCommands &rc, VkDeviceSize offset, std::size_t n_glyphs, std::uint32_t set_index, const Math::vec4 &color = {0.0f, 0.0f, 0.0f, 1.0f})
  {
    if(n_glyphs) rc.text(offset, offset + n_glyphs * sizeof(GlyphData), n_glyphs * 5 - 1, set_index, color);
  }

  void set_parent_element(Element* elem) { m_parent_element = elem; }

  Element* parent_element() const { return m_parent_element; }

  /** Call when size of element is changed or should be reevaluated (typically if child size changes) */
  virtual void on_layout_change()
  {
    if(m_parent_element) m_parent_element->on_layout_change();
  }

  const Math::vec4 &highlight_color() const { return m_highlight_color; }

  void set_highlight_color(const Math::vec4 &c) { m_highlight_color = c; }

  virtual bool is_interactive() const { return false; }

  virtual bool wants_text_input() const { return false; }

  virtual Element* hit_test(Point p) { return (m_visible && is_interactive() && m_position.contains(p)) ? this : nullptr; }

  virtual bool is_or_contains(const Element* target) const { return this == target; }

  virtual std::optional<Rect> child_clip_rect() const { return std::nullopt; }

  virtual Rect highlight_rect() const { return m_position; }

  virtual bool on_event(const Event &) { return false; }

  bool visible() const { return m_visible; }

  void set_visible(bool v);

  void show() { set_visible(true); }

  void hide() { set_visible(false); }

  void toggle() { set_visible(!m_visible); }

  bool is_hovered() const;
  bool is_active() const;
  bool is_text_focused() const;
};

class Base : public AssignDestroy<Base> {
public:
  struct Texture
  {
    VkHandle<VkImage> img;
    VkHandle<VkImageView> view;
    Core::Allocator::OwnedMemory mem;

    std::uint32_t w, h;
    std::uint32_t set_index;
    VkFormat format = VK_FORMAT_R8G8B8A8_SRGB;
  };

  struct FontAtlas
  {
    VkHandle<VkImage> img;
    VkHandle<VkImageView> view;
    Core::Allocator::OwnedMemory mem;

    Font::atlas_glyphs_t glyphs;
    std::uint32_t set_index;
  };

  using texture_ptr_t = Texture*;
  using font_ptr_t = FontAtlas*;

  static constexpr VkDeviceSize c_element_buffer_alignment_mask = 3;

  static_assert((c_element_buffer_alignment_mask & (c_element_buffer_alignment_mask + 1)) == 0);

private:
  using texture_container_t = std::map<std::string, Texture>;
  using font_container_t = std::map<std::string, FontAtlas>;

  struct Layer
  {
    Element* root = nullptr;
    bool blocks_input = false;
  };

  std::vector<Layer> m_layers;
  Element* m_first_element = nullptr;
  Element *m_hovered_elem = nullptr, *m_active_elem = nullptr, *m_text_focus_elem = nullptr;
  Element *m_popup_elem = nullptr, *m_popup_owner = nullptr;
  VkDeviceSize m_highlight_buffer_ofs = 0;

  Core::DisplayInstance* m_instance;
  Core::PipelineResource* m_pipe_res;
  VkDevice m_device;

  VkHandle<VkBuffer> m_buffer;
  Core::Allocator::OwnedMemory m_buffer_mem;
  VkDeviceSize m_buffer_size = 0;
  char* m_mapped_buffer_ptr = nullptr;
  texture_container_t m_textures;
  font_container_t m_fonts;

  Core::Pipeline m_fill_pipe, m_textured_pipe, m_text_pipe;
  RenderCommands m_render_commands;
  VkHandle<VkCommandPool> m_cmd_pool;
  std::vector<VkCommandBuffer> m_cmd_bufs;
  VkHandle<VkDescriptorPool> m_desc_pool;
  VkDescriptorSet m_tex_des_set;

  font_ptr_t m_default_font = nullptr;

public:
  ~Base() { destroy(); }

  void set_root_elem(Element* elem)
  {
    clear_layers();
    if(elem) m_layers.push_back({elem, false});
  }

  void add_layer(Element* elem, bool blocks_input = false)
  {
    if(elem) m_layers.push_back({elem, blocks_input});
  }

  void remove_layer(Element* elem);

  void clear_layers();

  void destroy();

  auto instance() const { return m_instance; }

  font_ptr_t default_font() const { return m_default_font; }

  Base(Core::DisplayInstance &inst, Core::PipelineResource &pr);

  VkDevice device() const { return m_device; }

  void init();

  void arrange()
  {
    for(auto &layer: m_layers)
    {
      if(!layer.root) continue;
      layer.root->set_position({0, 0, instance()->w(), instance()->h()});
      layer.root->arrange();
    }
  }

  void register_element(Element* elem)
  {
    elem->m_next_element = m_first_element;
    m_first_element = elem;
  }

  /** Require a texture to be loaded for future use. Should be called before or during base / element initialization
   * \param pth path of the texture to load
   * \warning Does not load the texture immediately. Texture is loaded after all required textures have been gathered and all elements initialized.
   * */

  template<typename T>
  texture_ptr_t require_texture(T &&pth)
  { return &m_textures.emplace(std::forward<T>(pth), Texture{}).first->second; }

  template<typename Pth>
  font_ptr_t require_font(Pth &&pth)
  {
    auto [iter, wasins] = m_fonts.emplace(std::forward<Pth>(pth), FontAtlas{});

    if(wasins)
    {
      Font f(pth);
      iter->second.glyphs = f.create_imageless_atlas();
    }

    return &iter->second;
  }

  template<typename Pth>
  void set_default_font(Pth &&pth)
  { m_default_font = require_font(std::forward<Pth>(pth)); }

  void render();

  /** Upload element and highlight buffers for the current frame (CPU-only, call after acquire_next_image). */
  void upload_buffers();

  /** Record GUI draw commands into an already-active render pass. */
  void record_draws(Core::CommandBufferRef<> cmd_buf);

  Element* hovered_elem() const { return m_hovered_elem; }

  Element* active_elem() const { return m_active_elem; }

  Element* text_focus_elem() const { return m_text_focus_elem; }

  void set_text_focus(Element* elem);

  void clear_text_focus() { set_text_focus(nullptr); }

  Element* popup_elem() const { return m_popup_elem; }

  void set_popup_elem(Element* elem, Element* owner = nullptr);

  void close_popup() { set_popup_elem(nullptr, nullptr); }

  bool handle_event(const SDL_Event &ev);

  void on_element_hidden(const Element* elem);

private:
  void update_hovered_element(Point pos);

  struct StbiDeleter
  {
    void operator()(unsigned char* ptr) { stbi_image_free(ptr); }
  };

  using StbiPtr = std::unique_ptr<unsigned char, StbiDeleter>;

  void init_command_buffers();
  void build_render_buffer();
  void create_descriptor_set();

  VkDeviceSize load_textures(std::vector<StbiPtr> &textures);
  void write_texture_upload_commands(Core::CommandBuffer &cmd_buffer, const std::vector<StbiPtr> &textures, char* dt, VkBuffer upl_buffer, VkDeviceSize ofs);

  using font_bitmap_t = Bitmap<uint8_t>;

  VkDeviceSize load_font_bitmaps(std::vector<font_bitmap_t> &bitmaps);
  void write_font_upload_commands(Core::CommandBuffer &cmd_buffer, const std::vector<font_bitmap_t> &bitmaps, char* dt, VkBuffer upl_buffer, VkDeviceSize ofs);
};

} // namespace Vroum3d::Gui

#endif
