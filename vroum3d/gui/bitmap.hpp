#ifndef VROUM3D_GUI_BITMAP_HPP_INCLUDED
#define VROUM3D_GUI_BITMAP_HPP_INCLUDED

#include <cstdint>
#include <memory>
#include <sys/types.h>

namespace Vroum3d::Gui
{

/** Simple bitmap class with custom pixel type, without padding */
template<typename Px>
class Bitmap {
public:
  using px_t = Px;
  using uint32_t = std::uint32_t;

  /** @brief Reset bitmap dimensions to zero and release pixel storage. */
  void clear()
  {
    m_w = m_h = 0;
    m_data = nullptr;
  }

  /** @brief Construct an empty bitmap. */
  Bitmap() {}

  /** @brief Allocate uninitialized pixel storage for the given dimensions.
   *  @param w Width in pixels.
   *  @param h Height in pixels. */
  void create(uint32_t w, uint32_t h)
  {
    m_w = w;
    m_h = h;
    m_data = std::make_unique<px_t[]>(w * h);
  }

  /** @brief Construct a bitmap with the given dimensions.
   *  @param w Width in pixels.
   *  @param h Height in pixels. */
  Bitmap(uint32_t w, uint32_t h) { create(w, h); }

  /** @brief Return bitmap width in pixels. */
  auto w() const { return m_w; }

  /** @brief Return bitmap height in pixels. */
  auto h() const { return m_h; }

  /** @brief Return raw pointer to the underlying pixel buffer. */
  auto data() const { return m_data.get(); }

  /** @brief Read-only pixel access at (x, y). */
  auto &at(auto x, auto y) const { return m_data[x + m_w * y]; }

  /** @brief Mutable pixel access at (x, y). */
  auto &at(auto x, auto y) { return m_data[x + m_w * y]; }

  /** @brief Extract a rectangular sub-region into a new bitmap.
   *  @param x Left coordinate of the sub-region.
   *  @param y Top coordinate of the sub-region.
   *  @param w Width of the sub-region.
   *  @param h Height of the sub-region.
   *  @return Newly allocated bitmap containing the copied pixels. */
  Bitmap sub(uint32_t x, uint32_t y, uint32_t w, uint32_t h) const
  {
    Bitmap res(w, h);

    for(uint32_t iterx(0); iterx != w; ++iterx)
      for(uint32_t itery(0); itery != h; ++itery) res.at(iterx, itery) = at(x + iterx, y + itery);

    return res;
  }


private:
  uint32_t m_w = 0, m_h = 0;
  std::unique_ptr<px_t[]> m_data;
};

} // namespace Vroum3d::Gui

#endif // !VROUM3D_GUI_BITMAP_HPP_INCLUDED
