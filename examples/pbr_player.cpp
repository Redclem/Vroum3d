#include "../vroum3d/vroum3d.h"
#include "collision/collision_world.h"
#include "collision/shapes.h"
#include "core/display.hpp"
#include "core/instance.h"
#include "core/instance_info.hpp"
#include "core/pipeline.h"
#include "gui/element.h"
#include "pbr/gltf_pipeline.hpp"
#include "pbr/model_asset.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_scancode.h>
#include <chrono>
#include <iostream>
#include <vector>
#include <vulkan/vulkan_core.h>

using namespace Vroum3d::Core;
using namespace Vroum3d::Math;
using namespace Vroum3d::Pbr;
using namespace Vroum3d::Collision;
using namespace Vroum3d::Gui;

class GameGui : public Base {
public:
  GameGui(DisplayInstance &di, PipelineResource &pr) : Base(di, pr), m_grid(this), m_top_indicator(this), m_dialogue_box(this), m_health_bar(this), m_stamina_bar(this)
  {
    set_default_font("fonts/font.ttf");

    m_grid.add_element(&m_health_bar, 0, 0);
    m_health_bar.set_text("Health : 100 / 100");
    m_health_bar.set_fill_color(vec4(1.0, 0.0, 0.0, 1.0));

    m_grid.add_element(&m_stamina_bar, 1, 0);
    m_stamina_bar.set_text("Stamina : 100 / 100");
    m_stamina_bar.set_fill_color(vec4(0.0, 1.0, 0.0, 1.0));

    m_dialogue_box.set_text("Hey there!");

    Grid::PositionOptions opts;
    opts.col_span = 4;
    m_grid.add_element(&m_dialogue_box, 0, 3, opts);

    m_grid.set_col_weight(0, 0.0f);
    m_grid.set_col_weight(1, 0.0f);
    m_grid.set_col_weight(2, 1.0f);
    m_grid.set_col_weight(3, 0.0f);
    m_grid.set_row_weight(0, 0.0f);
    m_grid.set_row_weight(1, 0.0f);
    m_grid.set_row_weight(2, 1.0f);

    m_top_indicator.set_text("NPC hit\nPress E to talk");
    m_top_indicator.set_horizontal_align(TextArea::HorizontalAlign::Centered);
    m_top_indicator.set_vertical_align(TextArea::VerticalAlign::Centered);
    m_grid.add_element(&m_top_indicator, 3, 0);
    set_root_elem(&m_grid);

    init();
  }

  void enable_dialogue_tip(bool enabled) { m_top_indicator.set_visible(enabled); }

  void enable_dialogue(bool enabled) { m_dialogue_box.set_visible(enabled); }

private:
  Grid m_grid;
  TextArea m_top_indicator, m_dialogue_box;
  ProgressBar m_health_bar, m_stamina_bar;
};

class Game : public Display,
             DisplayInstance,
             PipelineResource,
             GameGui {

public:
  Game(int argc, char** argv) :
    Display("Vroum3d PBR Player", 1280, 720), DisplayInstance(display(), Vroum3d::Pbr::InstanceInfo<>()), PipelineResource(static_cast<DisplayInstance &>(*this)),
    GameGui(*this, *this)
  {
    const char* model_path = argc > 1 ? argv[1] : "models/animated.gltf";

    keys = SDL_GetKeyboardState(nullptr);

    last_tick = physics_clock_t::now();

    asset = ModelAsset::load(*this, model_path);

    InstantiateOptions opts = {};
    opts.apply_parent_transforms = true;
    opts.recursive = true;
    ground = scene.instantiate_node(asset, "Ground", {}, opts);
    player = scene.instantiate_node(asset, "Character", {}, opts);
    NPC = scene.instantiate_node(asset, "Character", {}, opts);
    NPC.set_position(vec3(0.0, 0.0, -8.0));

    for(auto inst_idx: ground.mesh_instances())
    {
      auto &mi = scene.mesh_instance(inst_idx);
      auto aabb = mi.asset->meshes()[mi.mesh_index].aabb;
      aabb.offset(ground.world_position());
      col_world.add(aabb, 1);
    }

    {
      auto &mi = scene.mesh_instance(NPC.mesh_instances()[0]);
      auto aabb = mi.asset->meshes()[mi.mesh_index].aabb;
      aabb.offset(NPC.world_position());
      npc_id = col_world.add(aabb, 4);
    }
    {
      auto &mi = scene.mesh_instance(player.mesh_instances()[0]);
      auto aabb = mi.asset->meshes()[mi.mesh_index].aabb;
      player_col_id = col_world.add(aabb.offset(player_pos), 2);
    }

    enable_dialogue_tip(false);
    enable_dialogue(false);

    armature = scene.instantiate_node(asset, "Armature", {}, opts);

    armature.attach_to(player);
  }

  int run();

  void try_jump()
  {
    if(player_state == PlayerState::WALKING)
    {
      player_state = PlayerState::IN_AIR;
      player_speed += vec3(0.0, 5.0, 0.0);
    }
  }

  void physics_tick()
  {
    auto now = physics_clock_t::now();

    float dt = float(std::chrono::duration_cast<std::chrono::microseconds>(now - last_tick).count()) / 1e6;

    mat3 orient = active_cam->get_inv_matrix_orient_only();
    vec3 right = vec3(orient.data[0][0], 0, orient.data[0][2]);
    vec3 forward = vec3(-orient.data[2][0], 0, -orient.data[2][2]);

    vec3 tick_speed(0.0f);

    if(player_state == PlayerState::WALKING)
    {
      float speed = 5.0f;
      if(keys[SDL_SCANCODE_W])
        tick_speed += forward * speed;
      if(keys[SDL_SCANCODE_S])
        tick_speed -= forward * speed;
      if(keys[SDL_SCANCODE_D])
        tick_speed += right * speed;
      if(keys[SDL_SCANCODE_A])
        tick_speed -= right * speed;
    }

    if(auto rn = right.norm(); rn != 0.0)
      right /= rn;
    if(auto fn = forward.norm(); fn != 0.0)
      forward /= fn;

    constexpr vec3 g = vec3(0, -10, 0);

    if(player_state == PlayerState::IN_AIR)
    {
      player_speed += g * dt;
    }

    tick_speed += player_speed;

    MoveResult mr = col_world.move_and_slide(player_col_id, tick_speed, dt, 1);

    if(mr.on_floor)
      player_state = PlayerState::WALKING;

    player_pos += mr.displacement;

    last_tick = now;

    player.set_position(player_pos);

    auto ray = active_cam->center_ray();

    if(use_orbit)
      ray.origin += orbit_cam.distance() * ray.direction;

    npc_hit = col_world.raycast(ray, 1000.0f, 4);

    if(npc_hit.hit && npc_hit.distance <= 2.0f)
    {
      std::cout << "Hit" << std::endl;
      if(player_state == PlayerState::WALKING)
        enable_dialogue_tip(true);
    }
    else
    {
      std::cout << "No hit" << std::endl;
      enable_dialogue_tip(false);
    }
  }

private:
  enum class PlayerState
  {
    WALKING,
    IN_AIR,
    TALKING
  } player_state = PlayerState::WALKING;

  const bool* keys;

  vec3 player_speed = {0}, player_pos = {0};
  SceneObject ground, player, NPC, armature;
  CollisionWorld col_world;
  PbrScene scene;
  PerspectiveCamera* active_cam;

  using physics_clock_t = std::chrono::high_resolution_clock;

  physics_clock_t::time_point last_tick;

  ColliderId npc_id, player_col_id;
  RayHit npc_hit;

  ModelAsset asset;
  ThirdPersonCamera orbit_cam;
  PerspectiveCamera fps_cam;

  bool use_orbit = true;
};

int Game::run()
{
  int arm_node_id = armature.find_node("Arm.R");
  if(arm_node_id == -1)
  {
    std::cout << "Arm not found\n";
    return 1;
  }

  const auto &arm_node = scene.node(arm_node_id);

  if(!ground || !player)
  {
    std::cout << "Could not load mesh\n";
    return 1;
  }

  PbrRenderer renderer(*this, *this);
  if(asset.lights().empty())
    renderer.set_lights(ShadowMapManager::default_lights(), vec3(0.08f));
  else
    renderer.set_lights(asset.lights(), vec3(0.08f));

  uint32_t max_pairs = std::max(1024u, scene.total_cluster_pairs());
  uint32_t max_insts = std::max(256u, scene.total_primitive_instances());
  uint32_t max_lights = std::max(16u, uint32_t(asset.lights().size()));
  renderer.init(asset, max_insts, max_pairs, max_lights);

  fps_cam = !asset.cameras().empty() ? asset.cameras()[0].to_camera(float(w()) / float(h()))
                                     : PerspectiveCamera(vec3(0.0f, 1.5f, 4.0f), 0.0f, 0.0f, PerspectiveCamera::c_default_fov_x, 0.1f, 500.0f, float(w()) / float(h()));
  const auto &aabb = asset.aabb();
  const bool aabb_valid = aabb.min.x <= aabb.max.x;
  vec3 model_center = aabb_valid ? (aabb.min + aabb.max) * 0.5f : vec3(0.0f, 1.0f, 0.0f);
  float model_radius = aabb_valid ? std::max(1.0f, (aabb.max - aabb.min).norm() * 0.75f) : 4.0f;
  orbit_cam = {model_center, model_radius, {}, 0.0f, -0.2f, PerspectiveCamera::c_default_fov_x, 0.1f, 500.0f, float(w()) / float(h())};
  active_cam = &orbit_cam;

  CommandPool pool(*this, graphic_queue_index(), VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT);
  CommandBufferVector cmd_bufs(*this, pool, c_frames_in_flight);

  auto prev_time = std::chrono::steady_clock::now();
  bool run = true;
  bool mouse_look = false;

  while(run)
  {
    auto now = std::chrono::steady_clock::now();
    prev_time = now;

    SDL_Event ev;
    while(SDL_PollEvent(&ev))
    {
      if(!handle_event(ev))
        switch(ev.type)
        {
        case SDL_EVENT_QUIT: run = false; break;
        case SDL_EVENT_WINDOW_RESIZED:
          fps_cam.set_aspect(float(w()) / float(h()));
          orbit_cam.set_aspect(float(w()) / float(h()));
          break;
        case SDL_EVENT_KEY_DOWN:
          if(ev.key.scancode == SDL_SCANCODE_SPACE)
            try_jump();
          else if(ev.key.scancode == SDL_SCANCODE_C)
          {
            use_orbit = !use_orbit;
            active_cam = use_orbit ? static_cast<PerspectiveCamera*>(&orbit_cam) : &fps_cam;
            std::cout << "Camera mode: " << (use_orbit ? "Orbit / Third-Person" : "FPS") << "\n";
          }
          else if(ev.key.scancode == SDL_SCANCODE_E)
          {
            if(player_state == PlayerState::WALKING && npc_hit.hit)
            {
              player_state = PlayerState::TALKING;
              enable_dialogue(true);
              enable_dialogue_tip(false);
            }
          }
          else if(ev.key.scancode == SDL_SCANCODE_ESCAPE)
          {
            if(player_state == PlayerState::TALKING)
            {
              player_state = PlayerState::WALKING;
              enable_dialogue(false);
            }
          }
          break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
          if(ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT)
          {
            mouse_look = true;
            SDL_SetWindowRelativeMouseMode(Display::window(), true);
          }
          break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
          if(ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT)
          {
            mouse_look = false;
            SDL_SetWindowRelativeMouseMode(Display::window(), false);
          }
          break;
        case SDL_EVENT_MOUSE_MOTION:
          if(mouse_look)
          {
            active_cam->add_yaw(ev.motion.xrel * 0.003f);
            active_cam->add_pitch(ev.motion.yrel * 0.003f);

            if(use_orbit)
            {
              player.set_euler(M_PI - active_cam->yaw(), 0.0f);

              auto ray = active_cam->center_ray();

              ray.direction = -ray.direction;

              auto col = col_world.raycast(ray, 1000.0f, 1);
              if(col.hit)
                orbit_cam.set_distance(std::min(col.distance, orbit_cam.distance()));
            }
          }
          break;
        case SDL_EVENT_MOUSE_WHEEL:
          if(use_orbit)
            orbit_cam.add_distance(-ev.wheel.y * 0.35f);
          break;
        }
    }
    if(!run)
      break;

    physics_tick();

    if(use_orbit)
    {
      orbit_cam.set_target(vec3(arm_node.world_matrix * vec4(0, 0, 0, 1)));
    }

    if(render_done() && acquire_next_image())
    {
      upload_buffers();

      auto cmd_buf = cmd_bufs[next_frame()];
      cmd_buf.reset();
      cmd_buf.begin_primary();

      renderer.render_dynamic_shadows(cmd_buf, scene);
      renderer.render(cmd_buf, scene, *active_cam, w(), h(), 0, false);
      record_draws(cmd_buf);

      cmd_buf.end_rendering(*this);

      cmd_buf.end();
      submit_render_present(cmd_buf.cmd_buf());

      physics_tick();
    }
  }

  wait_renders_done();
  return 0;
}

int main(int argc, char* argv[])
{
  Game gm(argc, argv);
  return gm.run();
}
