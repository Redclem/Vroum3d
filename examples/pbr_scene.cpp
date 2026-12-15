#include "../vroum3d/vroum3d.h"
#include "pbr/gltf_pipeline.hpp"

#include <SDL3/SDL.h>
#include <chrono>
#include <iostream>

using namespace Vroum3d::Core;
using namespace Vroum3d::Math;
using namespace Vroum3d::Pbr;

int main(int argc, char* argv[])
{
  const char* model_path = argc > 1 ? argv[1] : "models/scene.gltf";

  Display disp("Vroum3d PBR Cluster Scene", 1280, 720);
  DisplayInstance inst(disp, Vroum3d::Pbr::InstanceInfo<>());
  PipelineResource pr(inst);

  ModelAsset asset = ModelAsset::load(inst, model_path);

  PbrScene scene;
  scene.instantiate_model(asset);

  PbrRenderer renderer(inst, pr);
  if(asset.lights().empty())
    renderer.set_lights(ShadowMapManager::default_lights(), vec3(0.08f));
  else
    renderer.set_lights(asset.lights(), vec3(0.08f));

  uint32_t max_pairs = std::max(1024u, scene.total_cluster_pairs());
  uint32_t max_insts = std::max(256u, scene.total_primitive_instances());
  uint32_t max_lights = std::max(16u, uint32_t(asset.lights().size()));
  renderer.init(asset, max_insts, max_pairs, max_lights);
  renderer.bake_static_shadows(scene);

  PerspectiveCamera cam = !asset.cameras().empty()
                            ? asset.cameras()[0].to_camera(float(inst.w()) / float(inst.h()))
                            : PerspectiveCamera(vec3(0.0f, 1.5f, 4.0f), 0.0f, 0.0f, PerspectiveCamera::c_default_fov_x, 0.1f, 500.0f,
                                                float(inst.w()) / float(inst.h()));

  CommandPool pool(inst, inst.graphic_queue_index(), VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT);
  CommandBufferVector cmd_bufs(inst, pool, DisplayInstance::c_frames_in_flight);

  auto prev_time = std::chrono::steady_clock::now();
  bool run = true;
  bool mouse_look = false;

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
      case SDL_EVENT_WINDOW_RESIZED: cam.set_aspect(float(inst.w()) / float(inst.h())); break;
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
          cam.add_yaw(ev.motion.xrel * 0.003f);
          cam.add_pitch(-ev.motion.yrel * 0.003f);
        }
        break;
      }
    }
    if(!run)
      break;

    const bool* keys = SDL_GetKeyboardState(nullptr);
    float speed = 5.0f * dt;
    mat3 orient = cam.get_inv_matrix_orient_only();
    vec3 right = vec3(orient.data[0][0], orient.data[0][1], orient.data[0][2]);
    vec3 forward = vec3(-orient.data[2][0], -orient.data[2][1], -orient.data[2][2]);
    if(keys[SDL_SCANCODE_W])
      cam.add_position(forward * speed);
    if(keys[SDL_SCANCODE_S])
      cam.add_position(-forward * speed);
    if(keys[SDL_SCANCODE_D])
      cam.add_position(right * speed);
    if(keys[SDL_SCANCODE_A])
      cam.add_position(-right * speed);

    if(inst.render_done() && inst.acquire_next_image())
    {
      auto cmd_buf = cmd_bufs[inst.next_frame()];
      cmd_buf.reset();
      cmd_buf.begin_primary();

      renderer.cull_config().fov_y_rad = cam.fov_y();
      renderer.render(cmd_buf, scene, cam, inst.w(), inst.h());

      cmd_buf.end();
      inst.submit_render_present(cmd_buf.cmd_buf());
    }
  }

  inst.wait_renders_done();
  return 0;
}
