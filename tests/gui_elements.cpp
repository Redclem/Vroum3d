#include <debug.h>
#include <vroum3d.h>
#include <gui/base.h>
#include <gui/common.h>

#include <array>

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

  return 0;
}
