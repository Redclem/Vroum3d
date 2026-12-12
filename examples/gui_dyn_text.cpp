

#include "../vroum3d/vroum3d.h"
#include "gui/element.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_oldnames.h>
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

  Label l_left(&b, 4096), l_right(&b, 4096);
  Grid g(&b);


  b.set_root_elem(&g);
  Grid::PositionOptions opts;
  opts.horizontal_position = opts.vertical_position = Grid::PositionOptions::Positionning::Low;
  opts.margin = 4;

  g.add_element(&l_left, 0, 0, opts);

  opts.horizontal_position = Grid::PositionOptions::Positionning::High;
  g.add_element(&l_right, 1, 0, opts);

  b.init();

  bool run(true);

  std::uint64_t frame(0);
  while(run)
  {
    SDL_Event evnt;
    while(SDL_PollEvent(&evnt))
    {
      switch(evnt.type)
      {
      case SDL_EVENT_QUIT: run = false; break;
      case SDL_EVENT_WINDOW_RESIZED: b.arrange(); break;
      }
    }
    if(!run)
      break;

    if(inst.render_done())
    {
      l_left.set_text(std::format("Frame {}", frame));
      l_right.set_text(std::format("Frame {}", frame));
      b.render();
      ++frame;
    }
  }

  return 0;
}
