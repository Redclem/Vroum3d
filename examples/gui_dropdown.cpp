#include "../vroum3d/vroum3d.h"
#include "gui/element.h"

#include <SDL3/SDL_events.h>
#include <format>
#include <iostream>
#include <vector>

using namespace Vroum3d::Core;
using namespace Vroum3d::Gui;

int main(int, char*[])
{
  Display disp;
  DisplayInstance inst(disp);
  PipelineResource pr(inst);

  Base b(inst, pr);
  b.set_default_font("fonts/font.ttf");

  // Top dropdown: character class selection (opens downward)
  Dropdown class_dd(&b, 64, 2, 4);
  for(const char* c: {"Warrior", "Mage", "Rogue", "Ranger", "Paladin", "Necromancer", "Bard", "Monk", "Druid"})
    class_dd.add_item(c);
  class_dd.set_on_select([](std::size_t idx, const std::string &name) { std::cout << "Selected class [" << idx << "]: " << name << '\n'; });

  // Scrollable keybinding list in the middle
  Grid keybind_grid(&b);
  keybind_grid.set_col_weight(0, 1.0f);
  keybind_grid.set_col_weight(1, 0.0f);

  std::vector<std::string> actions = {"Move Forward", "Move Backward", "Strafe Left", "Strafe Right", "Jump",
                                      "Sprint",       "Crouch",        "Interact",    "Inventory",    "Pause"};
  std::vector<std::string> keys = {"W", "S", "A", "D", "Space", "LShift", "LCtrl", "E", "I", "Esc"};

  std::vector<Label> action_labels;
  std::vector<Button> key_buttons;
  action_labels.reserve(actions.size());
  key_buttons.reserve(actions.size());

  Grid::PositionOptions label_opts;
  label_opts.horizontal_position = Grid::PositionOptions::Positionning::Low;
  label_opts.margin = 4;

  Grid::PositionOptions btn_opts;
  btn_opts.margin = 4;

  for(std::size_t i = 0; i < actions.size(); ++i)
  {
    action_labels.emplace_back(&b, actions[i]);
    action_labels.back().set_color({1.0f, 1.0f, 1.0f, 1.0f});
    key_buttons.emplace_back(&b, 16, keys[i], 2, 2, Vroum3d::Math::vec4{0.25f, 0.35f, 0.55f, 1.0f});
    key_buttons.back().set_text_color({1.0f, 1.0f, 1.0f, 1.0f});
    key_buttons.back().set_on_click([&, i]() { std::cout << "Rebind action: " << actions[i] << '\n'; });

    keybind_grid.set_row_weight(std::uint32_t(i), 0.0f);
    keybind_grid.add_element(&action_labels.back(), 0, std::uint32_t(i), label_opts);
    keybind_grid.add_element(&key_buttons.back(), 1, std::uint32_t(i), btn_opts);
  }

  FoldableSection keybind_section(&b, "Keybindings", &keybind_grid, false, 2, 0);

  Grid scroll_content(&b);
  scroll_content.set_col_weight(0, 1.0f);
  scroll_content.set_row_weight(0, 0.0f);
  scroll_content.add_element(&keybind_section, 0, 0);

  ScrollArea keybind_scroll(&b, &scroll_content, 2, 4, 4);

  // Bottom dropdown: resolution (opens upward when near bottom of window)
  Dropdown res_dd(&b, 64, 2, 4);
  for(const char* r: {"1280x720", "1600x900", "1920x1080", "2560x1440", "3840x2160"})
    res_dd.add_item(r);
  res_dd.set_on_select([](std::size_t idx, const std::string &res) { std::cout << "Selected resolution [" << idx << "]: " << res << '\n'; });

  Grid root(&b);
  root.set_row_weight(0, 0.0f);
  root.set_row_weight(1, 1.0f);
  root.set_row_weight(2, 0.0f);

  Grid::PositionOptions root_opts;
  root_opts.margin = 8;
  root.add_element(&class_dd, 0, 0, root_opts);
  root.add_element(&keybind_scroll, 0, 1, root_opts);
  root.add_element(&res_dd, 0, 2, root_opts);

  b.set_root_elem(&root);
  b.init();

  bool run(true);
  while(run)
  {
    SDL_Event evnt;
    while(SDL_PollEvent(&evnt))
    {
      if(evnt.type == SDL_EVENT_QUIT)
      {
        run = false;
        break;
      }
      b.handle_event(evnt);
    }
    if(!run)
      break;

    if(inst.render_done())
      b.render();
  }

  return 0;
}
