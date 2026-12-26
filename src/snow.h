// The game's own snow: its level, the snow draw it never asks for, the overcast sky and what falls. Everything here runs on
// the game's thread through four hooks; the script tick only says what is wanted.
#pragma once
#include <cstdint>
#include <string>

namespace snow {
enum class Flakes : int { None, ByAmount, Light, Heavy, Blizzard };
struct Wish {
    bool waits = false;         // nothing is drawn yet: only a breath of snow until it is
    bool on = false;
    float amount = 1;        // 0 to 1
    float seconds = 20;      // from bare ground to full snow
    Flakes flakes = Flakes::ByAmount;
    float rate = 1, size = 1;
    bool sky = true;
};
struct Fall {                // what falls, for the picture
    float share = 0;         // of the full number of flakes
    float metres[2] = {}, speed[2] = {}, wind[2] = {};
    bool roofs = false;      // the game's picture from above is there: place * scale + offset
    float scale[3] = {}, offset[3] = {};
};
enum class Standing { Unchecked, Fine, OtherGame, OtherSnow, Refused };
Standing check(uint8_t* image, uint32_t build);   // compares code only, writes nothing
bool start();                                     // places the hooks; after check said Fine
void want(const Wish& w);
void stop();                                      // the snow goes at once and stays away
float cover();                                    // how much lies now
bool lies();                                      // something of ours is still set in the game
bool falls(Fall* out);                            // false: nothing falls
std::string report();
}  // namespace snow
