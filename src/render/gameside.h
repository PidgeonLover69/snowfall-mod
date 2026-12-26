// The game's side: its command lists as it calls them on the PC layer. Finds the game's snow draw by what it has bound and
// leaves marks around it, which host.cpp meets when the layer writes the same draw into a PC list.
#pragma once
#include <cstdint>
#include <string>

namespace gameside {
enum class Standing { Waiting, Watching, Unknown, Late };
void watch(uint8_t* image, uint32_t build);   // puts itself before the game's device call; again until it is not Waiting
void lookForDevice();                         // the scripts run and it is still Waiting: the game has its device already
Standing standing();
bool understood();                            // the layer's records read as expected
void set(bool on);
uint32_t asked();                             // questions sent along with the game's draws, whether the PC side hears them
uint32_t found();                             // the game's snow draws
bool supported(const uint8_t* image, uint32_t build);
uint32_t planes();                            // pictures handed over for the screen: 2 when the interface comes as one of its own
std::string report();
void adopt(void* device);                     // tests: a device of the console kind
}  // namespace gameside
