// Records the battlefield while the game draws it: a larger piece of the map than its own view (perspective sees more),
// every sprite, line and mark as an object instead of pixels, and the interface alone on its own layer.
#include "scene.h"
#include <stb/stb_image_write.h>
#include <utility>
#include "config.h"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <queue>
#include <unordered_map>

// the game's view
#define MAPX at<int>(0xb05d6c)
#define MAPY at<int>(0xb05d70)
#define VIEWNX at<int>(0x1021cc4) // cells
#define VIEWNY at<int>(0x1021cc8)
#define VIEWX at<int>(0x1021c98)  // where it is on screen
#define VIEWY at<int>(0x1021c9c)
#define MSX at<int>(0xb05dc4)     // the map, cells
#define MSY at<int>(0xb05dc8)
#define MOUSEX at<int>(0x71cd14)
#define MOUSEY at<int>(0x71cd18)
#define SCRY at<int>(0x694534)
#define SCRW at<int>(0x6955dc)
typedef void(__cdecl* fn_v)();
static auto SetRLCWindow = (void(__cdecl*)(int, int, int, int, int))0x4748b1;

bool g_hd;
static bool s_world;                 // the game is drawing the battlefield: record instead
static std::shared_ptr<Frame> s_cur, s_last; // being recorded; finished, for the renderer
static std::mutex s_mx;
static std::vector<uint8_t> s_flat;  // what the game draws on the battlefield without our knowing
static int s_fp;                     // its pitch
static const uint8_t* s_unit;        // whose overlays are being drawn, and where it stands
static float s_foot, s_px;           // (window pixels)
static uint8_t s_kind;
static std::vector<uint8_t> s_file;  // per GP file: 1 fire, 2 smoke, 4 of a gun
static std::unordered_map<const uint8_t*, int> s_parts;
static float s_ground;
static uint32_t s_map_loads;

// ---------------------------------------------------------------- sprites: decoded by the game's own painters
// The picture is drawn on white and on black: what shows on both is opaque, the rest is mixed in between (matting).
typedef void(__thiscall* gp5)(void*, int, int, int, int, int);
typedef void(__thiscall* gp6)(void*, int, int, int, int, int, int);
typedef void(__thiscall* gp7)(void*, int, int, int, int, int, int, int);
enum { GP_PLAIN, GP_LAYERS, GP_TRANS, GP_TRANSL, GP_PAL, GP_PALL };
static gp6 o_gp, o_gplayers, o_trans, o_transl, o_pal; // all of them take x, y, file, sprite, nation and what follows
static gp7 o_pall;
static void* const GPS = (void*)0x7117b8;

struct Img { uint16_t u = 0, v = 0, w = 0, h = 0; int16_t ox = 0, oy = 0; uint8_t layer = 0; bool ok = false; int mask = -1; float ex = 0, ey = 0, emit = 0; };
static std::unordered_map<uint64_t, Img> s_img;
static std::vector<SprUpload> s_up;
static bool s_reset;
static int s_shelf_x, s_shelf_y, s_shelf_h, s_layer;
constexpr int SW = 1280, SH = 1024, SX = 480, SY = 320; // scratch
static uint8_t* s_scratch[2];
static int s_white = 255, s_black = 0;

static bool atlas_place(int w, int h, Img& m)
{
	if (s_shelf_x + w > ATLAS) s_shelf_x = 0, s_shelf_y += s_shelf_h, s_shelf_h = 0;
	if (s_shelf_y + h > ATLAS) s_shelf_x = s_shelf_y = s_shelf_h = 0, s_layer++;
	if (s_layer >= ATLAS_LAYERS) return false;
	m.u = s_shelf_x, m.v = s_shelf_y, m.layer = s_layer;
	s_shelf_x += w, s_shelf_h = std::max(s_shelf_h, h);
	return true;
}

static bool s_masks_dead;
static std::vector<std::vector<uint8_t>> s_masks; // which pixels are opaque, a bit each (Spr::mask)
static std::vector<uint32_t>* s_keep;                           // image(): also put the pixels here
static void atlas_reset()
{
	s_masks_dead = true;
	s_img.clear();
	s_shelf_x = s_shelf_y = s_shelf_h = s_layer = 0;
	std::lock_guard<std::mutex> l(s_mx);
	s_up.clear(), s_reset = true;
}

static void paint(int mode, int x, int y, int file, int spr, int nat, int a, int b)
{
	switch (mode) {
	case GP_PLAIN: ((gp5)o_gp)(GPS, x, y, file, spr, nat); break;
	case GP_LAYERS: o_gplayers(GPS, x, y, file, spr, nat, a); break;
	case GP_TRANS: ((gp5)o_trans)(GPS, x, y, file, spr, nat); break;
	case GP_TRANSL: o_transl(GPS, x, y, file, spr, nat, a); break;
	case GP_PAL: o_pal(GPS, x, y, file, spr, nat, b); break;
	case GP_PALL: o_pall(GPS, x, y, file, spr, nat, a, b); break;
	}
}

// The art fakes half transparency with a chequerboard, and shades between the palette's colours with single pixels:
// the first becomes real transparency, the second is evened out where neighbours are close anyway.
static void clean(std::vector<uint32_t>& px, int w, int h)
{
	const std::vector<uint32_t> in = px;
	auto op = [&](int i) { return (in[i] >> 24) == 255; };
	const float grit = cfg.smooth_art;
	for (int y = 1; y < h - 1; y++)
		for (int x = 1; x < w - 1; x++) {
			const int i = y * w + x, n4[4] = { i - 1, i + 1, i - w, i + w }, d4[4] = { i - w - 1, i - w + 1, i + w - 1, i + w + 1 };
			const bool o = op(i);
			int other = 0, same = 0, r = 0, g = 0, b = 0;
			for (int k = 0; k < 4; k++) {
				other += op(n4[k]) != o, same += op(d4[k]) == o;
				const uint32_t c = in[n4[k]];
				if (op(n4[k])) r += c & 255, g += c >> 8 & 255, b += c >> 16 & 255;
			}
			if (other >= 3 && same >= 3) {
				if (o) px[i] = (in[i] & 0xffffff) | 128u << 24;
				else if ((in[i] >> 24) == 0) px[i] = r / other | (g / other) << 8 | (b / other) << 16 | 128u << 24;
				continue;
			}
			if (!o || grit <= 0) continue;
			const int c0[3] = { int(in[i] & 255), int(in[i] >> 8 & 255), int(in[i] >> 16 & 255) };
			float sum[3] = { (float)c0[0], (float)c0[1], (float)c0[2] }, wt = 1;
			for (int k = 0; k < 8; k++) {
				const int j = k < 4 ? n4[k] : d4[k - 4];
				if (!op(j)) continue;
				const int c[3] = { int(in[j] & 255), int(in[j] >> 8 & 255), int(in[j] >> 16 & 255) };
				const int d = abs(c[0] - c0[0]) + abs(c[1] - c0[1]) + abs(c[2] - c0[2]);
				const float v = std::max(0.f, 1 - d / 75.f) * (k < 4 ? 1.f : .6f) * grit;
				for (int q = 0; q < 3; q++) sum[q] += c[q] * v;
				wt += v;
			}
			px[i] = (uint32_t)(sum[0] / wt + .5f) | (uint32_t)(sum[1] / wt + .5f) << 8 | (uint32_t)(sum[2] / wt + .5f) << 16 | 255u << 24;
		}
}

// smoke: mixed through the palette's few colours its rim comes out dark and speckled
static void soften(std::vector<uint32_t>& px, int w, int h)
{
	float mean[3] = {}, n = 1e-3f;
	for (uint32_t c : px)
		if (const float a = float(c >> 24); a > 0) {
			for (int k = 0; k < 3; k++) mean[k] += (c >> 8 * k & 255) * a * a;
			n += a * a;
		}
	const std::vector<uint32_t> in = px;
	for (int y = 1; y < h - 1; y++)
		for (int x = 1; x < w - 1; x++) {
			float s[4] = {}, wt = 0;
			for (int j = -1; j < 2; j++)
				for (int i = -1; i < 2; i++) {
					const uint32_t c = in[(size_t)(y + j) * w + x + i];
					const float q = float((2 - abs(i)) * (2 - abs(j))), a = float(c >> 24) / 255 * q;
					for (int k = 0; k < 3; k++) s[k] += (c >> 8 * k & 255) * a;
					s[3] += a, wt += q;
				}
			const float a = s[3] / wt, own = std::clamp((a - .1f) / .5f, 0.f, 1.f);
			uint32_t o = (uint32_t)(a * 255 + .5f) << 24;
			for (int k = 0; k < 3; k++) o |= (uint32_t)std::clamp(mean[k] / n * (1 - own) + s[k] / std::max(s[3], 1e-3f) * own + .5f, 0.f, 255.f) << 8 * k;
			px[(size_t)y * w + x] = o;
		}
}

static const Img& image(int mode, int file, int spr, int nat, int a, int b)
{
	uint64_t k = (uint64_t)(uint16_t)file | (uint64_t)(uint16_t)spr << 16 | (uint64_t)(nat & 255) << 32 | (uint64_t)mode << 40;
	k ^= ((uint64_t)(uint32_t)(a * 0x9e3779b1u) << 13 ^ (uint64_t)(uint32_t)b * 0x9e3779b97f4a7c15ull) << 3 & ~0ull << 32;
	auto it = s_img.find(k);
	if (it != s_img.end()) return it->second;
	Img m;
	if (!s_scratch[0]) {
		for (int i = 0; i < 2; i++) s_scratch[i] = (uint8_t*)VirtualAlloc(nullptr, SW * SH, MEM_COMMIT, PAGE_READWRITE), memset(s_scratch[i], i ? s_black : s_white, SW * SH);
	}
	// the scratch as the screen
	uint8_t* scr = G_SCREEN;
	int win[8], w4[] = { G_PITCH, SCRY, G_LX, G_LY, SCRW };
	memcpy(win, (void*)0x6955ec, 16), memcpy(win + 4, (void*)0x694ec0, 8);
	G_PITCH = SW, SCRY = SH, G_LX = SW, G_LY = SH;
	SetRLCWindow(0, 0, SW, SH, SW);
	const bool world = s_world;
	s_world = false;
	for (int i = 0; i < 2; i++) G_SCREEN = s_scratch[i], paint(mode, SX, SY, file, spr, nat, a, b);
	s_world = world;
	G_SCREEN = scr, G_PITCH = w4[0], SCRY = w4[1], G_LX = w4[2], G_LY = w4[3], SCRW = w4[4];
	memcpy((void*)0x6955ec, win, 16), memcpy((void*)0x694ec0, win + 4, 8);
	// bounds of what changed
	int x0 = SW, y0 = SH, x1 = -1, y1 = -1;
	uint64_t bg[2];
	for (int i = 0; i < 2; i++) memset(&bg[i], i ? s_black : s_white, 8);
	for (int i = 0; i < 2; i++)
		for (int y = 0; y < SH; y++) {
			const uint64_t* p = (const uint64_t*)(s_scratch[i] + y * SW);
			for (int x = 0; x < SW / 8; x++)
				if (p[x] != bg[i]) {
					const uint8_t* q = (const uint8_t*)(p + x);
					for (int j = 0; j < 8; j++)
						if (q[j] != (uint8_t)bg[i]) x0 = std::min(x0, x * 8 + j), x1 = std::max(x1, x * 8 + j);
					y0 = std::min(y0, y), y1 = std::max(y1, y);
				}
		}
	if (x1 >= x0) {
		m.w = x1 - x0 + 1, m.h = y1 - y0 + 1, m.ox = x0 - SX, m.oy = y0 - SY;
		if (!atlas_place(m.w + 2, m.h + 2, m)) { // full: start over
			logf("sprite atlas full (%u pictures): starting over", (unsigned)s_img.size());
			atlas_reset();
			atlas_place(m.w + 2, m.h + 2, m);
		}
		m.u++, m.v++;
		SprUpload up{ uint16_t(m.u - 1), uint16_t(m.v - 1), uint16_t(m.w + 2), uint16_t(m.h + 2), m.layer, {} };
		up.px.assign((size_t)up.w * up.h, 0);
		const PALETTEENTRY* pal = G_PALETTE;
		const PALETTEENTRY W = pal[s_white], B = pal[s_black];
		const float span = float(W.peRed + W.peGreen + W.peBlue - B.peRed - B.peGreen - B.peBlue);
		for (int y = 0; y < m.h; y++)
			for (int x = 0; x < m.w; x++) {
				const uint8_t a0 = s_scratch[0][(y0 + y) * SW + x0 + x], a1 = s_scratch[1][(y0 + y) * SW + x0 + x];
				if (a0 == s_white && a1 == s_black) continue;
				const PALETTEENTRY p = pal[a0], q = pal[a1];
				uint32_t c;
				if (a0 == a1) {
					c = q.peRed | q.peGreen << 8 | q.peBlue << 16 | 0xff000000u;
					if (q.peRed > 200 && q.peRed - q.peBlue > 90 && q.peGreen > 90) m.ex += x, m.ey += y, m.emit++; // fire coloured
				}
				else {
					float al = std::clamp(1 - (p.peRed + p.peGreen + p.peBlue - q.peRed - q.peGreen - q.peBlue) / span, 0.f, 1.f);
					if (al < 0.03f) continue;
					auto un = [&](int v) { return (uint32_t)std::clamp((int)(v / al), 0, 255); };
					c = un(q.peRed - B.peRed) | un(q.peGreen - B.peGreen) << 8 | un(q.peBlue - B.peBlue) << 16 | (uint32_t)(al * 254) << 24;
				}
				up.px[(size_t)(y + 1) * up.w + x + 1] = c;
			}
		if ((size_t)file < s_file.size() && s_file[file] & 2) soften(up.px, up.w, up.h);
		else clean(up.px, up.w, up.h);
		for (int i = 0; i < 2; i++)
			for (int y = y0; y <= y1; y++) memset(s_scratch[i] + y * SW + x0, i ? s_black : s_white, m.w);
		if (m.emit) m.ex /= m.emit, m.ey /= m.emit;
		std::vector<uint8_t> mask(((size_t)m.w * m.h + 7) / 8);
		for (int y = 0, i = 0; y < m.h; y++)
			for (int x = 0; x < m.w; x++, i++)
				if (up.px[(size_t)(y + 1) * up.w + x + 1] >> 24 >= 220) mask[i >> 3] |= 1 << (i & 7);
		m.mask = (int)s_masks.size();
		s_masks.push_back(std::move(mask));
		if (s_keep) *s_keep = up.px;
		std::lock_guard<std::mutex> l(s_mx);
		s_up.push_back(std::move(up));
		m.ok = true;
	}
	return s_img[k] = m;
}

// the land's height where a thing stands; what lies on the ground was drawn that much higher
static auto game_height = (int(__cdecl*)(int, int))0x4f78b0;
static float ground_at(float wx, float wy) // (window) where the game's projection shows a ground point: its height
{
	const int X = std::clamp((int)wx + MAPX * 32, 0, MSX * 32 - 1);
	float z = 0;
	for (int i = 0; i < 5; i++) z = (float)game_height(X, std::clamp((int)(2 * (wy + MAPY * 16 + z)), 0, MSY * 32 - 1));
	return z;
}
static float height(const Spr& s)
{
	if (s.kind == SPR_DECAL) return ground_at(s.x + s.w / 2.f, s.y + s.h / 2.f);
	if (s_unit) return *(int16_t*)(s_unit + 0xa5);
	if (s.kind == SPR_OVER) return ground_at(s.px, s.foot);
	return (float)game_height(std::clamp((int)s.px + MAPX * 32, 0, MSX * 32 - 1), std::clamp((int)(2 * (s.foot + MAPY * 16)), 0, MSY * 32 - 1));
}

// a painter called while the battlefield is drawn: an object
static void add_sprite(int mode, int x, int y, int file, int spr, int nat, int a = 0, int b = 0)
{
	const bool buoy = file == 61; // the game tints it into its sea; ours reflects it
	if (buoy) mode = GP_PLAIN;
	const Img m = image(mode, file, spr, nat, a, b);
	if (!m.ok) return;
	Spr s = {};
	s.x = x + m.ox, s.y = y + m.oy, s.u = m.u, s.v = m.v, s.w = m.w, s.h = m.h, s.layer = m.layer;
	s.file = file, s.spr = spr, s.nat = nat, s.kind = s_kind;
	s.foot = s_foot > -1e5f ? s_foot : s.y + s.h; // drawn without the list (a building being placed): stands at its lowest pixel
	if (s_foot <= -1e5f) s.kind = SPR_OVER;
	s.px = s_foot > -1e5f ? s_px : s.x + s.w / 2.f;
	s.ex = m.ex, s.ey = m.ey, s.emit = m.emit, s.mask = m.mask;
	if ((size_t)file < s_file.size()) s.fx |= s_file[file] << 3 & 56;
	if (s.kind == SPR_DECAL && !s_unit && file >= 24 && file <= 65) // in the game's flat list, but standing: buoys, splashes, bursts
		s.kind = SPR_CARD, s.px = s.x + s.w / 2.f, s.foot = s.y + s.h * (buoy ? .64f : .87f), s.h = buoy ? s.h * 3 / 4 : s.h; // (VODABUL, WEXP..; the buoy without its painted reflection)
	s.gz = height(s);
	if (s_unit) {
		s.uid = (uint32_t) * (uint16_t*)(s_unit + 0x14) << 16 ^ (uint32_t) * (uint16_t*)(s_unit + 0x6e) << 5 ^ ++s_parts[s_unit];
		s.unit = *(uint16_t*)(s_unit + 0x14) + 1;
		s.fx |= s_unit[0x27] & 16 ? 1 : 2;
		if (s.fx & 2) { // the unit's place between two pixels
			const float fx = (at<int>((uintptr_t)s_unit + 0xa7) & 15) / 16.f;
			s.x += fx, s.px += fx;
			const float fy = (at<int>((uintptr_t)s_unit + 0xab) & 31) / 32.f;
			s.y += fy, s.foot += fy;
		}
	}
	s_cur->spr.push_back(s);
}
#define GPHOOK6(name, orig, mode, A, B) \
	static void __fastcall name(void* t, int, int x, int y, int f, int s, int n, int a) { if (s_world) add_sprite(mode, x, y, f, s, n, A, B); else orig(t, x, y, f, s, n, a); }
static void __fastcall h_gp(void* t, int, int x, int y, int f, int s, int n) { if (s_world) add_sprite(GP_PLAIN, x, y, f, s, n); else ((gp5)o_gp)(t, x, y, f, s, n); }
static void __fastcall h_trans(void* t, int, int x, int y, int f, int s, int n) { if (s_world) add_sprite(GP_TRANS, x, y, f, s, n); else ((gp5)o_trans)(t, x, y, f, s, n); }
GPHOOK6(h_gplayers, o_gplayers, GP_LAYERS, a, 0)
GPHOOK6(h_transl, o_transl, GP_TRANSL, a, 0)
GPHOOK6(h_pal, o_pal, GP_PAL, 0, a)
static void __fastcall h_pall(void* t, int, int x, int y, int f, int s, int n, int a, int b) { if (s_world) add_sprite(GP_PALL, x, y, f, s, n, a, b); else o_pall(t, x, y, f, s, n, a, b); }

// ---------------------------------------------------------------- lines
static void(__cdecl* o_hline)(int, int, int, int);
static void(__cdecl* o_vline)(int, int, int, int);
static void(__cdecl* o_line)(int, int, int, int, int);
static void add_line(float x0, float y0, float x1, float y1, int c)
{
	if (x0 > x1) std::swap(x0, x1), std::swap(y0, y1);
	s_cur->lines.push_back({ x0, y0, x1, y1, s_unit ? s_foot : -1e6f, s_unit ? *(int16_t*)(s_unit + 0xa5) : 0.f, (uint8_t)c, s_unit ? (uint32_t) * (uint16_t*)(s_unit + 0x14) << 16 ^ (uint32_t) * (uint16_t*)(s_unit + 0x6e) << 5 ^ 1 : 0 });
}
static void __cdecl h_hline(int x0, int y, int x1, int c) { if (s_world) add_line(x0, y + .5f, x1 + 1, y + .5f, c); else if (!g_mousing) o_hline(x0, y, x1, c); }
static void __cdecl h_vline(int x, int y0, int y1, int c) { if (s_world) add_line(x + .5f, y0, x + .5f, y1 + 1, c); else if (!g_mousing) o_vline(x, y0, y1, c); }
static void __cdecl h_line(int x0, int y0, int x1, int y1, int c) { if (s_world || g_mousing) s_unit = g_mousing ? nullptr : s_unit, add_line(x0 + .5f, y0 + .5f, x1 + .5f, y1 + .5f, c); else o_line(x0, y0, x1, y1, c); }

// ---------------------------------------------------------------- the list of things to draw, without the game's limits
#pragma pack(push, 1)
struct ZPoint { // as 4c9ab0 takes it
	uint16_t file, spr;
	uint32_t kind, param;
	uint8_t nat;
	int16_t x, y, sx, sy;
	uint8_t* unit;
	uint16_t lines;
	uint8_t drawn, pad;
};
#pragma pack(pop)
static_assert(sizeof(ZPoint) == 29 || sizeof(ZPoint) == 28, "");
struct ZItem { ZPoint p; float x0, y0, x1, y1; }; // foot, or foot line
static std::vector<ZItem> s_mid;
static std::vector<ZPoint> s_lo[2], s_hi;
#define ZNAT at<uint8_t>(0x836548)

static ZPoint zp(int x, int y, void* unit, int file, int spr, uint32_t kind, uint32_t param)
{
	ZPoint p = {};
	p.file = file, p.spr = spr, p.kind = kind, p.param = param, p.nat = ZNAT, p.x = x, p.y = y, p.unit = (uint8_t*)unit;
	return p;
}
static bool s_plain; // this frame the game draws itself (cfg.on 0)
static void(__cdecl* o_zclear)();
typedef void(__cdecl* fn_z)(int, int, void*, int, int, uint32_t, uint32_t);
static fn_z o_zhi, o_zlo0, o_zlo1;
static void(__cdecl* o_zpoint)(int, int, int, int, void*, int, int, uint32_t, uint32_t);
static void(__cdecl* o_zline)(int, int, int, int, int, int, void*, int, int, uint32_t, uint32_t);
static void __cdecl z_clear() { o_zclear(), s_mid.clear(), s_lo[0].clear(), s_lo[1].clear(), s_hi.clear(); }
static void __cdecl z_hi(int x, int y, void* u, int f, int s, uint32_t k, uint32_t pr) { if (s_plain) return o_zhi(x, y, u, f, s, k, pr); s_hi.push_back(zp(x, y, nullptr, f, s, k, pr)); }
static void __cdecl z_lo0(int x, int y, void* u, int f, int s, uint32_t k, uint32_t pr) { if (s_plain) return o_zlo0(x, y, u, f, s, k, pr); s_lo[0].push_back(zp(x, y, u, f, s, k, pr)); }
static void __cdecl z_lo1(int x, int y, void* u, int f, int s, uint32_t k, uint32_t pr) { if (s_plain) return o_zlo1(x, y, u, f, s, k, pr); s_lo[1].push_back(zp(x, y, u, f, s, k, pr)); }
static void __cdecl z_line(int x0, int y0, int x1, int y1, int x, int y, void* u, int f, int s, uint32_t k, uint32_t pr)
{
	if (s_plain) return o_zline(x0, y0, x1, y1, x, y, u, f, s, k, pr);
	if (k == 0xffff && pr == 0xffff) return; // a piece of ground drawn again over what a ridge hides: our ground does that
	x0 = (int16_t)x0, y0 = (int16_t)y0, x1 = (int16_t)x1, y1 = (int16_t)y1; // (a windmill leaves rubbish above)
	if (x0 > x1) std::swap(x0, x1), std::swap(y0, y1);
	ZItem it = { zp(x, y, u, f, s, k, pr), (float)x0, (float)y0, (float)x1, (float)y1 };
	s_mid.push_back(it);
}
static void __cdecl z_point(int xl, int yl, int x, int y, void* u, int f, int s, uint32_t k, uint32_t pr) { if (s_plain) return o_zpoint(xl, yl, x, y, u, f, s, k, pr); z_line(xl, yl, xl, yl, x, y, u, f, s, k, pr); }

// Who is drawn first: by the foot's y; against a foot line, by the side of it a foot is on. Kahn's algorithm over the
// pairs that involve a line, the lowest y first among the free ones (a loop is cut there too).
void order_items(const std::vector<ZItem>& v, std::vector<int>& out)
{
	const int n = (int)v.size();
	std::vector<int> by(n), need(n, 0);
	std::vector<float> key(n);
	for (int i = 0; i < n; i++) by[i] = i, key[i] = (v[i].y0 + v[i].y1) / 2;
	std::stable_sort(by.begin(), by.end(), [&](int a, int b) { return key[a] < key[b]; });
	std::vector<int> rank(n);
	for (int i = 0; i < n; i++) rank[by[i]] = i;
	std::vector<std::vector<int>> after(n);
	auto line_y = [&](const ZItem& l, float x) { return l.y0 + (l.y1 - l.y0) * (x - l.x0) / (l.x1 - l.x0); };
	std::vector<int> bx(n); // by x0, to find what a line spans
	for (int i = 0; i < n; i++) bx[i] = i;
	std::sort(bx.begin(), bx.end(), [&](int a, int b) { return v[a].x0 < v[b].x0; });
	float widest = 0;
	for (auto& i : v) widest = std::max(widest, i.x1 - i.x0);
	for (int i = 0; i < n; i++) {
		const ZItem& l = v[i];
		if (l.x1 - l.x0 < 4) continue;
		auto it = std::lower_bound(bx.begin(), bx.end(), l.x0 - widest, [&](int a, float x) { return v[a].x0 < x; });
		for (; it != bx.end() && v[*it].x0 <= l.x1; ++it) {
			const int j = *it;
			const ZItem& o = v[j];
			if (j == i || o.x1 < l.x0) continue;
			const bool lj = o.x1 - o.x0 >= 4;
			if (lj && j < i) continue; // two lines: once
			const float x = (std::max(l.x0, o.x0) + std::min(l.x1, o.x1)) / 2;
			const float d = (lj ? line_y(o, x) : (o.y0 + o.y1) / 2) - line_y(l, x);
			const bool of = d != 0 ? d < 0 : j < i;
			after[of ? j : i].push_back(of ? i : j), need[of ? i : j]++;
		}
	}
	std::priority_queue<int, std::vector<int>, std::greater<int>> free_;
	std::vector<char> done(n, 0);
	for (int i = 0; i < n; i++)
		if (!need[i]) free_.push(rank[i]);
	out.clear();
	for (int cut = 0; (int)out.size() < n;) {
		int i;
		if (free_.empty()) {
			while (done[by[cut]]) cut++;
			i = by[cut];
		} else i = by[free_.top()], free_.pop();
		if (done[i]) continue;
		done[i] = 1, out.push_back(i);
		for (int j : after[i])
			if (!--need[j] && !done[j]) free_.push(rank[j]);
	}
}

bool order_check() // (tests) a point behind a slanted foot line comes before it, one before it after, whatever their y
{
	std::vector<ZItem> v(3);
	v[0].x0 = v[0].x1 = 10, v[0].y0 = v[0].y1 = 10; // the line is at 5 there
	v[1].x0 = 0, v[1].y0 = 0, v[1].x1 = 100, v[1].y1 = 50;
	v[2].x0 = v[2].x1 = 90, v[2].y0 = v[2].y1 = 40; // and at 45 there
	std::vector<int> o;
	order_items(v, o);
	return o == std::vector<int>{ 2, 1, 0 };
}

static fn_v o_show;                          // ShowZBuffer
static auto draw_point = (void(__cdecl*)(ZPoint*))0x4c9ab0;
static void item(ZPoint p, float foot, uint8_t kind, float px = 0)
{
	s_unit = p.unit, s_foot = foot, s_kind = kind, s_px = px;
	const size_t n = s_cur->spr.size();
	draw_point(&p); // the painters above record it, with its bars and marks
	if (!p.unit)
		for (size_t i = n; i < s_cur->spr.size(); i++) // things in the air: smoke, shots, fire
			if (kind == SPR_CARD && s_cur->spr[i].file < 68 && s_cur->spr[i].y + s_cur->spr[i].h < foot - 6) s_cur->spr[i].fx |= 4;
	s_unit = nullptr, s_foot = -1e6f;
}
static void __cdecl h_show()
{
	if (!s_world) return;
	((fn_v)0x484dd6)(); // the list the mouse looks things up in
	SetRLCWindow(VIEWX, VIEWY, VIEWNX * 32, VIEWNY * 16, G_PITCH);
	s_parts.clear();
	for (auto& l : s_lo)
		for (auto& p : l) item(p, 0, SPR_DECAL);
	std::vector<int> ord;
	order_items(s_mid, ord);
	std::unordered_map<uint8_t*, float> front; // a building's parts share one plane: its front line
	for (auto& i : s_mid)
		if (i.p.unit && i.p.unit[0x27] & 16) {
			float f = std::max(i.y0, i.y1);
			auto it = front.emplace(i.p.unit, f).first;
			it->second = std::max(it->second, f);
		}
	for (int i : ord) {
		const ZItem& z = s_mid[i];
		float foot = std::max(z.y0, z.y1);
		if (auto it = front.find(z.p.unit); z.p.unit && it != front.end()) foot = it->second;
		item(z.p, foot, SPR_CARD, (z.x0 + z.x1) / 2);
	}
	for (auto& p : s_hi) item(p, -1e6f, SPR_OVER);
}

// ---------------------------------------------------------------- the frame
static fn_v o_field, o_paths, o_ground, o_fogc, o_fogd;
static int s_view[12];                 // the game's own view, while ours is in place
static float ground_height()           // the land's height around the middle of the view
{
	const int16_t* h = at<int16_t*>(0x6406ac);
	const int vil = at<int>(0xafbf70), mth = at<int>(0xafbf78);
	if (!h || vil <= 0) return 0;
	float s = 0;
	for (int j = 0; j < 9; j++)
		for (int i = 0; i < 9; i++) {
			int x = std::clamp(MAPX + VIEWNX * (i + 1) / 10, 0, vil - 1), y = std::clamp(MAPY + VIEWNY * (j + 1) / 10, 0, mth - 1);
			s += h[y * vil + x];
		}
	return std::max(s / 81, 0.f);
}

// a building's pieces, each with its own foot line, stand on one common plane; so do a ship's: no gaps when seen from another angle
static void join_parts(Frame& f)
{
	struct Sum { float foot, w, x0, x1; };
	std::unordered_map<int, Sum> all;
	for (const Spr& s : f.spr)
		if (s.fx & 1 && s.kind == SPR_CARD) {
			Sum& q = all.try_emplace(s.unit, Sum{ 0, 0, 1e9f, -1e9f }).first->second;
			q.foot += s.foot * s.w, q.w += s.w, q.x0 = std::min(q.x0, s.x), q.x1 = std::max(q.x1, s.x + s.w);
		}
	for (Spr& s : f.spr)
		if (s.fx & 1 && s.kind == SPR_CARD) {
			const Sum& q = all[s.unit];
			s.foot = q.foot / q.w, s.px = (q.x0 + q.x1) / 2;
		}
	std::unordered_map<int, const Spr*> hull; // a ship's pennants, each with a foot of its own, stand where its largest part does
	for (const Spr& s : f.spr)
		if (s.fx & 2 && s.unit && s.kind == SPR_CARD) {
			const Spr*& h = hull.try_emplace(s.unit, &s).first->second;
			if (s.w * s.h > h->w * h->h) h = &s;
		}
	for (Spr& s : f.spr)
		if (s.fx & 2 && s.unit && s.kind == SPR_CARD) {
			const Spr& h = *hull[s.unit];
			s.foot = h.foot, s.px = h.px, s.gz = h.gz;
		}
	for (size_t i = 1; i < f.spr.size(); i++) { // a building being placed: its parts, one inside the other's width, stand on one line
		Spr &a = f.spr[i - 1], &b = f.spr[i];
		if (a.kind != SPR_OVER || b.kind != SPR_OVER || a.file != b.file || a.spr == b.spr || a.file < 68) continue;
		const float l = std::max(a.x, b.x), r = std::min(a.x + a.w, b.x + b.w);
		if (r - l < std::min(a.w, b.w) - 4 || std::max(a.y, b.y) > std::min(a.y + a.h, b.y + b.h)) continue;
		const Spr& low = a.foot >= b.foot ? a : b;
		a.foot = b.foot = low.foot, a.px = b.px = low.px, a.gz = b.gz = low.gz;
	}
}

static void copy_map(Frame& f)
{
	const int vil = at<int>(0xafbf70), mth = at<int>(0xafbf78);
	const uint8_t* tm = at<const uint8_t*>(0x637d40);
	const int16_t* hm = at<const int16_t*>(0x6406ac);
	f.tx = std::max(f.wx - 2, 0) & ~1, f.ty = std::max(f.wy - 24, 0);
	f.tw = std::min(f.wx + f.wnx + 4, vil) - f.tx, f.th = std::min(f.wy + f.wny + 24, mth) - f.ty;
	if (!tm || !hm || f.tw <= 0 || f.th <= 0) { f.tw = f.th = 0; return; }
	f.tex.resize(f.tw * f.th), f.hgt.resize(f.tw * f.th), f.water.assign(f.tw * f.th, 0), f.tone.assign(f.tw * f.th, 0);
	const uint8_t *wa = at<const uint8_t*>(0x2619e50), *to = at<const uint8_t*>(0x2619e48);
	const int ws = at<int>(0xafbf7c);
	for (int y = 0; y < f.th; y++) {
		memcpy(&f.tex[y * f.tw], tm + (f.ty + y) * vil + f.tx, f.tw);
		memcpy(&f.hgt[y * f.tw], hm + (f.ty + y) * vil + f.tx, f.tw * 2);
		const int n = std::min(f.tw, ws - f.tx);
		if (wa && to && f.ty + y < ws && n > 0) memcpy(&f.water[y * f.tw], wa + (f.ty + y) * ws + f.tx, n), memcpy(&f.tone[y * f.tw], to + (f.ty + y) * ws + f.tx, n);
	}
	static std::shared_ptr<Tiles> tiles;
	f.map_id = (uint32_t)(uintptr_t)tm ^ vil << 8 ^ s_map_loads << 20;
	static uint32_t have = ~0u;
	if (have != f.map_id) {
		have = f.map_id;
		tiles = std::make_shared<Tiles>();
		Tiles& t = *tiles;
		const uint8_t* at_ = at<const uint8_t*>(0x6384a8);
		t.n = std::min(at<int>(0x637f8c), 256);
		t.px.resize((size_t)t.n * 4096);
		for (int i = 0; i < t.n; i++)
			for (int y = 0; y < 64; y++)
				for (int x = 0; x < 64; x++) {
					const PALETTEENTRY p = G_PALETTE[at_[((i & 3) << 6) + ((i >> 2) << 14) + y * 256 + x]];
					t.px[(size_t)i * 4096 + y * 64 + x] = p.peRed | p.peGreen << 8 | p.peBlue << 16 | 0xff000000u;
				}
		memcpy(t.variant, (void*)0x6406bc, 1024), memcpy(t.rnd, (void*)0x6383a8, 256), memcpy(t.flags, (void*)0x640ae8, 512);
	}
	f.tiles = tiles;
}

static void copy_fog(Frame& f)
{
	// fog: 4 cells a value, 3 values of margin
	const uint16_t* fg = at<const uint16_t*>(0x70b71c);
	const int fs = at<int>(0x6c3a04);
	f.fx = std::max(f.wx / 4 - 1, 0), f.fy = std::max(f.wy / 4 - 1, 0);
	f.fw = std::min((f.wx + f.wnx) / 4 + 3, fs - 4) - f.fx, f.fh = std::min((f.wy + f.wny) / 4 + 3, fs - 4) - f.fy;
	if (!fg || f.fw <= 0 || f.fh <= 0) { f.fw = f.fh = 0; return; }
	f.fog.resize(f.fw * f.fh);
	const uint8_t* lut = (const uint8_t*)0x6ff71c;
	for (int y = 0; y < f.fh; y++)
		for (int x = 0; x < f.fw; x++) {
			const int v = fg[(f.fy + y + 3) * fs + f.fx + x + 3];
			f.fog[y * f.fw + x] = v >= 1500 ? 5 : lut[1500 - v];
		}
}

bool sprite_solid(const Spr& s, int x, int y)
{
	if (x < 0 || y < 0 || x >= s.w || y >= s.h || (size_t)s.mask >= s_masks.size()) return false;
	const int i = y * s.w + x;
	return s_masks[s.mask][i >> 3] >> (i & 7) & 1;
}
bool sprite_pixels(int file, int spr, std::vector<uint32_t>& px, int& w, int& h, int& ox, int& oy)
{
	s_keep = &px;
	const Img m = image(GP_PLAIN, file, spr, 0, 1, 1); // (keys of its own)
	s_keep = nullptr;
	w = m.w + 2, h = m.h + 2, ox = m.ox - 1, oy = m.oy - 1;
	return m.ok && px.size() == (size_t)w * h;
}
Frame* record_current() { return s_cur.get(); }

static void view_swap() // the game's view and screen <-> the recorded window
{
	int* const g[] = { &MAPX, &MAPY, &VIEWNX, &VIEWNY, &VIEWX, &VIEWY, (int*)&G_SCREEN, &G_PITCH, &SCRY, &G_LX, &G_LY, &SCRW };
	for (int i = 0; i < 12; i++) std::swap(*g[i], s_view[i]);
	mouse_swap();
}
static bool s_paused;
bool record_pause() // the game handles window messages while it draws: they need its own numbers
{
	if (!s_world || s_paused) return false;
	return view_swap(), s_paused = true;
}
void record_resume() { view_swap(), s_paused = false; }

static void begin_world()
{
	if (s_masks_dead) s_masks_dead = false, s_masks.clear(), s_img.clear();
	auto f = s_cur = std::make_shared<Frame>();
	LARGE_INTEGER q, hz;
	QueryPerformanceCounter(&q), QueryPerformanceFrequency(&hz);
	f->t = double(q.QuadPart) / hz.QuadPart;
	f->world = true;
	f->lx = G_LX, f->ly = G_LY;
	f->mx = MAPX, f->my = MAPY, f->vx = VIEWNX, f->vy = VIEWNY;
	f->msx = MSX, f->msy = MSY;
	if (s_file.empty()) {
		const char* const* names = at<const char* const*>(0x7117d8);
		const int n = at<int>(0x7117c4);
		auto is = [&](int i, std::initializer_list<const char*> l) { for (auto k : l) if (!strncmp(names[i], k, strlen(k))) return true; return false; };
		for (int i = 0; i < n; i++) s_file.push_back(i > 80 ? 0 : is(i, { "DFIRE", "OGON" }) ? 1 : is(i, { "DIM", "PU" }) ? 6 : is(i, { "SMOKE", "SMALL", "SHLEIF" }) ? 2 : 0); // (later files: units)
	}
	static uint32_t pal;
	uint32_t ph = 0;
	for (int i = 0; i < 256; i++) ph = ph * 31 + *(uint32_t*)&G_PALETTE[i];
	static float grit = -1;
	if (ph != pal || grit != cfg.smooth_art) pal = ph, grit = cfg.smooth_art, s_map_loads++, atlas_reset(); // new colours
	const float g = ground_height();
	s_ground += (g - s_ground) * (fabsf(g - s_ground) > 120 ? 1.f : 0.25f);
	f->ground = s_ground;
	int x0, y0, x1, y1;
	Camera c = camera_for(f->mx, f->my, f->vx, f->vy, s_ground, g_aspect);
	c.dist *= std::max(1.f, g_zoom / cfg.zoom); // zooming out: what will be in sight
	camera_window(c, x0, y0, x1, y1);
	if (const int16_t* hm = at<const int16_t*>(0x6406ac)) { // valleys show more of the map
		const int vil = at<int>(0xafbf70), mth = at<int>(0xafbf78);
		int low = 9999;
		for (int j = std::max(y0 - 12, 0); j < std::min(y1, mth); j += 3)
			for (int i = std::max(x0 - 12, 0); i < std::min(x1 + 12, vil); i += 3) low = std::min<int>(low, hm[j * vil + i]);
		camera_window(c, x0, y0, x1, y1, low * ZTRUE);
	}
	x0 = std::clamp(x0, 1, MSX - 8), y0 = std::clamp(y0, 1, MSY - 8);
	x1 = std::clamp(x1, x0 + 8, MSX + 1), y1 = std::clamp(y1, y0 + 8, MSY + 1);
	f->wx = x0, f->wy = y0, f->wnx = x1 - x0, f->wny = y1 - y0;
	const int w = f->wnx * 32, h = f->wny * 16;
	s_fp = w;
	s_flat.assign((size_t)w * (h + 4), KEY);
	mouse_find(*f);
	const int v[] = { x0, y0, f->wnx, f->wny, 0, 0, (int)s_flat.data(), w, h, w, h, w };
	memcpy(s_view, v, sizeof v);
	view_swap();
	s_world = true, s_unit = nullptr, s_foot = -1e6f, s_kind = SPR_OVER;
}

static void end_world()
{
	if (!s_world) return;
	s_world = false;
	view_swap();
	SetRLCWindow(0, 0, G_LX, G_LY, G_PITCH);
	for (int y = 0; y < G_LY; y++) memset(G_SCREEN + y * G_PITCH, KEY, G_LX); // from here on: the interface
	Frame& f = *s_cur;
	for (size_t i = 0; i < s_flat.size() && !f.flat_used; i += 8) f.flat_used = *(uint64_t*)&s_flat[i] != 0x0101010101010101ull * KEY;
	if (f.flat_used) f.flat.assign(s_flat.begin(), s_flat.begin() + (size_t)s_fp * f.wny * 16);
	join_parts(f);
	copy_map(f);
}

static std::string s_sheet;
static int s_sheet_file = -1;
void record_sheet(const char* path, int file) { s_sheet = path, s_sheet_file = file; }
static void sheet(int file)
{
	const int count = at<const uint16_t*>(0x7117dc)[file];
	const int W = 1600, H = 1200;
	std::vector<uint8_t> out(W * H * 3, 60);
	int x = 0, y = 0, row = 0, n = 0;
	for (; n < count; n++) {
		size_t k;
		{ std::lock_guard<std::mutex> l(s_mx); k = s_up.size(); }
		const Img m = image(GP_PLAIN, file, n, 0, 0, 0);
		std::lock_guard<std::mutex> l(s_mx);
		if (!m.ok || s_up.size() <= k) continue;
		const SprUpload& u = s_up.back();
		if (x + u.w > W) x = 0, y += row, row = 0;
		if (y + u.h > H) break;
		for (int j = 0; j < u.h; j++)
			for (int i = 0; i < u.w && i < W; i++)
				for (int c = 0; c < 3; c++) {
					uint8_t& o = out[((y + j) * W + x + i) * 3 + c];
					const uint32_t p = u.px[(size_t)j * u.w + i];
					o = (uint8_t)((o * (255 - (p >> 24)) + (p >> c * 8 & 255) * (p >> 24)) / 255);
				}
		x += u.w, row = std::max<int>(row, u.h);
	}
	stbi_write_png(s_sheet.c_str(), W, H, 3, out.data(), W * 3);
	logf("sheet of GP %d: %d pictures", file, n);
}

static void __cdecl h_field() // GFieldShow
{
	if (s_sheet_file >= 0) sheet(std::exchange(s_sheet_file, -1));
	if (!g_hd || s_plain || !at<uint8_t>(0x5e4df0)) { o_field(); return; }
	begin_world();
	o_field();
	end_world(); // (normally done already)
}
static void __cdecl h_ground() { if (!s_world) o_ground(); }
static void __cdecl h_paths() { o_paths(); end_world(); }        // the last thing on the ground; the interface follows
static void __cdecl h_fogc()                                      // the fog's drawing: ours
{
	if (!s_cur) { o_fogc(); return; }
	copy_fog(*s_cur); // (called only when there is fog)
	at<int>(0x6f9b14) = (MSX >> 2) + 3, at<int>(0x6f9b18) = (MSY >> 2) + 3; // what units may reveal: it sets this too
}
static void __cdecl h_fogd() { if (!s_cur) o_fogd(); }
static void __cdecl h_show0() { if (s_world) h_show(); else o_show(); }

bool record_world() { return s_cur != nullptr; }
bool record_shown_world() { std::lock_guard<std::mutex> l(s_mx); return s_last && s_last->world; }
void record_frame_done()
{
	static uint32_t no;
	std::shared_ptr<Frame> f = s_cur;
	s_cur = nullptr;
	if (!f) { // no battlefield drawn, but still there around a dialog: the last one
		const auto last = scene_latest();
		int keys = 0;
		if (last && last->world && last->lx == G_LX && last->ly == G_LY)
			for (int y = 0; y < G_LY; y++) keys += (int)std::count(G_SCREEN + y * G_PITCH, G_SCREEN + y * G_PITCH + G_LX, KEY);
		if (keys > 200) f = std::make_shared<Frame>(*last);
		else f = std::make_shared<Frame>(), f->lx = G_LX, f->ly = G_LY;
		LARGE_INTEGER q, hz;
		QueryPerformanceCounter(&q), QueryPerformanceFrequency(&hz);
		f->t = double(q.QuadPart) / hz.QuadPart;
	}
	f->no = ++no;
	if (s_plain != !cfg.on) s_plain = !cfg.on, z_clear();
	memcpy(f->pal, g_shown_pal, sizeof f->pal);
	f->ui.resize((size_t)f->lx * f->ly);
	for (int y = 0; y < f->ly; y++) memcpy(&f->ui[(size_t)y * f->lx], G_SCREEN + y * G_PITCH, f->lx);
	std::lock_guard<std::mutex> l(s_mx);
	s_last = f;
}

std::shared_ptr<Frame> scene_latest() { std::lock_guard<std::mutex> l(s_mx); return s_last; }
void scene_uploads(std::vector<SprUpload>& out, bool& reset)
{
	std::lock_guard<std::mutex> l(s_mx);
	out.swap(s_up);
	s_up.clear();
	reset = s_reset, s_reset = false;
}

void record_init()
{
	auto h = [](uint32_t a, auto to, int n) { return hook(a, (void*)to, n); };
	o_field = (fn_v)h(0x4e66f3, h_field, 9);
	o_ground = (fn_v)h(0x44669e, h_ground, 8);
	o_show = (fn_v)h(0x4c9fc0, h_show0, 5);
	o_paths = (fn_v)h(0x536450, h_paths, 5);
	o_fogc = (fn_v)h(0x47924f, h_fogc, 9);
	o_fogd = (fn_v)h(0x479670, h_fogd, 6);
	o_zclear = (fn_v)h(0x4c91c0, z_clear, 6), o_zhi = (fn_z)h(0x4c91f0, z_hi, 10), o_zlo0 = (fn_z)h(0x4c9280, z_lo0, 10), o_zlo1 = (fn_z)h(0x4c9320, z_lo1, 10);
	*(void**)&o_zpoint = h(0x4c93b0, z_point, 7), *(void**)&o_zline = h(0x4c9670, z_line, 8);
	o_gp = (gp6)h(0x47f871, h_gp, 6);
	o_gplayers = (gp6)h(0x4805dc, h_gplayers, 6);
	o_trans = (gp6)h(0x4813db, h_trans, 6);
	o_transl = (gp6)h(0x481a11, h_transl, 6);
	o_pal = (gp6)h(0x4822c7, h_pal, 6);
	o_pall = (gp7)h(0x482d60, h_pall, 6);
	o_hline = (void(__cdecl*)(int, int, int, int))h(0x401000, h_hline, 6);
	o_vline = (void(__cdecl*)(int, int, int, int))h(0x401104, h_vline, 6);
	o_line = (void(__cdecl*)(int, int, int, int, int))h(0x401307, h_line, 6);
	g_hd = true;
	input_init();
}
