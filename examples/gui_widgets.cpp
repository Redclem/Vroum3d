#include "../vroum3d/vroum3d.h"
#include "gui/element.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_oldnames.h>
#include <cmath>
#include <format>

using namespace Vroum3d::Core;
using namespace Vroum3d::Gui;

int main(int, char*[])
{
  Display disp;
  DisplayInstance inst(disp);
  PipelineResource pr(inst);

  Base b(inst, pr);
  b.set_default_font("fonts/font.ttf");

  Button btn(&b, 32, "Pause Bars", 3, 4, {0.25f, 0.45f, 0.85f, 1.0f});
  btn.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});

  ProgressBar hp_bar(&b, 64, "HP 100 / 100", 1.0f, ProgressBar::FillDirection::LeftToRight, 2, 4);
  hp_bar.set_fill_color({0.85f, 0.2f, 0.2f, 1.0f});
  hp_bar.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});

  ProgressBar stamina_bar(&b, 64, "Stamina", 0.75f, ProgressBar::FillDirection::RightToLeft, 2, 4);
  stamina_bar.set_fill_color({0.2f, 0.8f, 0.35f, 1.0f});
  stamina_bar.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});

  bool paused = false;
  btn.set_on_click([&]() {
    paused = !paused;
    btn.set_text(paused ? "Resume Bars" : "Pause Bars");
  });

  Slider raw_slider(&b, 0.0f, 1.0f, 0.5f, Slider::Orientation::Horizontal, 2, 4);
  LabeledSlider labeled_slider(&b, 32, "Value: 50", 0.0f, 100.0f, 50.0f, Slider::Orientation::Horizontal, 2, 4);
  labeled_slider.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});
  labeled_slider.set_on_change([&](float val) { labeled_slider.set_text(std::format("Value: {:.0f}", val)); });

  Checkbox cb(&b, true, 2, 4);
  cb.set_on_change([&](bool checked) { paused = !checked; });

  Grid g(&b);
  b.set_root_elem(&g);

  Grid::PositionOptions opts;
  opts.margin = 8;

  g.add_element(&hp_bar, 0, 0, opts);
  g.add_element(&stamina_bar, 1, 0, opts);
  g.add_element(&btn, 0, 1, opts);
  g.add_element(&cb, 1, 1, opts);
  g.add_element(&raw_slider, 0, 2, opts);
  g.add_element(&labeled_slider, 1, 2, opts);

  b.init();

  bool run(true);
  std::uint64_t frame(0);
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
    {
      if(!paused)
      {
        float t = 0.5f + 0.5f * std::sin(float(frame) * 0.0003f);
        hp_bar.set_value(t);
        hp_bar.set_text(std::format("HP {} / 100", int(t * 100.0f)));
        stamina_bar.set_value(1.0f - t);
        ++frame;
      }
      b.render();
    }
  }

  return 0;
}
