#ifndef VROUM3D_MATH_CAMERA_HPP_INCLUDED
#define VROUM3D_MATH_CAMERA_HPP_INCLUDED

#include "geometry.h"
#include "mat.hpp"
#include "vec.hpp"

#include <cmath>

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

  static constexpr float c_default_fov_x = float(M_PI_2);
  static constexpr float c_default_znear = 0.01f;
  static constexpr float c_default_zfar = 1000.0f;

  PerspectiveCamera(vec3 position = {0.0f, 0.0f, 0.0f}, float yaw = 0.0f, float pitch = 0.0f, float fov_x = c_default_fov_x, float znear = c_default_znear,
                    float zfar = c_default_zfar, float aspect = 1.0f) :
    Camera(position, yaw, pitch), m_fov_x(fov_x > 0.0f ? fov_x : c_default_fov_x), m_znear(znear > 0.0f ? znear : c_default_znear),
    m_zfar(zfar > m_znear ? zfar : c_default_zfar), m_aspect(aspect > 0.0f ? aspect : 1.0f)
  {}
  virtual ~PerspectiveCamera() = default;

  virtual vec3 eye_position() const { return m_position; }

  vec3 position() const { return eye_position(); }

  float yaw() const { return m_yaw; }

  float pitch() const { return m_pitch; }

  void set_yaw(float yaw) { m_yaw = yaw; }

  void set_pitch(float pitch) { m_pitch = std::clamp<float>(pitch, -float(M_PI_2), float(M_PI_2)); }

  void set_aspect(float aspect) { m_aspect = aspect > 0.0f ? aspect : 1.0f; }

  void set_fov_x(float fov_x) { m_fov_x = fov_x > 0.0f ? fov_x : c_default_fov_x; }

  void set_fov_y(float fov_y)
  {
    if(fov_y > 0.0f)
      m_fov_x = 2.0f * std::atan(std::tan(fov_y * 0.5f) * m_aspect);
    else
      m_fov_x = c_default_fov_x;
  }

  void set_clip_planes(float znear, float zfar)
  {
    m_znear = znear > 0.0f ? znear : c_default_znear;
    m_zfar = zfar > m_znear ? zfar : c_default_zfar;
  }

  float fov_x() const { return m_fov_x; }

  float fov_y() const { return 2.0f * std::atan(std::tan(m_fov_x * 0.5f) / m_aspect); }

  float znear() const { return m_znear; }

  float zfar() const { return m_zfar; }

  float aspect() const { return m_aspect; }

  /** World space -> Camera space (+X right, +Y up, -Z forward). */
  mat4 get_matrix() const
  {
    using namespace Vroum3d::Math;
    return mat4(rotate<0>(-m_pitch) * rotate<1>(m_yaw)) * translate(-eye_position());
  }

  /** Camera space -> World space. */
  mat4 get_inv_matrix() const
  {
    using namespace Vroum3d::Math;
    return translate(eye_position()) * mat4(get_inv_matrix_orient_only());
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
    auto p = Vroum3d::Math::proj<float, true>(fov_y(), m_aspect, m_znear, m_zfar);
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

  /** Outgoing world-space ray from eye_position() through viewport center (0, 0) in [-1, 1]^2. */
  Ray center_ray() const
  {
    vec3 dir = get_inv_matrix_orient_only() * vec3(0.0f, 0.0f, -1.0f);
    const float len = dir.norm();
    if(len > 1e-8f)
      dir /= len;
    return {eye_position(), dir};
  }

  /** Outgoing world-space ray for an arbitrary Vulkan NDC coordinate in [-1, 1]^2 (Y-down). */
  Ray view_ray(const vec2 &ndc = {0.0f, 0.0f}) const
  {
    const float tx = std::tan(m_fov_x * 0.5f);
    const float ty = std::tan(fov_y() * 0.5f);
    vec3 local_dir(ndc.x * tx, -ndc.y * ty, -1.0f);
    vec3 dir = get_inv_matrix_orient_only() * local_dir;
    const float len = dir.norm();
    if(len > 1e-8f)
      dir /= len;
    return {eye_position(), dir};
  }

private:
  float m_fov_x;
  float m_znear;
  float m_zfar;
  float m_aspect;
};

/** Third-person / over-the-shoulder perspective camera orbiting a target point. */
class ThirdPersonCamera : public PerspectiveCamera {
public:
  ThirdPersonCamera(vec3 target = {0.0f, 0.0f, 0.0f}, float distance = 4.0f, vec3 shoulder_offset = {0.0f, 1.0f, 0.0f}, float yaw = 0.0f, float pitch = 0.0f,
                    float fov_x = c_default_fov_x, float znear = c_default_znear, float zfar = c_default_zfar, float aspect = 1.0f) :
    PerspectiveCamera(target, yaw, pitch, fov_x, znear, zfar, aspect), m_target(target), m_distance(std::clamp(distance, m_min_distance, m_max_distance)),
    m_shoulder_offset(shoulder_offset)
  {}

  void set_target(const vec3 &target) { m_target = target; }

  void add_target(const vec3 &delta) { m_target += delta; }

  const vec3 &target() const { return m_target; }

  void set_distance(float distance) { m_distance = std::clamp(distance, m_min_distance, m_max_distance); }

  void add_distance(float delta) { set_distance(m_distance + delta); }

  float distance() const { return m_distance; }

  void set_distance_limits(float min_dist, float max_dist)
  {
    m_min_distance = std::max(0.05f, min_dist);
    m_max_distance = std::max(m_min_distance, max_dist);
    m_distance = std::clamp(m_distance, m_min_distance, m_max_distance);
  }

  void set_shoulder_offset(const vec3 &offset) { m_shoulder_offset = offset; }

  const vec3 &shoulder_offset() const { return m_shoulder_offset; }

  vec3 eye_position() const override
  {
    return m_target + get_inv_matrix_orient_only() * vec3(m_shoulder_offset.x, m_shoulder_offset.y, m_distance + m_shoulder_offset.z);
  }

private:
  vec3 m_target;
  float m_min_distance = 0.5f;
  float m_max_distance = 50.0f;
  float m_distance;
  vec3 m_shoulder_offset;
};
} // namespace Vroum3d::Math

#endif
