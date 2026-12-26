// The small menu: one page and one for the buttons. Drawn with the script loader's text and boxes.
#pragma once
#include "game.h"

namespace menu {
bool open();
void toggle();
void shut();
void tick(double now, const keys::Pad& pad);   // keys, controller, the capture of a new button
void draw(double now);
bool catching();                               // a new button is being asked for
void hint(const std::string& line, double seconds);   // a box at the top for a while
}  // namespace menu
