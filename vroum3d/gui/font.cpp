#include "font.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <fstream>
#include <memory>
#include <stdexcept>

using namespace Vroum3d::Gui;

void Vroum3d::Gui::Font::open(const char* pth)
{
  std::ifstream file(pth, std::ios::binary | std::ios::ate);
  if(!file.is_open()) throw std::runtime_error(std::format("Could not open font file {}", pth));


  std::size_t size = file.tellg();

  if(size == 0)
    throw std::runtime_error(std::format("Font file {} has null size", pth));

  m_buffer = std::make_unique<char[]>(size);
  file.seekg(0, std::ios::beg);

  file.read(m_buffer.get(), size);
  stbtt_InitFont(&m_info, reinterpret_cast<unsigned char*>(m_buffer.get()), 0);
}

void Font::populate_vmetrics(Font::atlas_glyphs_t &glyphs, float font_size) const
{
  int asc = 0, desc = 0, gap = 0;
  stbtt_GetFontVMetrics(&m_info, &asc, &desc, &gap);
  float scale = stbtt_ScaleForPixelHeight(&m_info, font_size);
  glyphs.ascent = float(asc) * scale;
  glyphs.descent = float(desc) * scale;
  glyphs.line_gap = float(gap) * scale;
  glyphs.line_height = float(asc - desc + gap) * scale;
}

Bitmap<Font::font_px_t> Font::render_char_atlas(Font::atlas_glyphs_t &glyphs)
{
  Bitmap<Font::font_px_t> res(1024, 1024);
  stbtt_pack_context ctx;

  check(stbtt_PackBegin(&ctx, res.data(), res.w(), res.h(), res.w(), 1, nullptr));
  stbtt_PackSetSkipMissingCodepoints(&ctx, 1);

  std::vector<stbtt_packedchar> packed_chars(c_n_packed_chars);

  constexpr float font_size = c_default_font_size;
  populate_vmetrics(glyphs, font_size);

  auto pr = pack_ranges(font_size, packed_chars.data());

  stbtt_PackFontRanges(&ctx, reinterpret_cast<unsigned char*>(m_buffer.get()), 0, pr.data(), pr.size());

  uint32_t req_w(0), req_h(0);
  for(auto &elem: packed_chars)
  {
    req_w = std::max<uint32_t>(req_w, elem.x1);
    req_h = std::max<uint32_t>(req_h, elem.y1);
  }

  stbtt_PackEnd(&ctx);

  float wf(req_w), hf(req_h);

  for(auto &elem: pr)
  {
    uint32_t code(elem.first_unicode_codepoint_in_range);
    for(auto iter = elem.chardata_for_range, end = elem.chardata_for_range + elem.num_chars; iter != end; ++iter, ++code)
    {
      glyphs.insert_or_assign(code, Glyph{{float(iter->x0) / wf, float(iter->y0) / hf},
                                          {float(iter->x1) / wf, float(iter->y1) / hf},
                                          {iter->xoff, iter->yoff},
                                          iter->xadvance,
                                          uint16_t(iter->x1 - iter->x0),
                                          uint16_t(iter->y1 - iter->y0)});
    }
  }

  return res.sub(0, 0, req_w, req_h);
}

Font::atlas_glyphs_t Font::create_imageless_atlas()
{
  atlas_glyphs_t res;
  populate_vmetrics(res, c_default_font_size);

  auto pr = pack_ranges(1.0f, nullptr);

  for(auto &range: pr)
  {
    for(int j = 0; j < range.num_chars; ++j)
    {
      int cp = range.array_of_unicode_codepoints ? range.array_of_unicode_codepoints[j] : (range.first_unicode_codepoint_in_range + j);
      if(stbtt_FindGlyphIndex(&m_info, cp) != 0)
      {
        res.emplace(cp, atlas_glyphs_t::mapped_type{});
      }
    }
  }
  return res;
}

using cvrt_t = std::codecvt<char32_t, char, std::mbstate_t>;

struct Converter : cvrt_t
{
  using cvrt_t::cvrt_t;

  ~Converter() {}
};

Rect Vroum3d::Gui::Font::GlyphAtlas::compute_text_size(std::string_view str) const
{
  float xmin(0.0f), xmax(0.0f), adv(0.0f);
  float ymin(0.0f), ymax(0.0f);

  auto proc_fun = [&](char32_t out) {
    if(auto iter = find(out); iter != end())
    {
      xmax = std::max(xmax, adv + float(iter->second.w) + iter->second.offset.x);
      xmin = std::min(xmin, adv + iter->second.offset.x);

      ymin = std::min(ymin, iter->second.offset.y);
      ymin = std::min(ymin, iter->second.offset.y + float(iter->second.h));
      adv += iter->second.adv;
    }
  };

  iterate_unicode_points(str, proc_fun);

  return {xmin, ymin, xmax - xmin, ymax - ymin};
}

std::size_t Vroum3d::Gui::Font::glyph_count(const GlyphAtlas* atlas, std::string_view str)
{
  std::size_t res(0);

  if(atlas)
  {
    auto fun = [&](char32_t out) {
      if(atlas->find(out) != atlas->end())
        res++;
    };
    GlyphAtlas::iterate_unicode_points(str, fun);
  }
  else
  {
    auto pr = pack_ranges(1.0f, nullptr);
    auto fun = [&](char32_t out) {
      for(const auto &range: pr)
      {
        if(range.array_of_unicode_codepoints)
        {
          for(int j = 0; j < range.num_chars; ++j)
          {
            if(char32_t(range.array_of_unicode_codepoints[j]) == out)
            {
              res++;
              return;
            }
          }
        }
        else if(out >= char32_t(range.first_unicode_codepoint_in_range) && out < char32_t(range.first_unicode_codepoint_in_range + range.num_chars))
        {
          res++;
          return;
        }
      }
    };
    GlyphAtlas::iterate_unicode_points(str, fun);
  }

  return res;
}

std::size_t Vroum3d::Gui::Font::GlyphAtlas::glyph_count(std::string_view str) const
{
  return Font::glyph_count(this, str);
}
