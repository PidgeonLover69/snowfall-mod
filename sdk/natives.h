// The game functions this mod calls, by their 64-bit ids. Names, ids and argument types come from the native database of
// modpapi and contributors, licensed under CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/).
// Changed: a small part of it, turned into C++ calls.
#pragma once
#include "caller.h"

namespace PAD {
static inline void DISABLE_CONTROL_ACTION(int p0, Hash p1, BOOL p2) { vh::invoke<void>(0xF863094301664992ull, p0, p1, p2); }
static inline BOOL SET_CONTROL_VALUE_NEXT_FRAME(int p0, Hash p1, float p2) { return vh::invoke<BOOL>(0x045C4FA1175DA798ull, p0, p1, p2); }
}  // namespace PAD

namespace PLAYER {
static inline Entity PLAYER_PED_ID() { return vh::invoke<Entity>(0x6471F11FF69D8A77ull); }
}  // namespace PLAYER
