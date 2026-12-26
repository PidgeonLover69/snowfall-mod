// The functions of the script loader (ViceHook.dll) this mod uses. From the ViceHook SDK, MIT License, shortened.
#pragma once
#include <windows.h>

#include <cstdint>

#include "types.h"

#define VH_API extern "C" __declspec(dllimport)

VH_API void scriptRegister(HMODULE module, void (*main)());   // main runs beside the game's scripts and calls scriptWait in a loop
VH_API void scriptWait(DWORD ms);
#define WAIT(ms) scriptWait(ms)
VH_API void nativeInit(uint64_t id);
VH_API void nativePush64(uint64_t cell);
VH_API uint64_t* nativeCall();
VH_API BOOL nativeExists(uint64_t id);
typedef void (*KeyboardHandler)(DWORD key, WORD repeats, BYTE scan, BOOL extended, BOOL withAlt, BOOL wasDown, BOOL isUp);   // each change, only with the game in front
VH_API void keyboardHandlerRegister(KeyboardHandler handler);
VH_API void keyboardHandlerUnregister(KeyboardHandler handler);
#define VH_BLOCK_KEYBOARD 1
#define VH_BLOCK_PAD_NAV 2
VH_API void blockGameInput(uint32_t what);   // for one frame
VH_API void drawRect(float x, float y, float w, float h, uint32_t rgba);
VH_API void drawText(const char* utf8, float x, float y, float size, uint32_t rgba, int align);
VH_API void showNotification(const char* utf8);
VH_API uint32_t getGameVersion();
VH_API uint32_t getHookVersion();
VH_API void* getGameBase();
