// Controller buttons as the script loader reports them to its key handler (VK_GAMEPAD_*), as bits of a pad's button word.
// A loader before 0.6.0 has no pad call of its own and hides the D-pad, A and B from XInput while input is kept from the
// game, for this mod too; its key handler still reports them.
#pragma once
#include <cstdint>

namespace keys {
inline uint16_t padFromKeys(const bool held[256]) {
    static const struct { int vk; uint16_t bit; } named[] = {{0xC3, 0x1000}, {0xC4, 0x2000}, {0xCB, 0x0001}, {0xCC, 0x0002}, {0xCD, 0x0004}, {0xCE, 0x0008}};   // A, B, D-pad up, down, left, right
    uint16_t bits = 0;
    for (const auto& n : named) if (held[n.vk]) bits |= n.bit;
    return bits;
}
}  // namespace keys
