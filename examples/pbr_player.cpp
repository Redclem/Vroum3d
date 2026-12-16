#include "../vroum3d/vroum3d.h"
#include "collision/collision_world.h"

#include <SDL3/SDL.h>
#include <chrono>
#include <iostream>
#include <vector>

using namespace Vroum3d::Core;
using namespace Vroum3d::Math;
using namespace Vroum3d::Pbr;
using namespace Vroum3d::Collision;
using namespace Vroum3d::Gui;

int main(int argc, char* argv[])
{
  const char* model_path = argc > 1 ? argv[1] : "models/animated.gltf";

  Display disp("Vroum3d PBR Player", 1280, 720);
  DisplayInstance inst(disp, Vroum3d::Pbr::InstanceInfo<>());
  PipelineResource pr(inst);

  ModelAsset asset = ModelAsset::load(inst, model_path);

  PbrScene scene;
  InstantiateOptions opts = {};
  opts.apply_parent_transforms = true;
  opts.recursive = true;
  SceneObject ground = scene.instantiate_node(asset, "Ground", {}, opts);
  SceneObject character = scene.instantiate_node(asset, "Character", {}, opts);

  CollisionWorld col_world;
  col_world.add(ground.asset()->aabb());

  SceneObject armature = scene.instantiate_node(asset, "Armature", {}, opts);

  armature.attach_to(character);

  int arm_node_id = armature.find_node("Arm.R");
  if(arm_node_id == -1)
  {
    std::cout << "Arm not found\n";
    return 1;
  }

  const auto &arm_node = scene.node(arm_node_id);

  if(!ground || !character)
  {
    std::cout << "Could not load mesh\n";
    return 1;
  }

  std::size_t current_clip = 0;
  if(!asset.animations().empty())
  {
    ground.play_animation(0);
    std::cout << "Loaded " << asset.animations().size() << " animation clip(s); playing [0] " << asset.animations()[0].name << " (" << asset.animations()[0].duration
              << "s)\n";
  }
  else
  {
    std::cout << "No animation clips found in " << model_path << "\n";
  }

  PbrRenderer renderer(inst, pr);
  if(asset.lights().empty())
    renderer.set_lights(ShadowMapManager::default_lights(), vec3(0.08f));
  else
    renderer.set_lights(asset.lights(), vec3(0.08f));

  uint32_t max_pairs = std::max(1024u, scene.total_cluster_pairs());
  uint32_t max_insts = std::max(256u, scene.total_primitive_instances());
  uint32_t max_lights = std::max(16u, uint32_t(asset.lights().size()));
  renderer.init(asset, max_insts, max_pairs, max_lights);

  PerspectiveCamera fps_cam =
    !asset.cameras().empty() ? asset.cameras()[0].to_camera(float(inst.w()) / float(inst.h()))
                             : PerspectiveCamera(vec3(0.0f, 1.5f, 4.0f), 0.0f, 0.0f, PerspectiveCamera::c_default_fov_x, 0.1f, 500.0f, float(inst.w()) / float(inst.h()));
  const auto &aabb = asset.aabb();
  const bool aabb_valid = aabb.min.x <= aabb.max.x;
  vec3 model_center = aabb_valid ? (aabb.min + aabb.max) * 0.5f : vec3(0.0f, 1.0f, 0.0f);
  float model_radius = aabb_valid ? std::max(1.0f, (aabb.max - aabb.min).norm() * 0.75f) : 4.0f;
  ThirdPersonCamera orbit_cam(model_center, model_radius, {}, 0.0f, -0.2f, PerspectiveCamera::c_default_fov_x, 0.1f, 500.0f, float(inst.w()) / float(inst.h()));
  bool use_orbit = true;
  PerspectiveCamera* active_cam = &orbit_cam;

  CommandPool pool(inst, inst.graphic_queue_index(), VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT);
  CommandBufferVector cmd_bufs(inst, pool, DisplayInstance::c_frames_in_flight);

  auto prev_time = std::chrono::steady_clock::now();
  bool run = true;
  bool paused = false;
  bool mouse_look = false;

  vec3 char_pos(0);

  while(run)
  {
    auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - prev_time).count();
    prev_time = now;

    SDL_Event ev;
    while(SDL_PollEvent(&ev))
    {
      switch(ev.type)
      {
      case SDL_EVENT_QUIT: run = false; break;
      case SDL_EVENT_WINDOW_RESIZED:
        fps_cam.set_aspect(float(inst.w()) / float(inst.h()));
        orbit_cam.set_aspect(float(inst.w()) / float(inst.h()));
        break;
      case SDL_EVENT_KEY_DOWN:
        if(ev.key.scancode == SDL_SCANCODE_SPACE)
          paused = !paused;
        else if(ev.key.scancode == SDL_SCANCODE_C)
        {
          use_orbit = !use_orbit;
          active_cam = use_orbit ? static_cast<PerspectiveCamera*>(&orbit_cam) : &fps_cam;
          std::cout << "Camera mode: " << (use_orbit ? "Orbit / Third-Person" : "FPS") << "\n";
        }
        else if(!asset.animations().empty() && ev.key.scancode >= SDL_SCANCODE_1 && ev.key.scancode <= SDL_SCANCODE_9)
        {
          std::size_t idx = std::size_t(ev.key.scancode - SDL_SCANCODE_1);
          if(idx < asset.animations().size() && idx != current_clip)
          {
            current_clip = idx;
            ground.play_animation(current_clip);
            std::cout << "Switched to clip [" << current_clip << "] " << asset.animations()[current_clip].name << "\n";
          }
        }
        break;
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if(ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT)
        {
          mouse_look = true;
          SDL_SetWindowRelativeMouseMode(disp.window(), true);
        }
        break;
      case SDL_EVENT_MOUSE_BUTTON_UP:
        if(ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT)
        {
          mouse_look = false;
          SDL_SetWindowRelativeMouseMode(disp.window(), false);
        }
        break;
      case SDL_EVENT_MOUSE_MOTION:
        if(mouse_look)
        {
          active_cam->add_yaw(ev.motion.xrel * 0.003f);
          active_cam->add_pitch(ev.motion.yrel * 0.003f);

          character.set_euler(M_PI - active_cam->yaw(), 0.0f);
        }
        break;
      case SDL_EVENT_MOUSE_WHEEL:
        if(use_orbit) orbit_cam.add_distance(-ev.wheel.y * 0.35f);
        break;
      }
    }
    if(!run) break;

    const bool* keys = SDL_GetKeyboardState(nullptr);
    float speed = 5.0f * dt;
    mat3 orient = active_cam->get_inv_matrix_orient_only();
    vec3 right = vec3(orient.data[0][0], 0, orient.data[0][2]);
    vec3 forward = vec3(-orient.data[2][0], 0, -orient.data[2][2]);

    if(auto rn = right.norm(); rn != 0.0) right /= rn;
    if(auto fn = forward.norm(); fn != 0.0) forward /= fn;

    vec3 move_delta(0.0f);
    if(keys[SDL_SCANCODE_W]) move_delta += forward * speed;
    if(keys[SDL_SCANCODE_S]) move_delta -= forward * speed;
    if(keys[SDL_SCANCODE_D]) move_delta += right * speed;
    if(keys[SDL_SCANCODE_A]) move_delta -= right * speed;

    if(use_orbit)
    {
      char_pos += move_delta;
      character.set_position(char_pos);
      orbit_cam.set_target(vec3(arm_node.world_matrix * vec4(0, 0, 0, 1)));
    }
    else
      fps_cam.add_position(move_delta);

    if(!paused) scene.update_animations(dt);

    if(inst.render_done() && inst.acquire_next_image())
    {
      auto cmd_buf = cmd_bufs[inst.next_frame()];
      cmd_buf.reset();
      cmd_buf.begin_primary();

      renderer.render_dynamic_shadows(cmd_buf, scene);
      renderer.cull_config().fov_y_rad = active_cam->fov_y();
      renderer.render(cmd_buf, scene, *active_cam, inst.w(), inst.h());

      cmd_buf.end();
      inst.submit_render_present(cmd_buf.cmd_buf());
    }
  }

  inst.wait_renders_done();
  return 0;
}
