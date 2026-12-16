#include "../vroum3d/vroum3d.h"
#include "gui/element.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>

using namespace Vroum3d::Core;
using namespace Vroum3d::Gui;

int main(int, char*[])
{
  Display disp;
  DisplayInstance inst(disp);
  PipelineResource pr(inst);

  Base b(inst, pr);
  b.set_default_font("fonts/font.ttf");

  // Layer 0: In-game HUD + toggleable dialogue panel
  ProgressBar hp_bar(&b, 32, "HP 85 / 100", 0.85f, ProgressBar::FillDirection::LeftToRight, 2, 4);
  hp_bar.set_fill_color({0.85f, 0.2f, 0.2f, 1.0f});
  hp_bar.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});

  DialogueBox dialogue(&b, 512, "Merchant: Welcome, traveler!\nPress Toggle Dialogue to hide or show this box.",
                       DialogueBox::HorizontalAlign::Left, DialogueBox::VerticalAlign::Top, 2, 4);
  dialogue.hide();

  Button toggle_dlg_btn(&b, "Toggle Dialogue", 2, 4, {0.25f, 0.55f, 0.85f, 1.0f});
  toggle_dlg_btn.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});
  toggle_dlg_btn.set_on_click([&]() { dialogue.toggle(); });

  Button pause_btn(&b, "Pause", 2, 4, {0.5f, 0.35f, 0.35f, 1.0f});
  pause_btn.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});

  Spacer mid_spacer(&b);

  Grid hud_grid(&b);
  hud_grid.set_row_weight(0, 0.0f);
  hud_grid.set_row_weight(1, 1.0f);
  hud_grid.set_row_weight(2, 0.0f);
  hud_grid.set_col_weight(0, 1.0f);
  hud_grid.set_col_weight(1, 0.0f);
  hud_grid.set_col_weight(2, 0.0f);

  Grid::PositionOptions opts;
  opts.margin = 8;
  hud_grid.add_element(&hp_bar, 0, 0, opts);
  hud_grid.add_element(&toggle_dlg_btn, 1, 0, opts);
  hud_grid.add_element(&pause_btn, 2, 0, opts);
  hud_grid.add_element(&mid_spacer, 0, 1);

  Grid::PositionOptions dlg_opts = opts;
  dlg_opts.col_span = 3;
  hud_grid.add_element(&dialogue, 0, 2, dlg_opts);

  // Layer 1: Pause menu (superimposed, blocks input to Layer 0 while visible)
  Button resume_btn(&b, "Resume Game", 3, 8, {0.2f, 0.65f, 0.35f, 1.0f});
  resume_btn.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});

  Grid pause_grid(&b);
  Grid::PositionOptions center_opts;
  center_opts.horizontal_position = Grid::PositionOptions::Positionning::Centered;
  center_opts.vertical_position = Grid::PositionOptions::Positionning::Centered;
  center_opts.margin = 16;
  pause_grid.add_element(&resume_btn, 0, 0, center_opts);
  pause_grid.hide();

  pause_btn.set_on_click([&]() { pause_grid.show(); });
  resume_btn.set_on_click([&]() { pause_grid.hide(); });

  b.add_layer(&hud_grid, false);
  b.add_layer(&pause_grid, true);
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
      if(evnt.type == SDL_EVENT_KEY_DOWN && evnt.key.key == SDLK_ESCAPE)
      {
        pause_grid.toggle();
        continue;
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
