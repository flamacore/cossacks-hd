// The test harness (COSHD_TEST=1): the game runs unseen (hidden window, no cursor grabbing, no sound, no message boxes,
// nothing started) and takes commands on the pipe \\.\pipe\coshd_<COSHD_TEST>: one line each, one line back.
#include "gfx.h"
#include <cstdlib>

static HANDLE s_shot_done;
static std::string s_shot;             // a file wanted at the next flip
static volatile LONG s_flips;
static volatile int s_glide, s_dx, s_dy; // the view moves by so many cells at each flip
static DWORD s_main;
static bool s_down[256];               // keys held by the script
static CRITICAL_SECTION s_cs;

void test_flip(const uint8_t* px, int pitch, int w, int h)
{
	InterlockedIncrement(&s_flips);
	if (s_glide > 0) s_glide--, at<int>(0xb05d6c) += s_dx, at<int>(0xb05d70) += s_dy;
	EnterCriticalSection(&s_cs);
	std::string f = s_shot;
	s_shot.clear();
	LeaveCriticalSection(&s_cs);
	if (f.empty()) return;
	if (FILE* o = fopen(f.c_str(), "wb")) { // raw: w, h, palette, pixels
		int32_t hd[2] = { w, h };
		fwrite(hd, 4, 2, o);
		fwrite(g_shown_pal, 4, 256, o);
		for (int y = 0; y < h; y++) fwrite(px + y * pitch, 1, w, o);
		fclose(o);
	}
	SetEvent(s_shot_done);
}

static LONG g_mx, g_my;
static void post(UINT m, WPARAM w, int x, int y) { if (!g_menu) game_to_window(x, y); PostMessageA(g_hwnd, m, w, MAKELPARAM(x, y)); } // game pixels; with the menu open the window's

static std::string command(char* line)
{
	char op[32] = "", a[512] = "", b[512] = "", c[512] = "";
	sscanf(line, "%31s %511s %511s %511s", op, a, b, c);
	std::string o = op;
	char out[512];
	if (o == "click" || o == "rclick" || o == "move" || o == "down" || o == "up" || o == "rdown" || o == "rup") {
		const int x = atoi(a), y = atoi(b);
		const bool r = o[0] == 'r';
		g_mx = x, g_my = y;
		static int held; // buttons
		post(WM_MOUSEMOVE, held, x, y);
		if (o == "move") return "ok";
		Sleep(80);
		if (o == "down") held = MK_LBUTTON;
		if (o == "rdown") held = MK_RBUTTON;
		if (o == "up" || o == "rup") held = 0;
		if (o != "up" && o != "rup") post(r ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, r ? MK_RBUTTON : MK_LBUTTON, x, y);
		if (o == "click" || o == "rclick") Sleep(120);
		if (o != "down" && o != "rdown") post(r ? WM_RBUTTONUP : WM_LBUTTONUP, 0, x, y);
		return "ok";
	}
	if (o == "key") { // key VK [hold ms]
		const int vk = strtol(a, 0, 0);
		s_down[vk & 255] = true;
		PostMessageA(g_hwnd, WM_KEYDOWN, vk, 1);
		Sleep(*b ? atoi(b) : 60);
		s_down[vk & 255] = false;
		PostMessageA(g_hwnd, WM_KEYUP, vk, 1);
		return "ok";
	}
	if (o == "hold") { s_down[strtol(a, 0, 0) & 255] = atoi(b) != 0; return "ok"; }
	if (o == "shot") {
		ResetEvent(s_shot_done);
		EnterCriticalSection(&s_cs);
		s_shot = a;
		LeaveCriticalSection(&s_cs);
		return WaitForSingleObject(s_shot_done, 5000) == WAIT_OBJECT_0 ? "ok" : "no frame";
	}
	if (o == "pic") { gfx_dump(a, atoi(b)); return "ok"; } // the rendered picture (and, with 1, its layers)
	if (o == "rec") { if (*a) gfx_record(a, atoi(b), (float)atof(c)); return std::to_string(gfx_recording()); } // rec FILE N FPS: a clip; rec: how many pictures are still to come
	if (o == "glide") { s_dx = atoi(a), s_dy = atoi(b), s_glide = atoi(c); return "ok"; } // glide DX DY FLIPS
	if (o == "bare") { g_bare = atoi(a) != 0; return "ok"; } // the battlefield without the interface
	if (o == "set") return config_set(a, (float)atof(b)) ? "ok" : "no such setting";
	if (o == "sel") { // the selection: indices of the units
		const int me = at<uint8_t>(0x10fc290) ^ 133, n = at<uint16_t>(0x1027780 + me * 2);
		const uint16_t* l = at<uint16_t*>(0x10fc008 + me * 4);
		std::string r = std::to_string(n) + ":";
		for (int i = 0; i < n && i < 60; i++) r += " " + std::to_string(l[i]);
		return r;
	}
	if (o == "menu") { menu_open(atoi(a) != 0); return "ok"; }
	if (o == "wheel") { post(WM_MOUSEWHEEL, MAKEWPARAM(0, atoi(a) * 120), g_mx - 8, g_my - 8); /* (off the painted cursor) */ return "ok"; }
	if (o == "what") { // what X Y [R]: the sprites whose pictures cover window pixels around where the ground is under X Y
		const auto f = scene_latest();
		if (!f || !f->world) return "no battlefield";
		const float x = (float)atof(a), y = (float)atof(b), r = *c ? (float)atof(c) : 0;
		float gx, gy;
		pick_ground(*f, x, y, gx, gy);
		std::string s = "ground " + std::to_string((int)gx) + "," + std::to_string((int)gy);
		s += " map " + std::to_string(f->wx * 32 + (int)gx) + "," + std::to_string(f->wy * 16 + (int)gy) + " view " + std::to_string((int)f->mx) + "," + std::to_string((int)f->my) + " g " + std::to_string((int)f->ground);
		float ox, oy;
		if (pick_ground(*f, x, y, ox, oy, true)) s += " object " + std::to_string((int)ox) + "," + std::to_string((int)oy);
		const char* const* names = at<const char* const*>(0x7117d8);
		for (const Spr& p : f->spr)
			if (gx + r >= p.x && gx - r < p.x + p.w && gy + r >= p.y && gy - r < p.y + p.h) {
				sprintf(out, " | %s %d kind %d fx %d unit %d at %.0f,%.0f %dx%d foot %.0f gz %.0f", names[p.file], p.spr, p.kind, p.fx, p.unit, p.x, p.y, p.w, p.h, p.foot, p.gz);
				s += out;
			}
		return s;
	}
	if (o == "unit") { // unit N: how it was drawn
		const auto f = scene_latest();
		const char* const* names = at<const char* const*>(0x7117d8);
		std::string s;
		for (const Spr& p : f->spr)
			if (p.unit == atoi(a) + 1) {
				sprintf(out, " | %s %d kind %d fx %d at %.0f,%.0f %dx%d foot %.0f gz %.0f", names[p.file], p.spr, p.kind, p.fx, p.x, p.y, p.w, p.h, p.foot, p.gz);
				s += out;
			}
		return s;
	}
	if (o == "app") { PostMessageA(g_hwnd, WM_ACTIVATEAPP, atoi(a), 0); return "ok"; } // switched away (0) and back (1)
	if (o == "win") { // the window, and the cursor it would show
		RECT r, c;
		GetWindowRect(g_hwnd, &r), GetClientRect(g_hwnd, &c);
		const HCURSOR h = (HCURSOR)SendMessageA(g_hwnd, WM_APP + 78, 0, 0);
		ICONINFO ii = {};
		BITMAP b = {};
		if (h && GetIconInfo(h, &ii)) GetObjectA(ii.hbmColor ? ii.hbmColor : ii.hbmMask, sizeof b, &b), DeleteObject(ii.hbmColor), DeleteObject(ii.hbmMask);
		char t[200];
		sprintf_s(t, "window %ld,%ld %ldx%ld client %ldx%ld style %08lx visible %d cursor %dx%d hot %lu,%lu", r.left, r.top, r.right - r.left, r.bottom - r.top, c.right, c.bottom,
			GetWindowLongA(g_hwnd, GWL_STYLE), IsWindowVisible(g_hwnd), (int)b.bmWidth, (int)b.bmHeight, ii.xHotspot, ii.yHotspot);
		return t;
	}
	if (o == "check") return std::string(order_check() ? "drawing order ok" : "DRAWING ORDER WRONG") + (hd_check() ? ", bodies ok" : ", BODIES WRONG");
	if (o == "stats") return hd_stats();
	if (o == "sheet") { record_sheet(b, atoi(a)); return "ok"; } // the pictures of GP file a
	if (o == "flips") { sprintf(out, "%ld", s_flips); return out; }
	if (o == "u32") { // u32 addr [n]
		const uint32_t* p = (const uint32_t*)strtoul(a, 0, 16);
		std::string s;
		for (int i = 0, n = *b ? atoi(b) : 1; i < n; i++) {
			if (IsBadReadPtr(p + i, 4)) { s += "bad "; break; }
			sprintf(out, "%08x ", p[i]);
			s += out;
		}
		return s;
	}
	if (o == "poke") { *(uint32_t*)strtoul(a, 0, 16) = strtoul(b, 0, 0); return "ok"; }
	if (o == "poke8") { *(uint8_t*)strtoul(a, 0, 16) = (uint8_t)strtoul(b, 0, 0); return "ok"; }
	if (o == "dump") { // dump addr bytes file
		const void* p = (const void*)strtoul(a, 0, 16);
		const size_t n = strtoul(b, 0, 0);
		if (IsBadReadPtr(p, n)) return "bad address";
		FILE* f = fopen(c, "wb");
		if (!f) return "no file";
		fwrite(p, 1, n, f);
		fclose(f);
		return "ok";
	}
	if (o == "where") { // the game thread's place in the code
		HANDLE t = OpenThread(THREAD_ALL_ACCESS, FALSE, s_main);
		CONTEXT cx = {};
		cx.ContextFlags = CONTEXT_FULL;
		SuspendThread(t);
		GetThreadContext(t, &cx);
		std::string s;
		sprintf(out, "eip %lx: ", cx.Eip);
		s = out;
		const uint32_t* sp = (const uint32_t*)cx.Esp;
		for (int i = 0, n = 0; i < 4000 && n < 30 && !IsBadReadPtr(sp + i, 4); i++)
			if (sp[i] > 0x401000 && sp[i] < 0x5cc000 && !IsBadReadPtr((void*)(sp[i] - 5), 5) && (*(uint8_t*)(sp[i] - 5) == 0xe8 || *(uint8_t*)(sp[i] - 6) == 0xff || *(uint8_t*)(sp[i] - 2) == 0xff || *(uint8_t*)(sp[i] - 3) == 0xff)) { sprintf(out, "%x ", sp[i]); s += out; n++; }
		ResumeThread(t);
		CloseHandle(t);
		return s;
	}
	if (o == "quit") { TerminateProcess(GetCurrentProcess(), 0); }
	return "what?";
}

static DWORD WINAPI pipe_thread(void*)
{
	const std::string name = std::string("\\\\.\\pipe\\coshd_") + getenv("COSHD_TEST");
	for (;;) {
		HANDLE p = CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0, nullptr);
		if (p == INVALID_HANDLE_VALUE) return 0;
		if (!ConnectNamedPipe(p, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) { CloseHandle(p); continue; }
		std::string line;
		char ch;
		DWORD n;
		while (ReadFile(p, &ch, 1, &n, nullptr) && n) {
			if (ch != '\n') { line += ch; continue; }
			std::string r = command(&line[0]) + "\n";
			line.clear();
			WriteFile(p, r.data(), (DWORD)r.size(), &n, nullptr);
		}
		DisconnectNamedPipe(p);
		CloseHandle(p);
	}
}

// what a hidden run must not do to the desktop
static HWND(WINAPI* o_create)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static HWND WINAPI t_create(DWORD ex, LPCSTR cls, LPCSTR name, DWORD st, int x, int y, int w, int h, HWND p, HMENU m, HINSTANCE i, LPVOID l)
{
	window_created(o_create(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, cls, name, st & ~WS_VISIBLE, x, y, 64, 64, p, m, i, l));
	PostMessageA(g_hwnd, WM_ACTIVATEAPP, 1, 0);
	return g_hwnd;
}
static BOOL WINAPI t_show(HWND, int) { return TRUE; }
static BOOL WINAPI t_setpos(int, int) { return TRUE; }
static BOOL WINAPI t_clip(const RECT*) { return TRUE; }
static int WINAPI t_showcursor(BOOL) { return -1; }
static int WINAPI t_box(HWND, LPCSTR t, LPCSTR c, UINT type) { logf("MESSAGE BOX: %s: %s", c ? c : "", t ? t : ""); return (type & 15) == MB_RETRYCANCEL ? IDCANCEL : IDOK; }
static UINT WINAPI t_exec(LPCSTR c, UINT) { logf("not started: %s", c); return 33; }
static BOOL WINAPI t_process(LPCSTR a, LPSTR c, void*, void*, BOOL, DWORD, void*, LPCSTR, void*, void*) { logf("not started: %s %s", a ? a : "", c ? c : ""); return FALSE; }
static HINSTANCE WINAPI t_shell(HWND, LPCSTR, LPCSTR f, LPCSTR, LPCSTR, INT) { logf("not opened: %s", f); return (HINSTANCE)33; }
static HRESULT WINAPI t_dsound(void*, void**, void*) { return 0x88780078; /* DSERR_NODRIVER */ }
static UINT WINAPI t_mixers() { return 0; }
static DWORD WINAPI t_mixeropen(void*, UINT, DWORD, DWORD, DWORD) { return 2; /* MMSYSERR_BADDEVICEID */ }
static DWORD WINAPI t_mci(DWORD, UINT, DWORD, DWORD) { return 1; }
static LONG WINAPI t_regset(HKEY, LPCSTR, DWORD, DWORD, const BYTE*, DWORD) { return 0; }
static LONG WINAPI t_regcreate(HKEY, LPCSTR k, DWORD, LPSTR, DWORD, REGSAM, void*, HKEY*, LPDWORD) { logf("registry: %s not made", k); return ERROR_ACCESS_DENIED; }
static SHORT WINAPI t_key(int vk) { return s_down[vk & 255] ? (SHORT)0x8001 : 0; }
static BOOL WINAPI t_keys(PBYTE k) { for (int i = 0; i < 256; i++) k[i] = s_down[i] ? 0x80 : 0; return TRUE; }

static LONG WINAPI on_crash(EXCEPTION_POINTERS* e)
{
	logf("CRASH %08lx at %p (%p)", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress, (void*)(e->ExceptionRecord->NumberParameters > 1 ? e->ExceptionRecord->ExceptionInformation[1] : 0));
	const uint32_t* sp = (const uint32_t*)e->ContextRecord->Esp;
	std::string s;
	for (int i = 0, n = 0; i < 400 && n < 24 && !IsBadReadPtr(sp + i, 4); i++)
		if (sp[i] > 0x401000 && sp[i] < 0x5cc000) { char b[16]; sprintf(b, "%x ", sp[i]); s += b; n++; }
	logf("stack: %s", s.c_str());
	TerminateProcess(GetCurrentProcess(), 3);
	return EXCEPTION_EXECUTE_HANDLER;
}
static LPTOP_LEVEL_EXCEPTION_FILTER WINAPI t_filter(LPTOP_LEVEL_EXCEPTION_FILTER) { return nullptr; }

// on a desktop of its own (tools/desk.py), which nobody sees: the real window, cursor and videos; no sound, the mouse left alone
static DWORD(WINAPI* o_mci)(DWORD, UINT, DWORD, DWORD);
static DWORD WINAPI t_quiet(DWORD id, UINT msg, DWORD f, DWORD p)
{
	if (msg == 0x806) { // MCI_PLAY
		DWORD set[3] = {};
		o_mci(id, 0x80d, 0xa00, (DWORD)set); // MCI_SET, audio off
	}
	const DWORD r = o_mci(id, msg, f, p);
	logf("mci %x: %lu", msg, r);
	return r;
}
void test_desk()
{
	s_main = GetCurrentThreadId();
	InitializeCriticalSection(&s_cs);
	s_shot_done = CreateEventA(nullptr, FALSE, FALSE, nullptr);
	SetUnhandledExceptionFilter(on_crash);
	iat(0x5cc154, t_filter, nullptr);
	iat(0x5cc1fc, t_setpos, nullptr);
	iat(0x5cc230, t_clip, nullptr);
	iat(0x5cc1f4, t_box, nullptr);
	iat(0x5cc06c, t_exec, nullptr);
	iat(0x5cc05c, t_process, nullptr);
	iat(0x5cc1c0, t_shell, nullptr);
	iat(0x5cc028, t_dsound, nullptr);
	iat(0x5cc244, t_mixers, nullptr);
	iat(0x5cc248, t_mixeropen, nullptr);
	iat(0x5cc25c, t_quiet, (void**)&o_mci);
	iat(0x5cc000, t_regset, nullptr);
	iat(0x5cc010, t_regcreate, nullptr);
	CloseHandle(CreateThread(nullptr, 0, pipe_thread, nullptr, 0, nullptr));
}

void test_init()
{
	s_main = GetCurrentThreadId();
	InitializeCriticalSection(&s_cs);
	s_shot_done = CreateEventA(nullptr, FALSE, FALSE, nullptr);
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	SetUnhandledExceptionFilter(on_crash);
	iat(0x5cc154, t_filter, nullptr);
	iat(0x5cc220, t_create, (void**)&o_create);
	iat(0x5cc218, t_show, nullptr);
	iat(0x5cc1fc, t_setpos, nullptr);
	iat(0x5cc230, t_clip, nullptr);
	iat(0x5cc1c8, t_showcursor, nullptr);
	iat(0x5cc1f4, t_box, nullptr);
	iat(0x5cc06c, t_exec, nullptr);
	iat(0x5cc05c, t_process, nullptr);
	iat(0x5cc1c0, t_shell, nullptr);
	iat(0x5cc028, t_dsound, nullptr);
	iat(0x5cc244, t_mixers, nullptr);
	iat(0x5cc248, t_mixeropen, nullptr);
	iat(0x5cc25c, t_mci, nullptr);
	iat(0x5cc000, t_regset, nullptr);
	iat(0x5cc010, t_regcreate, nullptr);
	iat(0x5cc1ec, t_key, nullptr);
	iat(0x5cc1d4, t_keys, nullptr);
	CloseHandle(CreateThread(nullptr, 0, pipe_thread, nullptr, 0, nullptr));
}
