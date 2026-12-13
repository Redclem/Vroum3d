#ifndef VROUM3D_MATH_CAMERA_HPP_INCLUDED
#define VROUM3D_MATH_CAMERA_HPP_INCLUDED

#include "mat.hpp"
#include "vec.hpp"

namespace Vroum3d::Math
{

/** FPS Style camera */
class Camera {
public:
  Camera(vec3 position = {0}, float yaw = 0, float pitch = 0) : m_position(position), m_yaw(yaw), m_pitch(pitch) {}

  void add_position(const auto &dpos) { m_position += dpos; }

  void add_yaw(const auto &dyaw) { m_yaw += dyaw; }

  void add_pitch(const auto &dpitch) { m_pitch = std::clamp<float>(m_pitch + dpitch, -M_PI_2, M_PI_2); }

  /** Get camera transform. No projection.
   *
   * World space -> Cam space
   * */
  mat4 get_matrix() const { return scale(vec4(-1.0, -1.0, 1.0, 1.0)) * mat4(rotate<0>(m_pitch) * rotate<1>(m_yaw)) * translate(-m_position); }

  /** Get inverse camera transform.
   *
   * Cam Space -> World Space
   * */
  mat4 get_inv_matrix() const { return translate(m_position) * mat4(rotate<1>(-m_yaw) * rotate<0>(-m_pitch)) * scale(vec4(-1.0, -1.0, 1.0, 1.0)); }

  mat3 get_inv_matrix_orient_only() const { return rotate<1>(-m_yaw) * rotate<0>(-m_pitch); }

  const auto &position() const { return m_position; }

protected:
  vec3 m_position;
  float m_yaw;
  float m_pitch;
};

/** Right-handed FPS perspective camera (+X right, +Y up, -Z forward) with integrated
 *  Reverse-Z Vulkan projection (Y-flipped in projection rather than X/Y-mirrored in view). */
class PerspectiveCamera : public Camera {
public:
  using vec3 = Vroum3d::Math::vec3;
  using vec4 = Vroum3d::Math::vec4;
  using mat3 = Vroum3d::Math::mat3;
  using mat4 = Vroum3d::Math::mat4;

  static constexpr float c_default_fov_y = float(M_PI_2);
  static constexpr float c_default_znear = 0.01f;
  static constexpr float c_default_zfar = 1000.0f;

  PerspectiveCamera(vec3 position = {0.0f, 0.0f, 0.0f}, float yaw = 0.0f, float pitch = 0.0f, float fov_y = c_default_fov_y, float znear = c_default_znear,
                    float zfar = c_default_zfar, float aspect = 1.0f) :
    Camera(position, yaw, pitch), m_fov_y(fov_y > 0.0f ? fov_y : c_default_fov_y), m_znear(znear > 0.0f ? znear : c_default_znear),
    m_zfar(zfar > m_znear ? zfar : c_default_zfar), m_aspect(aspect > 0.0f ? aspect : 1.0f)
  {}

  void set_aspect(float aspect) { m_aspect = aspect > 0.0f ? aspect : 1.0f; }

  void set_fov_y(float fov_y) { m_fov_y = fov_y > 0.0f ? fov_y : c_default_fov_y; }

  void set_clip_planes(float znear, float zfar)
  {
    m_znear = znear > 0.0f ? znear : c_default_znear;
    m_zfar = zfar > m_znear ? zfar : c_default_zfar;
  }

  float fov_y() const { return m_fov_y; }

  float znear() const { return m_znear; }

  float zfar() const { return m_zfar; }

  float aspect() const { return m_aspect; }

  /** World space -> Camera space (+X right, +Y up, -Z forward). */
  mat4 get_matrix() const
  {
    using namespace Vroum3d::Math;
    return mat4(rotate<0>(-m_pitch) * rotate<1>(m_yaw)) * translate(-m_position);
  }

  /** Camera space -> World space. */
  mat4 get_inv_matrix() const
  {
    using namespace Vroum3d::Math;
    return translate(m_position) * mat4(get_inv_matrix_orient_only());
  }

  /** Camera orientation -> World orientation. */
  mat3 get_inv_matrix_orient_only() const
  {
    using namespace Vroum3d::Math;
    return rotate<1>(-m_yaw) * rotate<0>(m_pitch);
  }

  /** Vulkan Reverse-Z perspective projection with Y-flip (preserves right-handed X). */
  mat4 proj_matrix() const
  {
    auto p = Vroum3d::Math::proj<float, true>(m_fov_y, m_aspect, m_znear, m_zfar);
    p[1][1] = -p[1][1];
    return p;
  }

  mat4 proj_matrix(float aspect)
  {
    set_aspect(aspect);
    return proj_matrix();
  }

  mat4 view_proj_matrix() const { return proj_matrix() * get_matrix(); }

  mat4 view_proj_matrix(float aspect)
  {
    set_aspect(aspect);
    return view_proj_matrix();
  }

  /** Inverse view-projection mapping Vulkan NDC [-1, 1] x [-1, 1] x [0, 1] to world space. */
  mat4 screen_to_world_matrix() const
  {
    const auto p = proj_matrix();
    auto inv_proj = mat4::scale(vec4(0.0f));
    inv_proj[0][0] = 1.0f / p[0][0];
    inv_proj[1][1] = 1.0f / p[1][1];
    inv_proj[2][3] = -1.0f;
    inv_proj[3][2] = 1.0f / p[2][3];
    inv_proj[3][3] = p[2][2] / p[2][3];
    return get_inv_matrix() * inv_proj;
  }

  mat4 screen_to_world_matrix(float aspect)
  {
    set_aspect(aspect);
    return screen_to_world_matrix();
  }

private:
  float m_fov_y;
  float m_znear;
  float m_zfar;
  float m_aspect;
};
} // namespace Vroum3d::Math

#endif
