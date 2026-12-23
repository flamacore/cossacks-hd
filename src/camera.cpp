// The perspective camera: looks north and down at the point the game's own view is centred on, from the distance at
// which that point keeps its size on screen.
#include "scene.h"
#include "config.h"
#include <algorithm>
#include <cmath>

float g_zoom = 1;

Camera camera_for(float mx, float my, int vx, int vy, float ground, float aspect)
{
	Camera c;
	c.pitch = std::clamp(cfg.pitch, 25.f, 80.f) / 57.29578f;
	c.fov = std::clamp(cfg.fov, 5.f, 70.f) / 57.29578f;
	c.aspect = aspect;
	c.tx = mx * 32 + vx * 16;
	c.ty = my * 32 + vy * 16 + 2 * ground; // the ground point in the middle of the game's view: sy = Y/2 - Z
	c.tz = ground * ZTRUE;
	c.dist = vy * 8 / tanf(c.fov / 2) / g_zoom;
	return c;
}

// the cells in sight (what the game must gather), with room for tall things below the view and at its sides
void camera_window(const Camera& c, int& x0, int& y0, int& x1, int& y1, float low)
{
	float h = c.dist * sinf(c.pitch), deep = h + std::max(c.tz - low, 0.f), // over the lowest land in sight
		 back = c.dist * cosf(c.pitch);
	float top = std::max(c.pitch - c.fov / 2, 4 / 57.29578f), bot = c.pitch + c.fov / 2;
	float far_ = std::min(deep / tanf(top), 6000.f), near_ = h / tanf(std::min(bot, 1.55f));
	if (bot > 1.5708f) near_ = h / tanf(bot); // sees behind itself
	float half = sqrtf(deep * deep + far_ * far_) * cosf(c.pitch - top) * tanf(c.fov / 2) * c.aspect;
	float eye = c.ty + back;
	x0 = (int)floorf((c.tx - half) / 32) - 3, x1 = (int)ceilf((c.tx + half) / 32) + 3;
	y0 = (int)floorf((eye - far_) / 32) - 3, y1 = (int)ceilf((eye - near_) / 32) + 16;
}
