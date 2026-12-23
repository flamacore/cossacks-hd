// The game's window: borderless over the monitor or a normal window; mouse positions from window pixels to the game's;
// its cursor as a hardware cursor; the keys of ours; where the intro videos go.
#include "gfx.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>

static WNDPROC s_game;
static bool s_active = true;
static HCURSOR s_cursor;
#define VIDEO (at<uint8_t>(0x83ac65) != 0) // an intro video plays
#define WM_MODE (WM_APP + 77)

static float place(float& ox, float& oy) // the game's picture in the window
{
	const float s = std::min((float)g_out_w / G_LX, (float)g_out_h / G_LY);
	ox = (g_out_w - G_LX * s) / 2, oy = (g_out_h - G_LY * s) / 2;
	return s;
}
void game_to_window(int& x, int& y)
{
	const auto f = scene_latest(); // (any thread may ask: G_LX is the recorded window's while the game draws)
	const float lx = f ? f->lx : G_LX, ly = f ? f->ly : G_LY, s = std::min(g_out_w / lx, g_out_h / ly);
	x = (int)((g_out_w - lx * s) / 2 + (x + .5f) * s), y = (int)((g_out_h - ly * s) / 2 + (y + .5f) * s);
}
static LPARAM to_game(LPARAM l)
{
	float ox, oy;
	const float s = place(ox, oy);
	if (!(s > 0)) return l;
	const int x = (int)floorf(((short)LOWORD(l) + .5f - ox) / s), y = (int)floorf(((short)HIWORD(l) + .5f - oy) / s);
	return MAKELPARAM(std::clamp(x, 0, G_LX - 1), std::clamp(y, 0, G_LY - 1));
}

static void clip() // the view scrolls at the screen's edges: keep the mouse in, as the game did
{
	if (g_test || g_desk) return;
	RECT r;
	if (s_active && cfg.fullscreen && !g_menu && GetForegroundWindow() == g_hwnd && GetWindowRect(g_hwnd, &r)) ClipCursor(&r);
	else ClipCursor(nullptr);
}
static void window_mode()
{
	if (g_test) return;
	MONITORINFO mi = { sizeof mi };
	GetMonitorInfoA(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
	RECT r = mi.rcMonitor;
	DWORD st = WS_POPUP | WS_VISIBLE;
	if (!cfg.fullscreen) {
		const int w = r.right - r.left, h = r.bottom - r.top;
		st = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
		r = { r.left + w / 8, r.top + h / 8, r.right - w / 8, r.bottom - h / 8 };
		AdjustWindowRect(&r, st, FALSE);
	}
	SetWindowLongA(g_hwnd, GWL_STYLE, st);
	SetWindowPos(g_hwnd, HWND_NOTOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
	clip();
}

// ---------------------------------------------------------------- the cursor: the game's picture, as large as the interface
static HCURSOR cursor_for(int file, int spr)
{
	float ox, oy;
	const float s = std::max(place(ox, oy), .5f);
	static std::map<std::array<int, 3>, HCURSOR> made;
	HCURSOR& c = made[{ file, spr, (int)(s * 16) }];
	if (c) return c;
	std::vector<uint32_t> px;
	int w = 0, h = 0, x0 = 0, y0 = 0;
	if (!sprite_pixels(file, spr, px, w, h, x0, y0)) return c = LoadCursor(nullptr, IDC_ARROW);
	const int hx = spr == 8 ? 16 : 5, hy = spr == 8 ? 17 : 5, W = std::max(1, (int)(w * s)), H = std::max(1, (int)(h * s));
	BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB } };
	uint32_t* o = nullptr;
	HBITMAP col = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, (void**)&o, nullptr, 0), mask = CreateBitmap(W, H, 1, 1, nullptr);
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) { // bilinear, premultiplied
			const float u = (x + .5f) / s - .5f, v = (y + .5f) / s - .5f;
			const int a = (int)floorf(u), b = (int)floorf(v);
			float c4[4] = {};
			for (int k = 0; k < 4; k++) {
				const int qx = a + (k & 1), qy = b + (k >> 1);
				if (qx < 0 || qy < 0 || qx >= w || qy >= h) continue;
				const uint32_t p = px[(size_t)qy * w + qx];
				const float al = (p >> 24) / 255.f, t = (k & 1 ? u - a : 1 - u + a) * (k >> 1 ? v - b : 1 - v + b);
				c4[0] += (p & 255) * al * t, c4[1] += (p >> 8 & 255) * al * t, c4[2] += (p >> 16 & 255) * al * t, c4[3] += 255 * al * t;
			}
			o[(size_t)y * W + x] = (uint32_t)c4[2] | (uint32_t)c4[1] << 8 | (uint32_t)c4[0] << 16 | (uint32_t)c4[3] << 24;
		}
	ICONINFO ii = { FALSE, (DWORD)std::clamp((int)((hx - x0) * s), 0, W - 1), (DWORD)std::clamp((int)((hy - y0) * s), 0, H - 1), mask, col };
	c = CreateIconIndirect(&ii);
	DeleteObject(col), DeleteObject(mask);
	return c ? c : c = LoadCursor(nullptr, IDC_ARROW);
}
static HCURSOR cursor_now()
{
	if (g_menu) return LoadCursor(nullptr, IDC_ARROW);
	if (VIDEO) return nullptr;
	return at<int>(0x7117c4) > 0 ? cursor_for(at<int>(0x2618e00), at<int>(0x71dd38)) : nullptr;
}

void window_frame() // (the game's thread, every picture)
{
	if (g_test) return;
	const HCURSOR c = cursor_now();
	if (c == s_cursor) return;
	s_cursor = c;
	POINT p;
	if (GetCursorPos(&p) && WindowFromPoint(p) == g_hwnd && s_active) SetCursor(c);
}

// ---------------------------------------------------------------- messages
static void screenshot()
{
	CreateDirectoryA((g_dir + "Screenshots").c_str(), nullptr);
	char p[MAX_PATH];
	for (int i = 0; i < 10000; i++) {
		sprintf_s(p, "%sScreenshots\\hd%04d.png", g_dir.c_str(), i);
		if (GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES) { gfx_dump(p, 0, false); return; }
	}
}
static LRESULT CALLBACK message(HWND h, UINT m, WPARAM w, LPARAM l)
{
	if (m == WM_KEYDOWN && w == 'O' && !g_test && GetKeyState(VK_CONTROL) < 0 && !(l >> 30 & 1)) {
		if (GetKeyState(VK_SHIFT) < 0) { cfg.on = !cfg.on; return 0; }
		if (!g_menu) { // nothing stays pressed, no scrolling at an edge
			CallWindowProcA(s_game, h, WM_MOUSEMOVE, 0, MAKELPARAM(G_LX / 2, G_LY / 2));
			if (at<uint8_t>(0x71cd1d)) CallWindowProcA(s_game, h, WM_LBUTTONUP, 0, MAKELPARAM(G_LX / 2, G_LY / 2));
			if (at<uint8_t>(0x71cd34)) CallWindowProcA(s_game, h, WM_RBUTTONUP, 0, MAKELPARAM(G_LX / 2, G_LY / 2));
		}
		menu_open(!g_menu);
		clip(), window_frame();
		return 0;
	}
	if (m == WM_KEYDOWN && w == VK_F11) { if (!(l >> 30 & 1)) screenshot(); return 0; }
	if (g_menu) {
		const bool ours = menu_message(m, w, l);
		if (!g_menu) clip(), window_frame();
		if (ours) return 0;
	}
	switch (m) {
	case WM_MODE: window_mode(); return 0;
	case WM_APP + 78: if (g_desk) return (LRESULT)cursor_now(); break; // (test.cpp, "win")
	case WM_SYSKEYDOWN:
		if (w == VK_RETURN) { if (!(l >> 30 & 1)) cfg.fullscreen = !cfg.fullscreen; return 0; } // (the renderer notices)
		break;
	case WM_SYSCHAR: if (w == VK_RETURN) return 0; break;
	case WM_SETCURSOR:
		if (g_test) break;
		if (LOWORD(l) != HTCLIENT) return DefWindowProcA(h, m, w, l);
		SetCursor(s_cursor = cursor_now());
		return TRUE;
	case WM_ACTIVATEAPP: s_active = w != 0; clip(); break;
	case WM_SETFOCUS: case WM_SIZE: case WM_EXITSIZEMOVE: clip(); break;
	case WM_ERASEBKGND: if (!VIDEO) return 1; break;
	case WM_MOUSEWHEEL:
		if (cfg.on && record_shown_world()) { // over the battlefield: zoom
			POINT p = { (short)LOWORD(l), (short)HIWORD(l) };
			if (!g_test) ScreenToClient(h, &p);
			const LPARAM g = to_game(MAKELPARAM(p.x, p.y));
			if (!g_ui_at(LOWORD(g), HIWORD(g))) {
				cfg.zoom = std::clamp(cfg.zoom * powf(1.12f, (short)HIWORD(w) / 120.f), .6f, 2.5f);
				return 0;
			}
		}
		break;
	}
	if (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST && m != WM_MOUSEWHEEL) l = to_game(l);
	return CallWindowProcA(s_game, h, m, w, l);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
	const bool paused = record_pause();
	const LRESULT r = message(h, m, w, l);
	if (paused) record_resume();
	return r;
}

void window_created(HWND h)
{
	g_hwnd = h;
	s_game = (WNDPROC)SetWindowLongA(h, GWL_WNDPROC, (LONG)wndproc);
}
void window_refresh_mode() { PostMessageA(g_hwnd, WM_MODE, 0, 0); }

// ---------------------------------------------------------------- the game's calls
static HWND(WINAPI* o_create)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static HWND WINAPI h_create(DWORD ex, LPCSTR cls, LPCSTR name, DWORD st, int x, int y, int w, int h, HWND p, HMENU m, HINSTANCE i, LPVOID l)
{
	HWND r = o_create(ex, cls, name, st, x, y, w, h, p, m, i, l);
	if (r && !p && !g_hwnd) window_created(r);
	return r;
}
static BOOL WINAPI h_setpos(int x, int y)
{
	game_to_window(x, y);
	POINT p = { x, y };
	return g_hwnd && s_active && ClientToScreen(g_hwnd, &p) ? SetCursorPos(p.x, p.y) : TRUE;
}
static BOOL WINAPI h_clip(const RECT*) { clip(); return TRUE; }
static int WINAPI h_showcursor(BOOL) { return 0; }
static DWORD(WINAPI* o_mci)(DWORD, UINT, DWORD, DWORD);
static DWORD WINAPI h_mci(DWORD id, UINT msg, DWORD f, DWORD p)
{
	if (msg == 0x842 && p) { // MCI_PUT: a video, 640 x 480 less black bars: the middle of the window, as large as it gets
		int* a = (int*)p; // callback, x, y, width, height
		RECT r;
		GetClientRect(g_hwnd, &r);
		const float s = std::min(r.right / 640.f, r.bottom / 480.f);
		a[1] = (int)((r.right - 640 * s) / 2), a[2] = (int)((r.bottom - 480 * s) / 2 + a[2] * s), a[3] = (int)(640 * s), a[4] = (int)(a[4] * s);
	}
	return o_mci(id, msg, f, p);
}

void window_init()
{
	if (g_test) return; // (test.cpp has its own)
	SetProcessDPIAware();
	const uint8_t ret = 0xc3;
	for (uint32_t a : { 0x4c57a7, 0x4c58de, 0x4c5a13, 0x4c5a5a }) patch(a, &ret, 1); // the cursor in the picture
	iat(0x5cc220, h_create, (void**)&o_create);
	iat(0x5cc1fc, h_setpos, nullptr);
	iat(0x5cc230, h_clip, nullptr);
	iat(0x5cc1c8, h_showcursor, nullptr);
	iat(0x5cc25c, h_mci, (void**)&o_mci);
}
