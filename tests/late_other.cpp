// A mod with the same rule for tables that holds the game's device call already. For late_test.
#include <cstdint>

using Create = long (*)(void*, const uint32_t*, const void*, void**);
static Create g_next = nullptr;
extern "C" __declspec(dllexport) void* TableBelow(void**, int) { return nullptr; }
extern "C" __declspec(dllexport) void* TableOwn(void**, int) { return nullptr; }
extern "C" __declspec(dllexport) void next(Create to) { g_next = to; }
extern "C" __declspec(dllexport) long call(void* adapter, const uint32_t* params, const void* iid, void** out) { return g_next(adapter, params, iid, out); }
