// Starts the drawing part and says whether it works here.
#pragma once
#include <string>

namespace drawing {
void start(void* image, unsigned build);   // from the loader's thread, before the layer makes its devices
void want();                               // the world is there: programs and memory may be made now
const char* why();                         // nullptr, or one sentence why the snow stays off
const char* whyNoFlakes();
bool loading();
void set(bool on);                         // snow lies or is about to
unsigned drawn();                          // snow draws made with our program
unsigned found();                          // snow draws the game asked for
bool heard();                              // the PC side hears the game's side: before that no snow is switched on
unsigned asked();
bool making();
struct Arrived { unsigned marks, empty, left; };
Arrived arrived();                         // of the snow draws the game asked for, on the PC side
std::string said();
}  // namespace drawing
