// Small helpers around the script loader: the game's functions, keys and controller, the picture, the log.
#pragma once
#include "log.h"
#include "natives.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace game {
bool there();   // the player is in the world
}  // namespace game

namespace util {
double now();
std::string fmt(const char* format, ...);
void log(const char* format, ...);
bool notify(const char* format, ...);   // on screen and in the log
std::vector<std::string> split(const std::string& s, char by);
}  // namespace util

namespace keys {
struct Pad { uint16_t buttons = 0; BYTE leftTrigger = 0, rightTrigger = 0; SHORT lx = 0, ly = 0, rx = 0, ry = 0; };
void frame();
bool down(int vk);
bool pressed(int vk);
int anyPressed();            // a named key that went down this frame, or VK_ESCAPE
void start();                // the loader tells of the keys from now on; once, before the first frame()
bool pad(Pad* out);
}  // namespace keys

namespace screen {
float aspect();
void rect(float x, float y, float w, float h, uint32_t rgba);
void text(const std::string& s, float x, float middle, float size, uint32_t rgba, int align);
}  // namespace screen
