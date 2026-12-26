// Snowfall.ini beside the plugin's other files. Written with comments when it is missing, read again when it is saved,
// changed line by line when the menu changes something.
#pragma once
#include <cstdint>
#include <string>

namespace settings {
struct Values {
    int menuKey = 0x22;                    // Page Down
    int menuPad = 0x0104;                  // LB + D-pad left
    bool snow = true;
    float amount = 100, seconds = 20;
    bool sky = true;
    int flakes = 1;
    float rate = 100, size = 100;
    bool measure = false;
};
extern Values now;
extern bool firstStart;      // there was no file yet
std::wstring folder();       // ...\Snowfall\ with the backslash
void look(double t);         // reads the file when it is new
void touch();                // something in now was changed by the menu: it is saved a second later
void save();
std::string trouble();       // what the file says that cannot be used, once; empty when all is well
}  // namespace settings
