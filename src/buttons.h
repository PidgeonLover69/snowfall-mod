// Names of keys and controller buttons, and which of them may open the menu.
#pragma once
#include <string>
#include <vector>

namespace buttons {
enum class Fit { Fine, Shared, No };
std::string keyName(int vk);              // "" when this mod has no name for it
int keyFrom(const std::string& name);     // 0 none, -1 unknown
std::string padName(int mask);            // "View + Down"
int padFrom(const std::string& name);     // 0 none, -1 unknown
const std::vector<int>& keys();           // all keys with a name
Fit keyFits(int vk, std::string* why);    // Shared: works, but others use it too
Fit padFits(int mask, std::string* why);
constexpr int kPlayPad = 0xF200;          // A, B, X, Y and RB
}  // namespace buttons
