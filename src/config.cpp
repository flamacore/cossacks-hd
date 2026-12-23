// The settings: their table, cossacks-hd.ini in the game's folder.
#include "coshd.h"
#include "config.h"
#include <algorithm>

Config cfg;
#define I(k, label, help, lo, hi, items) { #k, label, help, lo, hi, &Config::k, nullptr, items }
#define F(k, label, help, lo, hi) { #k, label, help, lo, hi, nullptr, &Config::k, nullptr }
#define H(label) { nullptr, label, nullptr, 0, 0, nullptr, nullptr, nullptr }
const Opt OPTS[] = {
	H("Picture"),
	I(on, "HD picture", "Off: the game's own flat picture (Ctrl+Shift+O switches)", 0, 1, nullptr),
	I(fullscreen, "Fullscreen", "Borderless at the monitor's size, or a window (Alt+Enter)", 0, 1, nullptr),
	I(vsync, "V-sync", nullptr, 0, 1, nullptr),
	F(render_scale, "3D resolution", "Relative to the window", .5f, 2),
	I(dlss, "NVIDIA DLSS", "Needs an RTX card", 0, 5, "Off\0DLAA\0Quality\0Balanced\0Performance\0Ultra performance\0"),
	I(dlss5, "DLSS 5 neural rendering", "Unofficial; needs nvngx_dlssnr.dll in the game folder", 0, 1, nullptr),
	I(taa, "Anti-aliasing (TAA)", "When DLSS is off or missing", 0, 1, nullptr),
	F(sharpen, "Sharpening", nullptr, 0, 1),
	I(smooth, "Smooth motion", "Units and scrolling between two of the game's steps", 0, 1, nullptr),
	F(smooth_art, "Smooth art", "Evens out the palette's speckles in sprites and ground", 0, 1),
	H("Camera"),
	F(pitch, "Angle", "Degrees down; the original art is drawn at 30", 25, 60),
	F(fov, "Field of view", "Larger: stronger perspective", 10, 60),
	F(zoom, "Zoom", nullptr, .6f, 2.5f),
	H("Ray tracing"),
	I(rt, "Ray tracing", "Needs a card with DirectX ray tracing", 0, 1, nullptr),
	I(rt_shadows, "Traced sun shadows", nullptr, 0, 1, nullptr),
	I(rt_ao, "Traced ambient occlusion", nullptr, 0, 1, nullptr),
	F(rt_gi, "Bounced light", nullptr, 0, 2),
	F(rt_reflections, "Water reflections", nullptr, 0, 2),
	F(rt_ao_radius, "Occlusion reach", nullptr, 20, 300),
	I(rt_rays, "Rays per pixel", nullptr, 1, 8, nullptr),
	F(rt_scale, "Tracing resolution", nullptr, .25f, 1),
	H("DLSS 5"),
	F(nr_strength, "Strength", nullptr, 0, 2),
	F(nr_colour, "Colour", "How much of the model's colour (0: only its detail)", 0, 2),
	F(nr_guard, "Brightening cap", nullptr, 1, 8),
	I(nr_style, "Style", nullptr, 0, 2, "Default\0Natural\0Cinematic\0"),
	I(nr_preset, "Model preset", nullptr, 0, 3, nullptr),
	F(nr_intensity, "Intensity", nullptr, 0, 3),
	F(nr_structure, "Structure", nullptr, 0, 3),
	F(nr_tone, "Tone", nullptr, 0, 3),
	I(nr_scale, "Model resolution %", nullptr, 33, 100, nullptr),
	H("Light and shadow"),
	F(sun, "Sunlight", nullptr, 0, 2),
	F(sun_elevation, "Sun height", nullptr, 10, 85),
	F(sun_azimuth, "Sun direction", "Clockwise from the top of the map", 0, 360),
	I(shadows, "Sun shadows", nullptr, 0, 2, "Off\0Medium\0High\0"),
	F(shadow_strength, "Shadow strength", nullptr, 0, 1),
	F(shadow_softness, "Shadow softness", nullptr, .3f, 4),
	I(game_shadows, "The art's own shadows", "Painted into the sprites", 0, 1, nullptr),
	F(contact, "Contact shadows", "Where things meet the ground", 0, 1),
	F(ao, "Ambient occlusion", nullptr, 0, 2),
	F(ao_radius, "Occlusion size", nullptr, 10, 200),
	F(lights, "Fire and gun light", nullptr, 0, 3),
	F(relief, "Sprite relief", nullptr, 0, 2),
	H("Ground and water"),
	F(detail, "Ground detail", nullptr, 0, 2),
	F(wave_height, "Waves", nullptr, 0, 2.5f),
	F(foam, "Foam", nullptr, 0, 2),
	F(water_clarity, "Water clarity", nullptr, .2f, 3),
	H("Atmosphere"),
	F(exposure, "Exposure", nullptr, .5f, 2),
	F(contrast, "Contrast", nullptr, .7f, 1.5f),
	F(saturation, "Saturation", nullptr, 0, 2),
	F(bloom, "Bloom", nullptr, 0, 1.5f),
	F(shafts, "Sun shafts", nullptr, 0, 1.5f),
	F(haze, "Haze", nullptr, 0, 1.5f),
	F(dof, "Depth of field", nullptr, 0, 2),
};
const int N_OPTS = sizeof OPTS / sizeof *OPTS;

static float get(const Opt& o) { return o.i ? (float)(cfg.*o.i) : cfg.*o.f; }
bool config_set(const char* key, float v)
{
	if (!strcmp(key, "debug")) { cfg.debug = (int)v; return true; }
	for (const Opt& o : OPTS)
		if (o.key && !strcmp(o.key, key)) {
			if (!(v == v)) return false;
			v = std::clamp(v, o.lo, o.hi);
			if (o.i) cfg.*o.i = (int)v; else cfg.*o.f = v;
			return true;
		}
	return false;
}
static std::string ini() { return std::string(g_dir) + "cossacks-hd.ini"; }
void config_load()
{
	FILE* f = fopen(ini().c_str(), "r");
	if (!f) { // first start: at 4K the upscaler earns its keep, below that the native picture is sharper
		DEVMODEA m = { };
		m.dmSize = sizeof m;
		if (EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &m)) cfg.dlss = m.dmPelsHeight > 1500 ? 2 : 1;
	}
	if (!f) { config_save(); return; }
	char line[256], key[64];
	float v;
	while (fgets(line, sizeof line, f))
		if (sscanf(line, " %63[a-z0-9_] = %f", key, &v) == 2 && !config_set(key, v)) logf("ini: unknown setting %s", key);
	fclose(f);
}
void config_save()
{
	FILE* f = fopen(ini().c_str(), "w");
	if (!f) { logf("can't write %s", ini().c_str()); return; }
	fprintf(f, "; Cossacks HD: Ctrl+O opens these settings in the game\n");
	for (const Opt& o : OPTS)
		if (!o.key) fprintf(f, "\n; %s\n", o.label);
		else fprintf(f, "%s = %g\n", o.key, get(o));
	fclose(f);
}
