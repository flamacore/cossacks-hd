// The mouse on a battlefield seen in perspective. The game thinks in pixels of its own flat view: we follow the mouse's
// ray to the sprite or the ground it meets and hand over the pixel of the recorded window that shows the same spot.
// Also the selection box, the cursor, the window.
#include "gfx.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

#define MAPX at<int>(0xb05d6c)
#define MAPY at<int>(0xb05d70)
#define VIEWNX at<int>(0x1021cc4)
#define VIEWNY at<int>(0x1021cc8)
#define VIEWX at<int>(0x1021c98)
#define VIEWY at<int>(0x1021c9c)
#define MOUSEX at<int>(0x71cd14)
#define MOUSEY at<int>(0x71cd18)
#define BOXING at<uint8_t>(0x102619c) // a selection box is being pulled

bool g_mousing;
static auto game_height = (int(__cdecl*)(int, int))0x4f78b0;
static auto SetRLCWindow_ = (void(__cdecl*)(int, int, int, int, int))0x4748b1;

struct Ray { float ex, ey, ez, dx, dy, dz; };
static Camera s_camera; // of the frame at hand
static int s_lx = 1, s_ly = 1; // its interface (not G_LX: that is the recorded window while the battlefield is drawn)
static void aim(const Frame& f) { s_camera = camera_for(f.mx, f.my, f.vx, f.vy, f.ground, g_aspect), s_lx = f.lx, s_ly = f.ly; }
static void ui_rect(float& x, float& y, float& s) // the interface's place in the picture
{
	s = std::min((float)g_out_w / s_lx, (float)g_out_h / s_ly);
	x = (g_out_w - s_lx * s) / 2, y = (g_out_h - s_ly * s) / 2;
}
static Ray ray(float mx, float my)
{
	float ox, oy, s;
	ui_rect(ox, oy, s);
	const float T = tanf(s_camera.fov / 2), sn = sinf(s_camera.pitch), cs = cosf(s_camera.pitch);
	const float u = ((ox + (mx + .5f) * s) / g_out_w * 2 - 1) * T * s_camera.aspect, v = (1 - (oy + (my + .5f) * s) / g_out_h * 2) * T;
	return { s_camera.tx, s_camera.ty + s_camera.dist * cs, s_camera.tz + s_camera.dist * sn, u, -v * sn - cs, v * cs - sn };
}
static bool project(float X, float Y, float Z, float& mx, float& my) // to the interface's pixels
{
	float ox, oy, s;
	ui_rect(ox, oy, s);
	const float T = tanf(s_camera.fov / 2), sn = sinf(s_camera.pitch), cs = cosf(s_camera.pitch);
	const float x = X - s_camera.tx, y = Y - s_camera.ty - s_camera.dist * cs, z = Z - s_camera.tz - s_camera.dist * sn;
	const float d = -y * cs - z * sn, up = -y * sn + z * cs;
	if (d < 1) return false;
	mx = ((x / d / (T * s_camera.aspect) + 1) / 2 * g_out_w - ox) / s, my = ((1 - up / d / T) / 2 * g_out_h - oy) / s;
	return true;
}
static float land(float X, float Y)
{
	const int mx = at<int>(0xb05dc4) * 32 - 1, my = at<int>(0xb05dc8) * 32 - 1, x = std::clamp((int)X, 0, mx), y = std::clamp((int)Y, 0, my);
	const uint8_t* water = at<const uint8_t*>(0x2619e50);
	const float z = game_height(x, y) * ZTRUE;
	return water && water[(y >> 5) * at<int>(0xafbf7c) + (x >> 5)] >= 136 ? std::max(z, 0.f) : z;
}

struct Hit { float X, Y, Z; int wx, wy; bool object; float half; }; // the spot; its pixel in the window; y / 2 of the ground meant
static bool pick(const Frame& f, float mx, float my, bool objects, Hit& h)
{
	const Ray r = ray(mx, my);
	const float x0 = f.wx * 32.f, y0 = f.wy * 16.f;
	// the ground
	float t = r.dz < 0 ? std::max(0.f, (700 - r.ez) / r.dz) : 0, step = 24, far_ = 9000;
	bool hit = false;
	for (; t < far_; t += step)
		if (r.ez + r.dz * t < land(r.ex + r.dx * t, r.ey + r.dy * t)) { hit = true; break; }
	if (hit)
		for (int i = 0; i < 10; i++) step /= 2, t += r.ez + r.dz * t < land(r.ex + r.dx * t, r.ey + r.dy * t) ? -step : step;
	const float tg = hit ? t : far_;
	if (objects) // the topmost sprite with a solid pixel there
		for (size_t i = f.spr.size(); i-- > 0;) {
			const Spr& s = f.spr[i];
			if (s.kind != SPR_CARD || s.fx & 56) continue;
			const float Y = 2 * (y0 + s.foot), gz = s.gz * ZTRUE, top = s.foot - s.gz - s.y;
			const float tc = (Y - r.ey) / r.dy;
			float X = r.ex + r.dx * tc, Z = r.ez + r.dz * tc, row = top - (Z - gz) / ZTRUE, tt = tc;
			if (Z < gz) { // the part before the foot lies on the ground
				tt = (gz - r.ez) / r.dz;
				X = r.ex + r.dx * tt, row = top + (r.ey + r.dy * tt - Y) / 2;
				if (row < top) continue;
			}
			if (tt <= 0 || tt > tg + 90) continue;
			const int px = (int)floorf(X - x0 - s.x), py = (int)floorf(row);
			if (!sprite_solid(s, px, py)) continue;
			h = { X, Y, gz, (int)floorf(s.x) + px, (int)floorf(s.y) + py, true, s.unit ? -1e9f : y0 + s.foot };
			return true;
		}
	if (!hit) return false;
	const float X = r.ex + r.dx * t, Y = r.ey + r.dy * t, Z = land(X, Y);
	h = { X, Y, Z, (int)floorf(X - x0), (int)floorf(Y / 2 - Z / ZTRUE - y0), false, Y / 2 };
	return true;
}

bool pick_ground(const Frame& f, float mx, float my, float& wx, float& wy, bool objects)
{
	aim(f);
	Hit h = {};
	pick(f, mx, my, objects, h);
	wx = (float)h.wx, wy = (float)h.wy;
	return h.object;
}

static int s_save[8];
static void view_to_window(const Frame& f, const Hit& h)
{
	const int v[8] = { MAPX, MAPY, VIEWNX, VIEWNY, VIEWX, VIEWY, MOUSEX, MOUSEY };
	memcpy(s_save, v, sizeof v);
	MAPX = f.wx, MAPY = f.wy, VIEWNX = f.wnx, VIEWNY = f.wny, VIEWX = VIEWY = -1; // (the game wants the mouse beyond the corner)
	MOUSEX = h.wx, MOUSEY = h.wy;
}

static int s_mouse[2]; // while the battlefield is drawn the mouse is where it points in the window (a building being placed follows it)
void mouse_find(const Frame& f)
{
	aim(f);
	Hit h;
	const bool hit = pick(f, (float)MOUSEX, (float)MOUSEY, false, h);
	s_mouse[0] = hit ? h.wx : MOUSEX, s_mouse[1] = hit ? h.wy : MOUSEY;
}
void mouse_swap() { std::swap(MOUSEX, s_mouse[0]), std::swap(MOUSEY, s_mouse[1]); }

// ---------------------------------------------------------------- the game's handling of one mouse event on the battlefield
static void(__cdecl* o_mouse)(int, int);
static int(__cdecl* o_unproject)(int, int);
static void(__cdecl* o_select)(int, int, int, int, int, void*, int, int);
static Hit s_hit;
static int s_hx, s_hy;                          // the event's flat map position
static float s_bx0, s_by0, s_bx1, s_by1;        // the selection box on screen
static Hit s_start;                             // where it was begun
static bool s_box;

static int __cdecl h_unproject(int x, int y) // the game looks for the ground shown at a pixel: we know which
{
	if (g_mousing && x == s_hx && y == s_hy && s_hit.half > -1e8f) return (int)s_hit.half;
	return o_unproject(x, y);
}

static bool(__cdecl* s_filter)(uint8_t*, int);
static int s_param;
static bool __cdecl in_box(uint8_t* u, int)
{
	if (s_filter && !s_filter(u, s_param)) return false;
	const float X = *(int*)(u + 0xa7) / 16.f, Y = *(int*)(u + 0xab) / 16.f, Z = *(int16_t*)(u + 0xa5) * ZTRUE;
	const uint8_t* type = *(uint8_t**)(u + 8);
	const float tall = type ? std::clamp((float)*(int*)(type + 0x1b0f), 8.f, 200.f) * ZTRUE : 20;
	for (int i = 0; i < 3; i++) {
		float x, y;
		if (project(X, Y, Z + tall * i * .4f, x, y) && x >= s_bx0 && x <= s_bx1 && y >= s_by0 && y <= s_by1) return true;
	}
	return false;
}
static void __cdecl h_select(int nat, int x0, int y0, int x1, int y1, void* filter, int param, int add)
{
	const Frame* f = record_current();
	x0 &= 0xffff, x1 &= 0xffff;
	const bool screen = f && x0 == MAPX << 5 && x1 == ((MAPX + VIEWNX - 1) << 5 & 0xffff); // everything in sight
	if (f && ((g_mousing && s_box) || screen)) {
		if (screen) s_bx0 = s_by0 = 0, s_bx1 = (float)G_LX, s_by1 = (float)G_LY;
		s_filter = (bool(__cdecl*)(uint8_t*, int))filter, s_param = param;
		o_select(nat, f->wx * 32, std::max(f->wy - 8, 0) * 16, std::min((f->wx + f->wnx) * 32, 65535), std::min((f->wy + f->wny) * 16, 65535), (void*)in_box, 0, add);
	} else o_select(nat, x0, y0, x1, y1, filter, param, add);
}

static void __cdecl h_mouse(int mx, int my)
{
	Frame* f = record_current();
	const int mmx = at<int>(0xafd948), mmy = at<int>(0xafd94c);
	const bool minimap = mx >= mmx && my >= mmy && mx < mmx + (at<int>(0xb05dc4) >> 1) && my < mmy + (at<int>(0xb05dc8) >> 1) && !BOXING;
	if (!f || !f->world || minimap || !pick(*f, (float)mx, (float)my, true, s_hit)) { o_mouse(mx, my); return; }
	const bool was = BOXING;
	view_to_window(*f, s_hit);
	const int sx = s_hit.wx, sy = s_hit.wy;
	s_hx = (MAPX << 5) + sx, s_hy = (MAPY << 4) + sy;
	float px = (float)mx, py = (float)my;
	if (was) project(s_start.X, s_start.Y, s_start.Z, px, py);
	s_bx0 = std::min(px, (float)mx), s_bx1 = std::max(px, (float)mx), s_by0 = std::min(py, (float)my), s_by1 = std::max(py, (float)my);
	s_box = was && s_bx1 - s_bx0 + s_by1 - s_by0 > 8;
	if (was && !s_box) at<int>(0x10260f4) = s_hx, at<int>(0x10260f8) = s_hy; // a click, not a box
	const int wx = MAPX, wy = MAPY, wnx = VIEWNX, wny = VIEWNY;
	g_mousing = true;
	at<int>(0xafd948) = 1 << 20; // the window's pixels may lie "in" the minimap: it must not take them
	o_mouse(sx + VIEWX, sy + VIEWY);
	at<int>(0xafd948) = mmx;
	g_mousing = false;
	const int nx = MAPX, ny = MAPY;
	MAPX = s_save[0], MAPY = s_save[1], VIEWNX = s_save[2], VIEWNY = s_save[3], VIEWX = s_save[4], VIEWY = s_save[5], MOUSEX = s_save[6], MOUSEY = s_save[7];
	if (nx != wx || ny != wy) { // it moved the view ("go to"): the same middle
		MAPX = std::clamp(nx + (wnx - VIEWNX) / 2, 1, std::max(at<int>(0xb05dc4) - VIEWNX + 1, 1));
		MAPY = std::clamp(ny + (wny - VIEWNY) / 2, 1, std::max(at<int>(0xb05dc8) - VIEWNY + 1, 1));
	}
	SetRLCWindow_(0, 0, G_LX, G_LY, G_PITCH);
	if (BOXING && !was) s_start = s_hit;
	if (BOXING && s_box) {
		auto rect = (void(__cdecl*)(int, int, int, int, int))0x401222;
		rect((int)s_bx0, (int)s_by0, (int)(s_bx1 - s_bx0) + 1, (int)(s_by1 - s_by0) + 1, 254);
	}
}

bool g_ui_at(int x, int y)
{
	const auto f = scene_latest();
	return !f || x < 0 || y < 0 || x >= f->lx || y >= f->ly || f->ui[(size_t)y * f->lx + x] != KEY;
}

void input_init()
{
	o_mouse = (void(__cdecl*)(int, int))hook(0x4ea7c4, (void*)h_mouse, 5);
	o_unproject = (int(__cdecl*)(int, int))hook(0x448d88, (void*)h_unproject, 6);
	o_select = (void(__cdecl*)(int, int, int, int, int, void*, int, int))hook(0x500a18, (void*)h_select, 6);
}

