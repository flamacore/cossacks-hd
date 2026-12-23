// DLL entry, log, the little of DirectDraw the game uses, its window and cursor calls.
#include "gfx.h"
#define DIRECTDRAW_VERSION 0x0300
#include <ddraw.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <cstdarg>
#include <cstdlib>

std::string g_dir;
bool g_test, g_desk;
HWND g_hwnd;
uint32_t g_shown_pal[256];
static FILE* g_log;
static CRITICAL_SECTION g_logcs;

void logf(const char* fmt, ...)
{
	if (!g_log) return;
	EnterCriticalSection(&g_logcs);
	va_list a;
	va_start(a, fmt);
	fprintf(g_log, "%7lu ", GetTickCount() % 10000000);
	vfprintf(g_log, fmt, a);
	va_end(a);
	fputc('\n', g_log);
	fflush(g_log);
	LeaveCriticalSection(&g_logcs);
}

// ---------------------------------------------------------------- DirectDraw: one 8-bit surface and its palette
// The game asks for a mode, one primary surface it locks once and keeps the pointer of, and a palette.
static std::vector<uint8_t> s_primary;
static int s_w = 1024, s_h = 768;

static HRESULT unsupported(const char* what) { LOGONCE("DirectDraw: %s is not supported", what); return DDERR_UNSUPPORTED; }

// the monitor's shape, a whole fraction of its size (the interface stays sharp), as near to 1080 lines as that allows
static std::array<int, 2> best_mode()
{
	int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
	if (const char* e = getenv("COSHD_MODE")) sscanf(e, "%dx%d", &w, &h);
	const int n = std::max(1, (int)(h / 1080.f + .4f));
	return { w / n & ~7, h / n & ~1 };
}

struct Pal : IDirectDrawPalette {
	bool all256 = false;
	STDMETHODIMP QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }
	STDMETHODIMP GetCaps(LPDWORD c) override { *c = DDPCAPS_8BIT; return DD_OK; }
	STDMETHODIMP GetEntries(DWORD, DWORD f, DWORD n, LPPALETTEENTRY e) override { memcpy(e, g_shown_pal + f, n * 4); return DD_OK; }
	STDMETHODIMP Initialize(LPDIRECTDRAW, DWORD, LPPALETTEENTRY) override { return DD_OK; }
	STDMETHODIMP SetEntries(DWORD, DWORD f, DWORD n, LPPALETTEENTRY e) override
	{
		for (DWORD i = 0; i < n && f + i < 256; i++) g_shown_pal[f + i] = e[i].peRed | e[i].peGreen << 8 | e[i].peBlue << 16 | 0xff000000u;
		if (!all256) g_shown_pal[0] = 0xff000000u, g_shown_pal[255] = ~0u; // Windows keeps these two: the game's array has black for white
		return DD_OK;
	}
} s_pal;

struct Surf : IDirectDrawSurface {
	STDMETHODIMP QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }
	STDMETHODIMP AddAttachedSurface(LPDIRECTDRAWSURFACE) override { return unsupported("AddAttachedSurface"); }
	STDMETHODIMP AddOverlayDirtyRect(LPRECT) override { return unsupported("AddOverlayDirtyRect"); }
	STDMETHODIMP Blt(LPRECT, LPDIRECTDRAWSURFACE, LPRECT, DWORD, LPDDBLTFX) override { return unsupported("Blt"); }
	STDMETHODIMP BltBatch(LPDDBLTBATCH, DWORD, DWORD) override { return unsupported("BltBatch"); }
	STDMETHODIMP BltFast(DWORD, DWORD, LPDIRECTDRAWSURFACE, LPRECT, DWORD) override { return unsupported("BltFast"); }
	STDMETHODIMP DeleteAttachedSurface(DWORD, LPDIRECTDRAWSURFACE) override { return unsupported("DeleteAttachedSurface"); }
	STDMETHODIMP EnumAttachedSurfaces(LPVOID, LPDDENUMSURFACESCALLBACK) override { return DD_OK; }
	STDMETHODIMP EnumOverlayZOrders(DWORD, LPVOID, LPDDENUMSURFACESCALLBACK) override { return DD_OK; }
	STDMETHODIMP Flip(LPDIRECTDRAWSURFACE, DWORD) override { return DD_OK; }
	STDMETHODIMP GetAttachedSurface(LPDDSCAPS, LPDIRECTDRAWSURFACE* s) override { *s = this; return DD_OK; }
	STDMETHODIMP GetBltStatus(DWORD) override { return DD_OK; }
	STDMETHODIMP GetCaps(LPDDSCAPS c) override { c->dwCaps = DDSCAPS_PRIMARYSURFACE; return DD_OK; }
	STDMETHODIMP GetClipper(LPDIRECTDRAWCLIPPER*) override { return unsupported("GetClipper"); }
	STDMETHODIMP GetColorKey(DWORD, LPDDCOLORKEY) override { return unsupported("GetColorKey"); }
	STDMETHODIMP GetDC(HDC*) override { return unsupported("GetDC"); }
	STDMETHODIMP GetFlipStatus(DWORD) override { return DD_OK; }
	STDMETHODIMP GetOverlayPosition(LPLONG, LPLONG) override { return unsupported("GetOverlayPosition"); }
	STDMETHODIMP GetPalette(LPDIRECTDRAWPALETTE* p) override { *p = &s_pal; return DD_OK; }
	STDMETHODIMP GetPixelFormat(LPDDPIXELFORMAT) override { return unsupported("GetPixelFormat"); }
	STDMETHODIMP GetSurfaceDesc(LPDDSURFACEDESC d) override { fill(d); return DD_OK; }
	STDMETHODIMP Initialize(LPDIRECTDRAW, LPDDSURFACEDESC) override { return DD_OK; }
	STDMETHODIMP IsLost() override { return DD_OK; }
	STDMETHODIMP Lock(LPRECT, LPDDSURFACEDESC d, DWORD, HANDLE) override { fill(d); return DD_OK; }
	STDMETHODIMP ReleaseDC(HDC) override { return DD_OK; }
	STDMETHODIMP Restore() override { return DD_OK; }
	STDMETHODIMP SetClipper(LPDIRECTDRAWCLIPPER) override { return DD_OK; }
	STDMETHODIMP SetColorKey(DWORD, LPDDCOLORKEY) override { return DD_OK; }
	STDMETHODIMP SetOverlayPosition(LONG, LONG) override { return DD_OK; }
	STDMETHODIMP SetPalette(LPDIRECTDRAWPALETTE) override { return DD_OK; }
	STDMETHODIMP Unlock(LPVOID) override { return DD_OK; }
	STDMETHODIMP UpdateOverlay(LPRECT, LPDIRECTDRAWSURFACE, LPRECT, DWORD, LPDDOVERLAYFX) override { return unsupported("UpdateOverlay"); }
	STDMETHODIMP UpdateOverlayDisplay(DWORD) override { return DD_OK; }
	STDMETHODIMP UpdateOverlayZOrder(DWORD, LPDIRECTDRAWSURFACE) override { return DD_OK; }
	void fill(LPDDSURFACEDESC d)
	{
		if (!d) return;
		d->dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_LPSURFACE;
		d->dwWidth = s_w, d->dwHeight = s_h, d->lPitch = s_w, d->lpSurface = s_primary.data();
	}
} s_surf;

struct DDraw : IDirectDraw {
	STDMETHODIMP QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }
	STDMETHODIMP Compact() override { return DD_OK; }
	STDMETHODIMP CreateClipper(DWORD, LPDIRECTDRAWCLIPPER*, IUnknown*) override { return unsupported("CreateClipper"); }
	STDMETHODIMP CreatePalette(DWORD f, LPPALETTEENTRY e, LPDIRECTDRAWPALETTE* p, IUnknown*) override
	{
		logf("palette: flags %lx, last colour %02x%02x%02x", f, e ? e[255].peRed : 0, e ? e[255].peGreen : 0, e ? e[255].peBlue : 0);
		s_pal.all256 = (f & DDPCAPS_ALLOW256) != 0;
		if (e) s_pal.SetEntries(0, 0, 256, e);
		*p = &s_pal;
		return DD_OK;
	}
	STDMETHODIMP CreateSurface(LPDDSURFACEDESC, LPDIRECTDRAWSURFACE* s, IUnknown*) override { *s = &s_surf; return DD_OK; }
	STDMETHODIMP DuplicateSurface(LPDIRECTDRAWSURFACE, LPDIRECTDRAWSURFACE*) override { return unsupported("DuplicateSurface"); }
	STDMETHODIMP EnumDisplayModes(DWORD, LPDDSURFACEDESC, LPVOID ctx, LPDDENUMMODESCALLBACK cb) override
	{
		std::vector<std::array<int, 2>> M = { { 800, 600 }, { 1024, 768 }, { 1152, 864 }, { 1280, 720 }, { 1280, 1024 }, { 1366, 768 },
			{ 1400, 1050 }, { 1600, 900 }, { 1600, 1200 }, { 1920, 1080 }, { 1920, 1200 } };
		if (const auto b = best_mode(); std::find(M.begin(), M.end(), b) == M.end()) M.push_back(b);
		for (auto& m : M) {
			DDSURFACEDESC d = { sizeof d };
			d.dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
			d.dwWidth = m[0], d.dwHeight = m[1];
			d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
			d.ddpfPixelFormat.dwRGBBitCount = 8;
			if (cb(&d, ctx) != DDENUMRET_OK) break;
		}
		return DD_OK;
	}
	STDMETHODIMP EnumSurfaces(DWORD, LPDDSURFACEDESC, LPVOID, LPDDENUMSURFACESCALLBACK) override { return DD_OK; }
	STDMETHODIMP FlipToGDISurface() override { return DD_OK; }
	STDMETHODIMP GetCaps(LPDDCAPS, LPDDCAPS) override { return DD_OK; }
	STDMETHODIMP GetDisplayMode(LPDDSURFACEDESC d) override { s_surf.fill(d); return DD_OK; }
	STDMETHODIMP GetFourCCCodes(LPDWORD, LPDWORD) override { return unsupported("GetFourCCCodes"); }
	STDMETHODIMP GetGDISurface(LPDIRECTDRAWSURFACE*) override { return unsupported("GetGDISurface"); }
	STDMETHODIMP GetMonitorFrequency(LPDWORD f) override { *f = 60; return DD_OK; }
	STDMETHODIMP GetScanLine(LPDWORD l) override { *l = 0; return DD_OK; }
	STDMETHODIMP GetVerticalBlankStatus(LPBOOL b) override { *b = TRUE; return DD_OK; }
	STDMETHODIMP Initialize(GUID*) override { return DD_OK; }
	STDMETHODIMP RestoreDisplayMode() override { return DD_OK; }
	STDMETHODIMP SetCooperativeLevel(HWND, DWORD) override { return DD_OK; }
	STDMETHODIMP SetDisplayMode(DWORD w, DWORD h, DWORD bpp) override
	{
		logf("mode %lux%lu %lu bit", w, h, bpp);
		s_w = w, s_h = h;
		if (s_primary.size() < size_t(w) * h) s_primary.resize(2048 * 1300 > w * h ? 2048 * 1300 : w * h); // it keeps the pointer: never moves
		return DD_OK;
	}
	STDMETHODIMP WaitForVerticalBlank(DWORD, HANDLE) override { return DD_OK; }
} s_dd;

static bool s_ours; // the game we know. Any other program (ScenarioEditor.exe, another build) gets the DirectDraw of Windows
static FARPROC windows(const char* name)
{
	char p[MAX_PATH];
	GetSystemDirectoryA(p, MAX_PATH);
	strcat_s(p, "\\ddraw.dll");
	static const HMODULE h = LoadLibraryA(p);
	return h ? GetProcAddress(h, name) : nullptr;
}
extern "C" HRESULT WINAPI DirectDrawCreate(GUID* id, LPDIRECTDRAW* out, IUnknown* outer)
{
	if (s_ours) { *out = &s_dd; return DD_OK; }
	const auto f = (decltype(&DirectDrawCreate))windows("DirectDrawCreate");
	return f ? f(id, out, outer) : DDERR_GENERIC;
}
extern "C" HRESULT WINAPI DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, LPVOID ctx)
{
	if (!s_ours) {
		const auto f = (decltype(&DirectDrawEnumerateA))windows("DirectDrawEnumerateA");
		return f ? f(cb, ctx) : DDERR_GENERIC;
	}
	if (cb) cb(nullptr, (LPSTR) "Primary Display Driver", (LPSTR) "display", ctx);
	return DD_OK;
}

// ---------------------------------------------------------------- the game's frame
static void(__cdecl* o_flip)();
static void(__cdecl* o_copy)(int, int, int, int);
static void frame_done()
{
	int &gw = at<int>(0x83ac88), &gh = at<int>(0x83abdc); // the match's resolution (mode.dat, the options menu)
	static bool first = true;
	if (std::exchange(first, false)) {
		const auto b = best_mode();
		if (fabsf((float)gw / gh - (float)b[0] / b[1]) > .02f) logf("matches in %dx%d instead of %dx%d", b[0], b[1], gw, gh), gw = b[0], gh = b[1];
	}
	if (!record_world()) { // the menus draw as fast as they can: 60 a second will do
		static DWORD last;
		const DWORD d = GetTickCount() - last;
		if (d < 15) Sleep(15 - d);
		last = GetTickCount();
	}
	if (g_test) test_flip(G_SCREEN, G_PITCH, G_LX, G_LY);
	record_frame_done();
	window_frame();
	static bool started;
	if (!started && g_hwnd && !at<uint8_t>(0x83ac65)) started = true, gfx_start(); // (after the videos)
}
static void __cdecl h_flip() { o_flip(); frame_done(); } // FlipPages: the finished picture goes to the screen
static void __cdecl h_copy(int x, int y, int w, int h) // its usual form: a copy of the whole picture (or of a part: not a frame)
{
	o_copy(x, y, w, h);
	if (x <= 0 && y <= 0 && w >= G_LX && h >= G_LY) frame_done();
}

static bool known_build() // version 1.35: these functions begin at these addresses
{
	static const struct { uint32_t at; uint64_t code; } F[] = { { 0x45f964, 0x565338ec83ec8b55ull }, { 0x470794, 0x565328ec83ec8b55ull }, { 0x4748b1, 0xf4a308458bec8b55ull }, { 0x484dd6, 0x71183805c7ec8b55ull }, { 0x4f78b0, 0x027dd2850424548bull } };
	if (GetModuleHandleA(nullptr) != (HMODULE)0x400000) return false;
	for (auto& f : F)
		if (IsBadReadPtr((void*)f.at, 8) || at<uint64_t>(f.at) != f.code) return false;
	return true;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID)
{
	if (reason != DLL_PROCESS_ATTACH) return TRUE;
	DisableThreadLibraryCalls(inst);
	char path[MAX_PATH];
	GetModuleFileNameA(nullptr, path, MAX_PATH);
	g_dir = path;
	g_dir.resize(g_dir.find_last_of("\\/") + 1);
	const bool game = !_stricmp(path + g_dir.size(), "dmcr.exe") || getenv("COSHD_TEST");
	if (!game) return TRUE;
	InitializeCriticalSection(&g_logcs);
	g_log = fopen((g_dir + "cossacks-hd.log").c_str(), "w");
	g_desk = getenv("COSHD_DESK") != nullptr, g_test = getenv("COSHD_TEST") && !g_desk;
	logf("cossacks-hd in %s%s", g_dir.c_str(), g_test ? " (test)" : "");
	s_ours = known_build(); // (nothing is patched before this)
	if (!s_ours) { logf("not the dmcr.exe of version 1.35 this was made for: HD is off, the game runs as it is"); return TRUE; }
	if (g_test) test_init();
	window_init();
	if (g_desk) test_desk();
	o_flip = (void(__cdecl*)())hook(0x45f964, h_flip, 6);
	o_copy = (void(__cdecl*)(int, int, int, int))hook(0x470794, h_copy, 6);
	if (!g_test) config_load();
	record_init();
	return TRUE;
}
