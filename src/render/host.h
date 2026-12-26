// The PC side: Direct3D 12 lists as the layer writes them. Knows what is set on each list, runs the mod's own program in
// place of the game's snow draw, and keeps what the falling flakes need.
#pragma once
#include "shared.h"

#include <cstdint>
#include <string>

namespace host {
enum class Mark : uint32_t { Snow, Cover, End, Ask };
void watchDevices();                  // from now on every new device is noticed; call before the layer makes its own
void lookForDevice();                 // when it was made before anyone watched
void adopt(void* device);             // an ID3D12Device made before
bool seen();                          // a device is known
std::string card();                   // for the log: its name and driver
bool load(std::string* why);          // from a thread of its own
bool ready();
void work();                          // makes programs that were asked for; from the same thread
void track(bool on);                  // follow what lists set: only while snow lies
int provenTable();                    // the card read its camera from this table, -1: not known yet
uint32_t otherTables();               // the card did not read it from these
bool heard();                         // marks of the game's side arrive here
struct Arrived { uint32_t marks, empty, left; };   // snow draws announced; not made by the layer; made, but not as this mod can use them
Arrived arrived();
bool making();                        // the driver is still at work on a program
uint32_t offer(const Seen& seen);     // a number for a mark
void marker(Mark kind, uint32_t number, const float factor[4], float out[4]);   // factor: the game's own, for the draw
uint32_t drawn();                     // snow draws made with our program
const char* refused();                // why the snow draw cannot be ours here, nullptr: nothing found
void timing(bool on);
std::string report();
}  // namespace host
