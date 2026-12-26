#include "buttons.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace buttons {
namespace {
struct Name { int code; const char* name; };
const Name kKeys[] = {
    {VK_F1, "F1"}, {VK_F2, "F2"}, {VK_F3, "F3"}, {VK_F4, "F4"}, {VK_F5, "F5"}, {VK_F6, "F6"}, {VK_F7, "F7"}, {VK_F8, "F8"}, {VK_F9, "F9"}, {VK_F10, "F10"}, {VK_F11, "F11"}, {VK_F12, "F12"},
    {VK_F13, "F13"}, {VK_F14, "F14"}, {VK_F15, "F15"}, {VK_F16, "F16"}, {VK_F17, "F17"}, {VK_F18, "F18"}, {VK_F19, "F19"}, {VK_F20, "F20"}, {VK_F21, "F21"}, {VK_F22, "F22"}, {VK_F23, "F23"}, {VK_F24, "F24"},
    {VK_INSERT, "Insert"}, {VK_DELETE, "Delete"}, {VK_HOME, "Home"}, {VK_END, "End"}, {VK_PRIOR, "Page Up"}, {VK_NEXT, "Page Down"}, {VK_PAUSE, "Pause"}, {VK_SCROLL, "Scroll Lock"},
    {VK_TAB, "Tab"}, {VK_CAPITAL, "Caps Lock"}, {VK_SPACE, "Space"}, {VK_SHIFT, "Shift"}, {VK_CONTROL, "Ctrl"}, {VK_MENU, "Alt"}, {VK_RETURN, "Enter"}, {VK_BACK, "Backspace"},
    {VK_UP, "Arrow Up"}, {VK_DOWN, "Arrow Down"}, {VK_LEFT, "Arrow Left"}, {VK_RIGHT, "Arrow Right"},
    {VK_NUMPAD0, "Num 0"}, {VK_NUMPAD1, "Num 1"}, {VK_NUMPAD2, "Num 2"}, {VK_NUMPAD3, "Num 3"}, {VK_NUMPAD4, "Num 4"}, {VK_NUMPAD5, "Num 5"}, {VK_NUMPAD6, "Num 6"}, {VK_NUMPAD7, "Num 7"}, {VK_NUMPAD8, "Num 8"}, {VK_NUMPAD9, "Num 9"},
    {VK_MULTIPLY, "Num *"}, {VK_DIVIDE, "Num /"}, {VK_SUBTRACT, "Num -"}, {VK_ADD, "Num +"}, {VK_DECIMAL, "Num ."}, {VK_XBUTTON1, "Mouse 4"}, {VK_XBUTTON2, "Mouse 5"},
    {'A', "A"}, {'B', "B"}, {'C', "C"}, {'D', "D"}, {'E', "E"}, {'F', "F"}, {'G', "G"}, {'H', "H"}, {'I', "I"}, {'J', "J"}, {'K', "K"}, {'L', "L"}, {'M', "M"}, {'N', "N"}, {'O', "O"}, {'P', "P"}, {'Q', "Q"},
    {'R', "R"}, {'S', "S"}, {'T', "T"}, {'U', "U"}, {'V', "V"}, {'W', "W"}, {'X', "X"}, {'Y', "Y"}, {'Z', "Z"},
    {'0', "0"}, {'1', "1"}, {'2', "2"}, {'3', "3"}, {'4', "4"}, {'5', "5"}, {'6', "6"}, {'7', "7"}, {'8', "8"}, {'9', "9"},
};
const Name kPad[] = {{0x0020, "View"}, {0x0010, "Menu"}, {0x0100, "LB"}, {0x0200, "RB"}, {0x0040, "LS"}, {0x0080, "RS"}, {0x0001, "D-pad up"}, {0x0002, "D-pad down"}, {0x0004, "D-pad left"}, {0x0008, "D-pad right"},
                     {0x1000, "A"}, {0x2000, "B"}, {0x4000, "X"}, {0x8000, "Y"}};
const Name kPadToo[] = {{0x0020, "back"}, {0x0020, "share"}, {0x0020, "create"}, {0x0010, "start"}, {0x0010, "options"}, {0x0100, "l1"}, {0x0200, "r1"}, {0x0040, "l3"}, {0x0080, "r3"}, {0x0001, "up"}, {0x0002, "down"},
                        {0x0004, "left"}, {0x0008, "right"}, {0x1000, "cross"}, {0x2000, "circle"}, {0x4000, "square"}, {0x8000, "triangle"}};
std::string plain(const std::string& s) {   // lower case, no spaces, - or _
    std::string o;
    for (char c : s) if (c != ' ' && c != '\t' && c != '-' && c != '_') o += char(tolower(static_cast<unsigned char>(c)));
    return o;
}
bool among(int v, std::initializer_list<int> of) { return std::find(of.begin(), of.end(), v) != of.end(); }
}  // namespace

const std::vector<int>& keys() {
    static const std::vector<int> all = [] { std::vector<int> v; for (const Name& k : kKeys) v.push_back(k.code); return v; }();
    return all;
}
std::string keyName(int vk) {
    for (const Name& k : kKeys) if (k.code == vk) return k.name;
    return "";
}
int keyFrom(const std::string& name) {
    std::string n;
    for (char c : name) if (c != ' ' && c != '\t') n += char(tolower(static_cast<unsigned char>(c)));   // "Num -" keeps its sign
    if (n == "none" || n == "off") return 0;
    for (const Name& k : kKeys) {
        std::string m;
        for (const char* c = k.name; *c; ++c) if (*c != ' ') m += char(tolower(static_cast<unsigned char>(*c)));
        if (m == n) return k.code;
    }
    return -1;
}
std::string padName(int mask) {
    std::string s;
    for (const Name& b : kPad) if (mask & b.code) s += (s.empty() ? "" : " + ") + std::string(b.name);
    return s;
}
int padFrom(const std::string& name) {
    if (plain(name) == "none" || plain(name) == "off") return 0;
    int mask = 0;
    for (size_t from = 0; from <= name.size();) {
        const size_t to = std::min(name.find('+', from), name.size());
        const std::string part = plain(name.substr(from, to - from));
        int hit = 0;
        for (const Name& b : kPad) if (plain(b.name) == part) hit = b.code;
        for (const Name& b : kPadToo) if (part == b.name) hit = b.code;
        if (!hit) return -1;
        mask |= hit, from = to + 1;
    }
    return mask;
}
Fit keyFits(int vk, std::string* why) {
    if (among(vk, {'W', 'A', 'S', 'D', 'F', 'R', VK_SPACE, VK_SHIFT, VK_CONTROL})) return *why = keyName(vk) + " is needed for playing, please take another key", Fit::No;
    if (among(vk, {VK_RETURN, VK_BACK, VK_ESCAPE, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT})) return *why = keyName(vk) + " moves around in this menu, please take another key", Fit::No;
    if (keyName(vk).empty()) return *why = "this key cannot be used", Fit::No;
    if (vk >= VK_F1 && vk <= VK_F12) return *why = keyName(vk) + " works, but other mods or the program itself often use it too", Fit::Shared;
    if (among(vk, {VK_INSERT, VK_HOME, VK_DELETE, VK_END})) return *why = keyName(vk) + " works, but overlays or other mods often use it too", Fit::Shared;
    if (among(vk, {'Q', 'E', 'C', 'V', 'G', 'X', 'I', 'J', 'K', 'L', VK_TAB, VK_CAPITAL, VK_MENU, VK_XBUTTON1, VK_XBUTTON2})) return *why = keyName(vk) + " works, but you may need it for playing", Fit::Shared;
    return Fit::Fine;
}
Fit padFits(int mask, std::string* why) {
    int n = 0;
    for (int m = mask; m; m &= m - 1) ++n;
    if (n < 2) return *why = "please hold two buttons together, one alone is needed for playing", Fit::No;
    if (!(mask & ~kPlayPad)) return *why = padName(mask) + " is needed for playing, please add View or LB", Fit::No;
    if (among(mask, {0x0108, 0x0102, 0x0030, 0x0320, 0x1020, 0x2020, 0x4020, 0x8020, 0x0120, 0x0220, 0x0021, 0x0022, 0x0028, 0x0204, 0x0208, 0x0300, 0x0302})) return *why = padName(mask) + " works, but other mods often use it too", Fit::Shared;
    return Fit::Fine;
}
}  // namespace buttons
