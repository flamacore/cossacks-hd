// Settings: cossacks-hd.ini (menu.cpp reads, writes and shows them).
#pragma once
struct Config {
	int on = 1;               // off: the game's own picture
	int fullscreen = 1;       // 1 borderless at the monitor's size, 0 a window
	int vsync = 1;
	float render_scale = 1;   // 3D resolution relative to the window
	float pitch = 34, fov = 34, zoom = 1; // the camera: degrees down, field of view, zoom
	int smooth = 1;           // moving things and scrolling between two of the game's steps
	float sun = 1.0f, sun_elevation = 38, sun_azimuth = 60; // azimuth: clockwise from north
	int shadows = 2;          // sun shadow map: 0 off, 1 2048, 2 4096
	float shadow_strength = 0.62f, shadow_softness = 1.0f;
	int game_shadows = 0;     // 1: keep the shadows painted into the sprites
	float ao = 0.8f, ao_radius = 60, contact = 0.55f;
	float lights = 1.0f, bloom = 0.35f, shafts = 0.35f, haze = 0.35f;
	float exposure = 1.0f, contrast = 1.05f, saturation = 1.08f, dof = 0.5f;
	int taa = 1;
	float sharpen = 0.35f;
	float detail = 1.0f;      // fine structure added to the ground
	float wave_height = 1.0f, foam = 1.0f, water_clarity = 1.0f;
	float relief = 1.0f, smooth_art = 0.6f; // smooth_art: the palette's speckles evened out
	int rt = 1, rt_shadows = 1, rt_ao = 1, rt_rays = 2;
	float rt_scale = 0.5f, rt_gi = 1.0f, rt_reflections = 1.0f, rt_ao_radius = 90;
	int dlss = 2;             // 1 DLAA, 2 quality ..
	int dlss5 = 0;            // the neural rendering model on the result (unofficial; the player brings nvngx_dlssnr.dll)
	float nr_strength = 1.17f, nr_colour = 1.0f, nr_guard = 4.872f, nr_intensity = 1.532f, nr_structure = 1.84f, nr_tone = 1.989f;
	int nr_style = 1, nr_preset = 2, nr_scale = 77;
	int debug = 0;
};
extern Config cfg;

struct Opt { const char *key, *label, *help; float lo, hi; int Config::*i; float Config::*f; const char* items; }; // key null: a heading
extern const Opt OPTS[];
extern const int N_OPTS;
void config_load();
void config_save();
bool config_set(const char* key, float v);
