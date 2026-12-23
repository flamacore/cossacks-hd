// cossacks-hd: a ddraw.dll for Cossacks: Back to War (dmcr.exe 1.35) that draws the battlefield in 3D on the GPU.
// The game keeps running its own code; we hook the places where it hands its picture together (the ground, the sorted
// list of objects, fog, interface), record what is there and render it with OpenGL 4.6 at the window's resolution.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

void logf(const char* fmt, ...);
#define LOGONCE(...) do { static int n_ = 0; if (n_++ < 3) logf(__VA_ARGS__); } while (0)

extern std::string g_dir;  // the game's folder, with the trailing backslash
extern bool g_test;        // COSHD_TEST: hidden window, no cursor, no sound, a pipe takes commands (test.cpp)
extern bool g_desk;        // and COSHD_DESK: the real window on a desktop nobody sees; no sound, the mouse left alone
extern HWND g_hwnd;

// ---------------------------------------------------------------- the game's memory (dmcr.exe, fixed base 0x400000)
template <class T> inline T& at(uint32_t a) { return *(T*)a; }
#define G_SCREEN at<uint8_t*>(0x6955fc)      // where the game draws (8 bit), G_PITCH bytes a row
#define G_PITCH at<int>(0x694530)
#define G_LX at<int>(0x694e08)               // the game's resolution
#define G_LY at<int>(0x694e04)
#define G_PALETTE at<PALETTEENTRY[256]>(0x694550) // the palette it loaded (fades only show in ours)

// ---------------------------------------------------------------- main.cpp
extern uint32_t g_shown_pal[256]; // the palette on screen, 0xAABBGGRR

// hook.cpp
bool patch(uint32_t addr, const void* bytes, size_t n);
void* hook(uint32_t addr, void* to, int len);   // jmp at addr, returns the way back in (its first len bytes, moved)
void iat(uint32_t slot, void* to, void** old);  // an import of the game's

// test.cpp
void test_init();
void test_desk();
void test_flip(const uint8_t* px, int pitch, int w, int h); // the game finished a frame
