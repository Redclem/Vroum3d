#ifndef VROUM3D_GUI_FONT_H_INCLUDED
#define VROUM3D_GUI_FONT_H_INCLUDED

#include "../math/vec.hpp"
#include "../utility.h"
#include "bitmap.hpp"
#include "common.h"

#include <cstdint>
#include <locale>
#include <map>
#include <memory>
#include <stb_truetype.h>
#include <string_view>
#include <utility>

namespace Vroum3d::Gui
{

class Font : public NonCopyable {
public:
  using font_px_t = unsigned char;

  Font(const char* pth) { open(pth); }

  Font() {}

  void open(const char* pth);

  struct Glyph
  {
    Math::vec2 start, end;
    Math::vec2 offset;
    float adv;
    uint16_t w, h;
  };

  struct GlyphAtlas : std::map<uint32_t, Glyph>
  {
    float ascent = 24.0f;
    float descent = 0.0f;
    float line_gap = 0.0f;
    float line_height = 24.0f;

    float font_height() const { return ascent - descent; }

    Rect compute_text_size(std::string_view str) const;
    std::size_t glyph_count(std::string_view str) const;

    template<typename Fun>
    static void iterate_unicode_points(std::string_view str, Fun &&f);
  };

  using atlas_glyphs_t = GlyphAtlas;

  Bitmap<font_px_t> render_char_atlas(atlas_glyphs_t &glyphs);

  // Create atlas with entries for glyphs but no image coords (useful to compute text glyph count)
  atlas_glyphs_t create_imageless_atlas();

  static std::size_t glyph_count(const GlyphAtlas* atlas, std::string_view str);

private:
  static constexpr float c_default_font_size = 24.0f;
  static constexpr std::size_t c_n_packed_chars = 0x80 - 0x20 + 0x100 - 0xc0;

  void populate_vmetrics(atlas_glyphs_t &glyphs, float font_size) const;

  static constexpr std::array<stbtt_pack_range, 2> pack_ranges(float font_size, stbtt_packedchar* packed_chars)
  {
    return {{{font_size, 0x20, nullptr, 0x80 - 0x20, packed_chars, 0, 0}, {font_size, 0xc0, nullptr, 0x100 - 0xc0, packed_chars + 0x80 - 0x20, 0, 0}}};
  }

  std::unique_ptr<char[]> m_buffer;
  stbtt_fontinfo m_info;
};

template<typename Fun>
void Font::GlyphAtlas::iterate_unicode_points(std::string_view str, Fun &&f)
{
  if(str.length() == 0)
    return;

  using cvrt_t = std::codecvt<char32_t, char, std::mbstate_t>;

  struct Converter : cvrt_t
  {
    using cvrt_t::cvrt_t;

    ~Converter() {}
  };

  Converter cvrt;
  std::mbstate_t state;

  char32_t out;

  auto iter = str.data();
  auto end_iter = iter + str.length();

  std::codecvt_base::result code;

  do
  {
    char32_t* ptr;
    code = cvrt.in(state, iter, end_iter, iter, &out, &out + 1, ptr);

    if(code == std::codecvt_base::result::error)
      return;
    if(code == std::codecvt_base::result::noconv)
      return;

    f(out);

  } while(code != std::codecvt_base::result::ok);
}

} // namespace Vroum3d::Gui

#endif // !VROUM3D_GUI_FONT_H_INCLUDED
