
#include "../vroum3d/vroum3d.h"
#include "collision/shapes.h"
#include "core/display.hpp"
#include "core/instance.h"
#include "core/instance_info.hpp"
#include "core/pipeline.h"
#include "gui/element.h"
#include "math/camera.hpp"
#include "pbr/gltf_pipeline.hpp"
#include "pbr/model_asset.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_scancode.h>
#include <chrono>
#include <deque>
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
  GameGui(DisplayInstance &di, PipelineResource &pr) :
    Base(di, pr), m_grid(this), m_left_grid(this), m_right_grid(this), m_bodyparts_grid(this), m_morphs_grid(this),
    m_left_area(this, &m_left_grid, 2, 8, 6), m_right_area(this, &m_right_grid, 2, 8, 6), m_name_label(this, "Name"),
    m_name_entry(this, 64, "Adventurer", TextEntry::TextAlign::Left), m_preset_label(this, "Presets"), m_preset_dropdown(this, 64),
    m_bodyparts_section(this, "Body Parts", &m_bodyparts_grid, false), m_feet_label(this, "Feet"), m_feet_dropdown(this, 64),
    m_morphs_section(this, "Morphs", &m_morphs_grid, false), m_morph_slider(this, 64, "Masculinity / Feminity", 0.0f, 1.0f, 0.5f)
  {
    set_default_font("fonts/font.ttf");

    Grid::PositionOptions left_label_opts;
    left_label_opts.horizontal_position = Grid::PositionOptions::Positionning::Low;
    left_label_opts.margin = 4;

    Grid::PositionOptions widget_opts;
    widget_opts.margin = 4;

    // Left panel: Name text entry + Presets dropdown
    m_name_label.set_color({1.0f, 1.0f, 1.0f, 1.0f});
    m_preset_label.set_color({1.0f, 1.0f, 1.0f, 1.0f});

    for(const char* preset: {"Default", "Warrior", "Mage", "Ranger"}) m_preset_dropdown.add_item(preset);

    m_left_grid.set_col_weight(0, 1.0f);
    m_left_grid.set_row_weight(0, 0.0f);
    m_left_grid.set_row_weight(1, 0.0f);
    m_left_grid.set_row_weight(2, 0.0f);
    m_left_grid.set_row_weight(3, 0.0f);
    m_left_grid.add_element(&m_name_label, 0, 0, left_label_opts);
    m_left_grid.add_element(&m_name_entry, 0, 1, widget_opts);
    m_left_grid.add_element(&m_preset_label, 0, 2, left_label_opts);
    m_left_grid.add_element(&m_preset_dropdown, 0, 3, widget_opts);

    // Right panel: Body Parts + Morphs foldable sections
    m_feet_label.set_color({1.0f, 1.0f, 1.0f, 1.0f});

    m_feet_dropdown.add_item("Plantigrade");
    m_feet_dropdown.add_item("Digitigrade");

    m_bodyparts_grid.set_col_weight(0, 1.0f);
    m_bodyparts_grid.set_row_weight(0, 0.0f);
    m_bodyparts_grid.set_row_weight(1, 0.0f);
    m_bodyparts_grid.add_element(&m_feet_label, 0, 0, left_label_opts);
    m_bodyparts_grid.add_element(&m_feet_dropdown, 0, 1, widget_opts);

    m_morph_slider.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});

    m_morphs_grid.set_col_weight(0, 1.0f);
    m_morphs_grid.set_row_weight(0, 0.0f);
    m_morphs_grid.add_element(&m_morph_slider, 0, 0, widget_opts);
    m_next_morph_row = 1;

    m_right_grid.set_col_weight(0, 1.0f);
    m_right_grid.set_row_weight(0, 0.0f);
    m_right_grid.set_row_weight(1, 0.0f);
    m_right_grid.add_element(&m_bodyparts_section, 0, 0, widget_opts);
    m_right_grid.add_element(&m_morphs_section, 0, 1, widget_opts);

    m_left_area.set_bg_color({0.1f, 0.1f, 0.1f, 0.75f});
    m_right_area.set_bg_color({0.1f, 0.1f, 0.1f, 0.75f});

    m_grid.set_col_weight(0, 0.0f);
    m_grid.set_col_weight(1, 1.0f);
    m_grid.set_col_weight(2, 0.0f);
    m_grid.add_element(&m_left_area, 0, 0);
    m_grid.add_element(&m_right_area, 2, 0);

    set_root_elem(&m_grid);
  }

  void add_slider(const auto &str, auto &&cb)
  {
    Grid::PositionOptions widget_opts;
    widget_opts.margin = 4;

    auto &sld = m_sld.emplace_back(this, str);
    sld.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});
    sld.set_on_change(cb);
    m_morphs_grid.set_row_weight(m_next_morph_row, 0.0f);
    m_morphs_grid.add_element(&sld, 0, m_next_morph_row, widget_opts);

    m_next_morph_row++;
  }

private:
  Grid m_grid;
  Grid m_left_grid, m_right_grid;
  Grid m_bodyparts_grid, m_morphs_grid;
  ScrollArea m_left_area, m_right_area;

  Label m_name_label;
  TextEntry m_name_entry;
  Label m_preset_label;
  Dropdown m_preset_dropdown;

  FoldableSection m_bodyparts_section;
  Label m_feet_label;
  Dropdown m_feet_dropdown;

  FoldableSection m_morphs_section;
  LabeledSlider m_morph_slider;
  std::deque<LabeledSlider> m_sld;

  uint32_t m_next_morph_row;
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

    asset = ModelAsset::load(*this, model_path);

    InstantiateOptions opts = {};
    opts.apply_parent_transforms = true;
    opts.recursive = true;
    ground = scene.instantiate_node(asset, "Ground", {}, opts);
    player = scene.instantiate_node(asset, "Character", {}, opts);

    armature = scene.instantiate_node(asset, "Armature", {}, opts);

    armature.attach_to(player);

    add_slider("Morph 0", [&](auto val) { player.set_morph_weight(0, val); });

    GameGui::init();
  }

  int run();

private:
  const bool* keys;

  SceneObject ground, player, armature;
  PbrScene scene;

  ModelAsset asset;
  ThirdPersonCamera orbit_cam;
};

int Game::run()
{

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

  auto &head_node = scene.node(armature.find_node("Trunk.L"));

  orbit_cam = ThirdPersonCamera(vec3(head_node.world_matrix * vec4(0, 0, 0, 1)), 0, 0, 0);

  orbit_cam = {0.0f, 2.0f, {}, 0.0f, 0.0f, PerspectiveCamera::c_default_fov_x, 0.1f, 500.0f, float(w()) / float(h())};

  CommandPool pool(*this, graphic_queue_index(), VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT);
  CommandBufferVector cmd_bufs(*this, pool, c_frames_in_flight);

  auto prev_time = std::chrono::steady_clock::now();
  bool run = true;

  while(run)
  {
    auto now = std::chrono::steady_clock::now();
    prev_time = now;

    if(resized()) arrange();

    SDL_Event ev;
    while(SDL_PollEvent(&ev))
    {
      if(!handle_event(ev)) switch(ev.type)
        {
        case SDL_EVENT_QUIT: run = false; break;
        case SDL_EVENT_WINDOW_RESIZED: orbit_cam.set_aspect(float(w()) / float(h())); break;
        case SDL_EVENT_MOUSE_WHEEL: orbit_cam.add_distance(-ev.wheel.y * 0.35f); break;
        }
    }
    if(!run) break;

    orbit_cam.set_target(vec3(head_node.world_matrix * vec4(0, 0, 0, 1)));


    if(render_done() && acquire_next_image())
    {
      upload_buffers();

      auto cmd_buf = cmd_bufs[next_frame()];
      cmd_buf.reset();
      cmd_buf.begin_primary();

      renderer.render_dynamic_shadows(cmd_buf, scene);
      renderer.render(cmd_buf, scene, orbit_cam, w(), h(), 0, false);
      record_draws(cmd_buf);

      cmd_buf.end_rendering(*this);

      cmd_buf.end();
      submit_render_present(cmd_buf.cmd_buf());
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
