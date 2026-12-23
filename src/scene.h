// What one game frame looks like, handed from the game's thread to the renderer's.
// Coordinates: X east, Y south in map pixels (32 a cell both ways), Z up in the game's height units, which are screen
// pixels of its 30 degree view: true height = Z * ZTRUE. The game draws a point at sx = X, sy = Y/2 - Z (minus the scroll).
#pragma once
#include "coshd.h"
#include <memory>

constexpr float ZTRUE = 1.1547005f; // 1 / cos 30

enum SprKind : uint8_t { SPR_CARD, SPR_DECAL, SPR_OVER }; // stands at its foot; lies on the ground; drawn over everything
struct Spr {
	float x, y;          // the picture's top left corner, window pixels of the game's projection (window origin: Frame::wx, wy)
	float foot;          // where it stands: window y of the ground point under it (height 0)
	float px, gz;        // the window x of that point, the land's height there (game units)
	uint16_t u, v, w, h; // in the atlas
	uint8_t layer, kind, nat, fx; // fx: 1 building, 2 unit, 4 in the air (projectile, smoke, fire), 8 glows, 16 smoke, 32 a gun's
	float ex, ey, emit;  // the middle of its fire coloured pixels, how many
	uint32_t uid;        // unit serial and part, 0: not a unit
	uint16_t file, spr;
	uint16_t unit;       // its index + 1
	int mask;            // sprite_solid()
};
struct Line {            // health bars, selection corners, formation marks, paths
	float x0, y0, x1, y1;
	float foot, gz;      // foot < -9e5: on the ground
	uint8_t col;
	uint32_t uid;
};
struct Tiles {            // the ground's textures
	int n = 0;
	std::vector<uint32_t> px; // 64 x 64 each
	uint8_t variant[1024], rnd[256];
	uint16_t flags[256];
};
struct SprUpload { uint16_t u, v, w, h; uint8_t layer; std::vector<uint32_t> px; };

struct Frame {
	uint32_t no = 0;
	double t = 0;                 // seconds
	bool world = false;           // a battlefield is shown
	int lx = 0, ly = 0;           // the game's resolution
	float mx = 0, my = 0;         // scroll (cells) of the game's own view
	int vx = 0, vy = 0;           // its size in cells
	int wx = 0, wy = 0, wnx = 0, wny = 0; // the recorded window, cells
	int msx = 0, msy = 0;         // map size, cells
	uint32_t pal[256];
	std::vector<Spr> spr;         // in drawing order: decals, cards, over
	std::vector<Line> lines;
	std::vector<uint8_t> flat;    // everything else drawn on the battlefield, window pixels; KEY: nothing
	bool flat_used = false;
	std::vector<uint8_t> ui;      // lx * ly, KEY: battlefield
	// the map under the window: tx,ty..: vertices; cells for water
	int tx = 0, ty = 0, tw = 0, th = 0;
	std::vector<uint8_t> tex;
	std::vector<int16_t> hgt;
	std::vector<uint8_t> water, tone; // depth (>= 128 water), light patches
	int fx = 0, fy = 0, fw = 0, fh = 0;
	std::vector<uint8_t> fog;     // 128 map pixels a texel: 5 seen .. 96 and more black
	uint32_t map_id = 0;          // changes with the map
	std::shared_ptr<Tiles> tiles;
	float ground = 0;             // the land's height under the view, eased
};

constexpr uint8_t KEY = 253; // the palette index that means "nothing here" in Frame::flat and Frame::ui (a magenta the art doesn't use)
constexpr int ATLAS = 4096, ATLAS_LAYERS = 3;

// record.cpp
void record_init();

void record_sheet(const char* path, int file); // (tests) all pictures of a GP file as a PNG, at the next frame
bool record_shown_world();                             // the last picture was a battlefield
bool record_world();                                   // the frame at hand shows a battlefield
void record_frame_done();                              // the picture is complete: publish
std::shared_ptr<Frame> scene_latest();                 // renderer's thread
void scene_uploads(std::vector<SprUpload>& out, bool& reset);
bool sprite_solid(const Spr& s, int x, int y);         // (game's thread)
bool sprite_pixels(int file, int spr, std::vector<uint32_t>& px, int& w, int& h, int& ox, int& oy); // the first time only
Frame* record_current();                               // the frame being put together
extern bool g_hd;
extern float g_zoom;   // eases toward cfg.zoom
extern float g_aspect; // of the picture shown

// camera.cpp: shared by the recorder (which cells are in sight) and the renderer, the mouse
struct Camera {
	float tx, ty, tz;       // looks at (map pixels, true height)
	float pitch, fov, dist; // radians, map pixels
	float aspect;
};
Camera camera_for(float mx, float my, int vx, int vy, float ground, float aspect);
void camera_window(const Camera& c, int& x0, int& y0, int& x1, int& y1, float low = 1e9f); // cells

// input.cpp
bool pick_ground(const Frame& f, float mx, float my, float& wx, float& wy, bool objects = false); // (tests) the window pixel of the ground at a mouse position
extern bool g_mousing;           // the game is handling the mouse on the battlefield: what it draws is the mark of an order
void input_init();
void mouse_find(const Frame& f); // where the mouse points on the ground, in the recorded window
void mouse_swap();               // the game's mouse position <-> that
bool order_check();              // (tests)
bool record_pause();             // around the handling of a window message
void record_resume();
bool g_ui_at(int x, int y);      // the interface covers this pixel of it

// window.cpp
void window_init();
void window_created(HWND h);
void game_to_window(int& x, int& y);
void window_frame();             // (the game's thread) a picture is complete
void window_refresh_mode();      // cfg.fullscreen changed

// menu.cpp
extern bool g_menu;
void menu_open(bool on);
bool menu_message(UINT m, WPARAM w, LPARAM l);
void menu_frame(int w, int h, float fps);
