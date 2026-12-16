#include "../vroum3d/vroum3d.h"
#include "gui/element.h"

#include <SDL3/SDL_events.h>
#include <iostream>

using namespace Vroum3d::Core;
using namespace Vroum3d::Gui;

int main(int, char*[])
{
  Display disp;
  DisplayInstance inst(disp);
  PipelineResource pr(inst);

  Base b(inst, pr);
  b.set_default_font("fonts/font.ttf");

  TextEntry entry_left(&b, 128, "Type here (left)", TextEntry::TextAlign::Left, 2, 4);
  TextEntry entry_center(&b, 128, "Centered", TextEntry::TextAlign::Centered, 2, 4);

  DialogueBox dialogue(&b, 1024, "Dialogue log:\nType in the entries above and click Send or press Enter.",
                       DialogueBox::HorizontalAlign::Left, DialogueBox::VerticalAlign::Top, 2, 4);

  Button send_btn(&b, "Send to stdout", 2, 4, {0.25f, 0.55f, 0.85f, 1.0f});
  send_btn.set_text_color({1.0f, 1.0f, 1.0f, 1.0f});

  auto print_entries = [&]() {
    std::cout << "Left: \"" << entry_left.text() << "\" | Centered: \"" << entry_center.text() << "\"\n";
    dialogue.set_text(dialogue.text() + "\n> " + entry_left.text() + " | " + entry_center.text());
  };

  send_btn.set_on_click(print_entries);
  entry_left.set_on_submit([&](const std::string &t) {
    std::cout << "Submitted (left): " << t << '\n';
    dialogue.set_text(dialogue.text() + "\n[Left] " + t);
  });
  entry_center.set_on_submit([&](const std::string &t) {
    std::cout << "Submitted (centered): " << t << '\n';
    dialogue.set_text(dialogue.text() + "\n[Center] " + t);
  });

  Grid g(&b);
  b.set_root_elem(&g);

  Grid::PositionOptions opts;
  opts.margin = 8;

  g.add_element(&entry_left, 0, 0, opts);
  g.add_element(&entry_center, 0, 1, opts);
  g.add_element(&send_btn, 0, 2, opts);
  g.add_element(&dialogue, 0, 3, opts);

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
