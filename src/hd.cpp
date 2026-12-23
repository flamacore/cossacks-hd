// The battlefield in 3D: the ground from the game's height and texture maps, shaded per pixel; the sea; the game's
// sprites as upright cards (what lies on the ground as decals) in the game's own drawing order; then the lighting of
// poptb-hd (passes.h) over the result: sun with a shadow map, ambient occlusion, point lights, haze, bloom, shafts,
// depth of field, and TAA or DLSS.
#include "gfx.h"
#include "passes.h"
#include "rt.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <unordered_map>

struct V3 { float x, y, z; };
static V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
static V3 norm(V3 a) { float l = sqrtf(dot(a, a)); return l > 0 ? a * (1 / l) : V3{ 0, 0, 1 }; }

#include "body.h"

// ---------------------------------------------------------------- shaders of the scene
// The map: X east, Y south, Z up, map pixels.
static const char* SCENE = R"(#version 460 core
uniform vec4 u_eye;    // map position, time
uniform vec4 u_cam;    // sin and cos of the pitch, focal length (px), near
uniform vec4 u_view;   // target size, jitter (ndc)
vec3 toView(vec3 w, vec3 eye, vec2 sc)
{
	vec3 d = w - eye;
	return vec3(d.x, -d.y * sc.x + d.z * sc.y, -d.y * sc.y - d.z * sc.x);
}
vec3 toView(vec3 w) { return toView(w, u_eye.xyz, u_cam.xy); }
vec3 dirView(vec3 d) { return vec3(d.x, -d.y * u_cam.x + d.z * u_cam.y, -d.y * u_cam.y - d.z * u_cam.x); }
vec4 clip(vec3 v) { return vec4(v.xy * u_cam.z * 2.0 / u_view.xy + u_view.zw * v.z, u_cam.w, v.z); }
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
vec2 hash2(vec2 p) { vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973)); q += dot(q, q.yzx + 33.33); return fract((q.xx + q.yz) * q.zy); }
float vnoise(vec2 p)
{
	vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}
float fbm(vec2 p)
{
	float s = 0.0, a = 0.5;
	for (int k = 0; k < 4; k++) s += a * vnoise(p), p = p * 2.03 + vec2(17.1, 5.3), a *= 0.5;
	return s;
}
)";

// the land's height: the game's triangles, a little rounded
static const char* HEIGHT = R"(
layout(binding = 0) uniform isampler2D u_hgt;  // vertices: X = 32 i, Y = 32 row - 16 (i odd)
const float ZT = 1.1547005;
float hv(ivec2 v) { return float(texelFetch(u_hgt, clamp(v, ivec2(0), textureSize(u_hgt, 0) - 1), 0).r); }
// the triangle a map point is in: its vertices and weights
void triangleAt(vec2 p, out ivec2 v[3], out vec3 w)
{
	float c = floor(p.x / 64.0), fx = p.x - 64.0 * c;
	float bend = 16.0 * (1.0 - abs(fx - 32.0) / 32.0);
	float r = floor((p.y + bend) / 32.0), y = p.y - 32.0 * r;
	int i = 2 * int(c), j = int(r);
	bool left = fx < 32.0;
	float x = left ? fx : 64.0 - fx;      // mirrored: from the outer edge
	int o = left ? i : i + 2;
	if (y < x * 0.5) { // outer top, middle top, middle bottom
		v[0] = ivec2(o, j), v[1] = ivec2(i + 1, j), v[2] = ivec2(i + 1, j + 1);
		w.x = 1.0 - x / 32.0;
		w.z = (y + x * 0.5) / 32.0;      // on x = 32: from -16 to 16
		w.y = 1.0 - w.x - w.z;
	} else {           // outer top, outer bottom, middle bottom
		v[0] = ivec2(o, j), v[1] = ivec2(o, j + 1), v[2] = ivec2(i + 1, j + 1);
		w.z = x / 32.0;
		w.y = (y - x * 0.5) / 32.0;
		w.x = 1.0 - w.y - w.z;
	}
}
float height1(vec2 p)
{
	ivec2 v[3];
	vec3 w;
	triangleAt(p, v, w);
	return (hv(v[0]) * w.x + hv(v[1]) * w.y + hv(v[2]) * w.z) * ZT;
}
float landHeight(vec2 p)
{
	return height1(p) * 0.4 + 0.15 * (height1(p + vec2(20, 0)) + height1(p - vec2(20, 0)) + height1(p + vec2(0, 20)) + height1(p - vec2(0, 20)));
}
)";

static const char* GROUND_VS = R"(
uniform vec4 u_grid; // origin, step
uniform ivec2 u_cells;
#ifdef SHADOW
uniform mat4 u_lmat;
#else
out vec3 v_w;
out vec3 v_n;
#endif
void main()
{
	vec2 p = u_grid.xy + vec2(gl_VertexID >> 1, gl_InstanceID + (gl_VertexID & 1)) * u_grid.z;
	float h = landHeight(p);
#ifdef SHADOW
	gl_Position = u_lmat * vec4(p, h, 1.0);
#else
	v_n = vec3(landHeight(p - vec2(16, 0)) - landHeight(p + vec2(16, 0)), landHeight(p - vec2(0, 16)) - landHeight(p + vec2(0, 16)), 32.0);
	v_w = vec3(p, h);
	gl_Position = clip(toView(v_w));
#endif
}
)";

// The ground's picture at a map point: the three textures of its triangle, each shifted at random per vertex so that no
// tile repeats, blended along noise and by which one is higher there (lighter), where the game used stencils.
static const char* GROUND_LIB = R"(
layout(binding = 1) uniform usampler2D u_tex;       // texture per vertex
layout(binding = 2) uniform sampler2DArray u_tiles;
layout(binding = 3) uniform usampler2D u_tinfo;     // per texture: 4 variants, random shift, flags
uniform float u_detail;
vec3 groundAt(vec2 p, vec2 dx, vec2 dy, out float bump)
{
	ivec2 v[3];
	vec3 w;
	triangleAt(p, v, w);
	uint t[3];
	bool slope = false;
	for (int k = 0; k < 3; k++) {
		t[k] = texelFetch(u_tex, clamp(v[k], ivec2(0), textureSize(u_tex, 0) - 1), 0).r;
		if ((texelFetch(u_tinfo, ivec2(int(t[k]), 1), 0).g & 128u) != 0u) slope = true;
	}
	// the game's mapping: 3/4 of a texel per map pixel, turned by 45 degrees; steep rock: along the slope
	mat2 M = slope ? mat2(-0.5, -0.25, -1.0, 0.75) : mat2(0.75, -0.75, 0.75, 0.75);
	vec2 uv = M * p / 64.0, gx = M * dx / 64.0, gy = M * dy / 64.0;
	float n = fbm(p * 0.085) + 0.35 * vnoise(p * 0.45);
	vec3 c[3];
	vec3 h;
	for (int k = 0; k < 3; k++) {
		uvec4 var = texelFetch(u_tinfo, ivec2(int(t[k]), 0), 0);
		uvec4 inf = texelFetch(u_tinfo, ivec2(int(t[k]), 1), 0);
		vec2 r = hash2(vec2(v[k]) + 0.5);
		uint tile = var[int(hash(vec2(v[k]) + 7.5) * 3.99)];
		c[k] = textureGrad(u_tiles, vec3(uv + (inf.r != 0u ? r : vec2(0.0)), float(tile)), gx, gy).rgb;
		float l = dot(c[k], vec3(0.3, 0.6, 0.1));
		float ph = fract(float(t[k]) * 0.381 + r.x * 0.3);
		h[k] = w[k] + (abs(fract(n + ph) * 2.0 - 1.0) - 0.5) * 0.35 * min(w[k] * 4.0, 1.0) + (l - 0.3) * 0.25 * min(w[k] * 4.0, 1.0);
	}
	float m = max(h.x, max(h.y, h.z)) - 0.22;
	vec3 b = max(h - m, 0.0);
	b /= b.x + b.y + b.z;
	vec3 col = c[0] * b.x + c[1] * b.y + c[2] * b.z;
	// finer than the art: grain and tufts, gone where they'd be smaller than a pixel
	float px = max(length(dx), length(dy));
	float g = 0.0;
	bump = 0.0;
	for (int k = 0; k < 3; k++) {
		float f = 0.45 * pow(2.1, float(k)), fade = clamp(1.6 - f * px * 1.6, 0.0, 1.0);
		float s = (vnoise(p * vec2(f, f * 0.75) + float(k) * 13.7) - 0.5) * fade;
		g += s * (0.5 - 0.1 * float(k));
	}
	float l = dot(col, vec3(0.3, 0.6, 0.1));
	col *= 1.0 + g * 0.55 * u_detail;
	bump = g * 0.5 * u_detail + (l - 0.3) * 0.6;
	return col;
}
)";

static const char* GROUND_FS = R"(
in vec3 v_w;
in vec3 v_n;
layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_albedo;
layout(location = 2) out vec4 o_normal;
layout(location = 3) out vec4 o_emit;
layout(location = 4) out vec4 o_depth;
layout(location = 5) out vec4 o_motion;
layout(binding = 4) uniform usampler2D u_flat; // what the game drew itself on the battlefield, its own projection
layout(binding = 5) uniform sampler1D u_pal;
uniform vec4 u_flatp;  // origin (map x, map y / 2), size; w 0: nothing
uniform vec3 u_sunw;
uniform vec2 u_map;
void main()
{
	if (any(lessThan(v_w.xy, vec2(0.0))) || any(greaterThan(v_w.xy, u_map))) discard;
	vec2 dx = dFdx(v_w.xy), dy = dFdy(v_w.xy);
	float b;
	vec3 c = groundAt(v_w.xy, dx, dy, b);
	// relief: the picture's own height against the sun's direction (one more look a little toward it)
	float bs;
	vec2 to = normalize(u_sunw.xy + 1e-5) * max(1.2, 0.8 * length(dx));
	groundAt(v_w.xy + to, dx, dy, bs);
	float relief = clamp((b - bs) * 0.35, -0.2, 0.2);
	vec3 n = normalize(v_n);
	vec4 e = vec4(0.0);
	if (u_flatp.w > 0.0) {
		ivec2 q = ivec2(floor(vec2(v_w.x, v_w.y * 0.5 - v_w.z / 1.1547005) - u_flatp.xy));
		if (all(greaterThanEqual(q, ivec2(0))) && all(lessThan(q, ivec2(u_flatp.zw)))) {
			uint i = texelFetch(u_flat, q, 0).r;
			if (i != 253u) c = texelFetch(u_pal, int(i), 0).rgb;
		}
	}
	vec3 v = toView(v_w);
	o_color = o_albedo = vec4(c, 1.0);
	o_normal = vec4(dirView(n), 1.0);
	o_emit = e;
	o_depth = vec4(v.z, 1.0, relief, 1.0);
	o_motion = vec4(0.0);
}
)";

// the sea: one flat sheet at height 0 over the map's water; waves are in its normals
static const char* SEA_VS = R"(
uniform vec4 u_quad; // x0, y0, x1, y1
out vec3 v_w;
void main()
{
	v_w = vec3(mix(u_quad.xy, u_quad.zw, vec2(gl_VertexID & 1, gl_VertexID >> 1)), 0.0);
	gl_Position = clip(toView(v_w));
}
)";
static const char* SEA_FS = R"(
in vec3 v_w;
layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_albedo; // foam, light through the crest, roughness
layout(location = 2) out vec4 o_normal;
layout(location = 3) out vec4 o_emit;
layout(location = 4) out vec4 o_depth;
layout(location = 5) out vec4 o_motion;
layout(binding = 6) uniform sampler2D u_water; // r depth, 0.5: the shore; g light patches; a texel per 32 map pixels
layout(binding = 7) uniform sampler2D u_gz;    // the land's depth buffer
uniform vec4 u_sea;   // waves, foam, clarity, sun
uniform vec3 u_deep, u_shallow;
vec2 waterAt(vec2 p)
{
	// a smooth cubic look between the cells, or the shore is a chain of straight cuts
	vec2 sz = vec2(textureSize(u_water, 0)), t = p / 32.0 - 0.5 + 0.5, i = floor(t), f = t - i;
	vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
	vec2 w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3, g0 = w0 + w1, g1 = w2 + w3;
	vec2 a = (i - 0.5 + w1 / g0) / sz, b = (i + 1.5 + w3 / g1) / sz;
	return (texture(u_water, a).rb * g0.x + texture(u_water, vec2(b.x, a.y)).rb * g1.x) * g0.y +
	       (texture(u_water, vec2(a.x, b.y)).rb * g0.x + texture(u_water, b).rb * g1.x) * g1.y;
}
float caustic(vec2 p, float t)
{
	float c = 0.0;
	for (int k = 0; k < 2; k++) {
		vec2 q = p * (k == 0 ? 1.0 : 1.7) + vec2(t * 0.13, -t * 0.09) * (k == 0 ? 1.0 : -1.3);
		float n = fbm(q + fbm(q * 0.7 + t * 0.05) * 1.3);
		c += pow(1.0 - abs(n * 2.0 - 1.0), 6.0);
	}
	return c * 0.5;
}
void main()
{
	vec2 p = v_w.xy, dx = dFdx(p), dy = dFdy(p);
	float t = u_eye.w;
	vec2 wa = waterAt(p);
	float d = (wa.x - 0.502) * 255.0 + (fbm(p * 0.03) - 0.47) * 7.0; // 0 at the shore, map px deep
	if (d < -1.5) discard;
	float bedd = min(d, 2.0 + max(wa.y - 0.45, 0.0) * 130.0 + (fbm(p * 0.012) - 0.47) * 12.0); // the bed's slope
	vec3 v = toView(v_w);
	vec2 slope;
	float var;
	vec3 chop;
	fftWaves(p, dx, dy, slope, var, chop);
	float gust = mix(0.5, 1.3, smoothstep(0.25, 0.75, fbm(p / 700.0 + t * vec2(0.012, 0.006))));
	float rip = smoothstep(0.0, 14.0, d) * u_sea.x * gust;
	slope *= rip;
	vec3 nw = normalize(vec3(-slope, 1.0));
	vec3 V = -normalize(v);
	float cosv = max(dot(V, dirView(vec3(0, 0, 1))), 0.15);
	float path = max(bedd, 0.0) * 0.9 / cosv;
	float bb;
	vec3 bed = groundAt(p + nw.xy * min(d, 20.0) * 1.2, dx, dy, bb) * mix(0.8, 0.6, smoothstep(0.0, 6.0, d));
	bed *= 1.0 + u_sea.w * exp(-bedd / 40.0) * (caustic(p * 0.035, t) * 1.2 - 0.2);
	vec3 T = exp(-vec3(0.085, 0.045, 0.034) / max(u_sea.z, 0.05) * path);
	float tone = texture(u_water, p / (32.0 * vec2(textureSize(u_water, 0)))).g * 16.0;
	vec3 deep = mix(u_shallow, u_deep, smoothstep(4.0, 60.0, bedd)) * (1.0 + 0.05 * tone);
	vec3 body = bed * T + deep * (1.0 - T);
	// foam: folding crests, the swash running up and back, bands rolling in
	vec3 cj = chop * rip * 1.2;
	float fold = (1.0 - cj.x) * (1.0 - cj.y) - cj.z * cj.z;
	float crest = smoothstep(0.45, 0.05, fold) * 0.6;
	float pattern = fbm(p * 0.045 + vec2(t * 0.07, t * 0.05)), lace = fbm(p * 0.13 - vec2(t * 0.11, t * 0.08));
	float swash = 3.5 + 2.5 * sin(t * 0.8 + pattern * 7.0);
	float shore = 1.0 - smoothstep(0.0, swash, d);
	float bands = (1.0 - smoothstep(10.0, 44.0, bedd)) * smoothstep(0.6, 0.95, sin(bedd * 0.35 + t * 0.9 + pattern * 3.0) * 0.5 + 0.5);
	float cover = clamp(crest * 1.2 + shore * 0.95 + bands * 0.6, 0.0, 1.5);
	float foam = smoothstep(0.45, 0.95, cover * (0.25 + 1.5 * mix(pattern, lace, 0.6))) * u_sea.y;
	float edge = smoothstep(-1.5, 1.0, d);
	o_color = vec4(body, edge);
	o_albedo = vec4(foam, clamp(crest + dot(slope, slope) * 2.0, 0.0, 1.0), sqrt(clamp(var * rip * rip / 0.25, 0.0, 1.0)), step(0.5, edge));
	o_normal = vec4(dirView(nw), step(0.5, edge));
	o_emit = vec4(0.0);
	o_depth = vec4(v.z, 4.0, 0.0, step(0.5, edge));
	o_motion = vec4(0.0);
}
)";

// sprites: instances of a small grid
static const char* CARD_VS = R"(
struct Inst { vec4 a, b, c, d; };
layout(std430, binding = 0) readonly buffer Insts { Inst u_inst[]; };
uniform int u_base, u_mode;  // 0 decals, 1 cards, 2 shadow casters, 3 contact shadows
uniform mat4 u_lmat;
uniform vec2 u_sunh;         // the sun's direction along the ground
uniform vec4 u_peye, u_pcam; // the camera of the last picture
out vec2 v_uv;               // atlas texels
flat out vec4 v_c, v_d;
out vec3 v_view;
out vec2 v_motion;
out vec2 v_q;
out float v_self; // the way toward the sun out of its own body
out vec3 v_in;         // where in its body (body.h) a point of a building's picture is: along both sides, height
flat out vec3 v_box;   // the body's size
uniform vec4 u_sun2;   // the sun: x, how much from behind (in the body's depth), height; the depth's scale
flat out vec4 v_rect;
const vec2 Q[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(0, 1), vec2(1, 0), vec2(1, 1));
void main()
{
	Inst s = u_inst[u_base + gl_InstanceID];
	// a: left edge (map x), foot (map y), land height there (px), top edge over it (px); b: size, pivot x, bits
	// c: atlas place, layer, self shadow; d: movement since the last picture (map x, y, z), glow
	// a building: b.z the front corner of its body, c.w its height, d: its depth behind the foot line, the sides' widths
	int cell = gl_VertexID / 6;
	vec2 q = Q[gl_VertexID % 6];
	vec3 w;
	float gz = s.a.z * ZT;
	v_c = s.c, v_d = s.d;
	v_rect = vec4(s.c.xy, s.b.xy), v_self = abs(s.c.w);
	if (u_mode == 0) {
		q = (q + vec2(cell & 3, cell >> 2)) / 4.0;
		w.xy = vec2(s.a.x + q.x * s.b.x, s.a.y + 2.0 * (q.y * s.b.y - s.a.w));
		w.z = landHeight(w.xy);
	} else if (u_mode == 1 || u_mode == 4) {
		float fold = clamp(s.a.w, 0.0, s.b.y), r = cell == 0 ? q.y * fold : mix(fold, s.b.y, q.y);
		q.y = r / max(s.b.y, 1.0);
		w.x = s.a.x + q.x * s.b.x;
		if (cell == 0) w.yz = vec2(s.a.y, gz + (s.a.w - r) * ZT);
		else w.yz = vec2(s.a.y + 2.0 * (r - s.a.w), gz + min(s.a.w - s.b.y, 0.0) * 0.0 + max(s.a.w - s.b.y, 0.0) * ZT);
	} else if (u_mode == 2) {
		// casters turn about their foot to face the sun; a building has a body (body.h)
		if ((int(s.b.w) & 1) != 0) { gl_Position = vec4(0.0); return; }
		float up = s.a.w - q.y * s.b.y;
		float side = s.a.x + q.x * s.b.x - s.b.z;
		w = vec3(vec2(s.b.z, s.a.y) + vec2(-u_sunh.y, u_sunh.x) * side * sign(-u_sunh.y + 1e-4), gz + up * ZT);
	} else {
		float r = (int(s.b.w) & 21) != 0 ? 0.0 : clamp(s.b.x * 0.42, 7.0, 46.0); // (nothing under what flies; a building is many pictures round one middle)
		w = vec3(vec2(s.b.z, s.a.y) + (q * 2.0 - 1.0) * vec2(r, r * 0.8), 0.0);
		w.z = landHeight(w.xy);
	}
	v_q = q * 2.0 - 1.0;
	v_uv = s.c.xy + q * s.b.xy;
	if (u_mode == 2) { gl_Position = u_lmat * vec4(w, 1.0); return; }
	if ((int(s.b.w) & 1) != 0) {
		float back = (s.a.y - w.y) / u_sun2.w - s.d.x, side = w.x - s.b.z;
		v_in = vec3(back + side, back - side, w.z - gz), v_box = vec3(2.0 * s.d.y, 2.0 * s.d.z, s.c.w * ZT);
	} else v_in = v_box = vec3(0.0);
	v_view = toView(w);
	gl_Position = clip(v_view);
	// how the thing itself moved on the last picture, beyond the camera's move
	vec3 e = toView(w, u_peye.xyz, u_pcam.xy), f = toView(w - s.d.xyz, u_peye.xyz, u_pcam.xy);
	if ((int(s.b.w) & 1) != 0) f = e;
	v_motion = (f.xy / max(f.z, 1.0) - e.xy / max(e.z, 1.0)) * u_pcam.z / u_view.xy;
}
)";
static const char* CARD_FS = R"(
in vec2 v_uv;
flat in vec4 v_c, v_d;
in vec3 v_view;
in vec2 v_motion;
in float v_self;
in vec3 v_in;
flat in vec3 v_box;
uniform vec4 u_sun2;
in vec2 v_q;
flat in vec4 v_rect;
layout(binding = 8) uniform sampler2DArray u_atlas;
layout(binding = 7) uniform sampler2D u_gz;
uniform int u_mode;
uniform vec4 u_cardp; // game's own shadows, relief, contact strength
vec4 atlas(vec2 t)
{
	vec4 c = textureLod(u_atlas, vec3(t / 4096.0, v_c.z), 0.0);
	return c; // premultiplied
}
#ifdef SHADOW
void main()
{
	int bits = int(v_d.w);
	if (atlas(v_uv).a < 0.6 || (bits & 40) != 0) discard; // (fire throws none)
	if ((bits & 16) != 0 && (int(gl_FragCoord.x) + int(gl_FragCoord.y) * 2) % 4 != 0) discard; // smoke a faint one
}
#else
layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_albedo;
layout(location = 2) out vec4 o_normal;
layout(location = 3) out vec4 o_emit;
layout(location = 4) out vec4 o_depth;
layout(location = 5) out vec4 o_motion;
// Catmull-Rom in 9 bilinear looks, for enlarged art
vec4 cubic(vec2 t)
{
	vec2 c = floor(t - 0.5) + 0.5, f = t - c;
	vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
	vec2 w12 = w1 + w2, t0 = c - 1.0, t3 = c + 2.0, t12 = c + w2 / w12;
	vec4 r = atlas(vec2(t0.x, t0.y)) * w0.x * w0.y + atlas(vec2(t12.x, t0.y)) * w12.x * w0.y + atlas(vec2(t3.x, t0.y)) * w3.x * w0.y +
	         atlas(vec2(t0.x, t12.y)) * w0.x * w12.y + atlas(vec2(t12.x, t12.y)) * w12.x * w12.y + atlas(vec2(t3.x, t12.y)) * w3.x * w12.y +
	         atlas(vec2(t0.x, t3.y)) * w0.x * w3.y + atlas(vec2(t12.x, t3.y)) * w12.x * w3.y + atlas(vec2(t3.x, t3.y)) * w3.x * w3.y;
	return clamp(r, 0.0, 1.0);
}
void main()
{
	if (u_mode == 3) { // the dark where a thing meets the ground
		float r = dot(v_q, v_q);
		if (r >= 1.0) discard;
		float a = (1.0 - r) * (1.0 - r) * u_cardp.z;
		o_color = o_albedo = vec4(0.0, 0.0, 0.0, a);
		o_normal = o_emit = o_depth = o_motion = vec4(0.0);
		return;
	}
	if (u_mode == 4) { // a muzzle flash
		float an = atan(v_q.y, v_q.x), r = length(v_q) * (1.0 + 0.45 * sin(an * 5.0 + v_view.x)), k = v_d.w;
		float g = exp(-r * r * 9.0 / max(k, 0.05)) * k;
		if (g < 0.01) discard;
		o_color = o_albedo = vec4(1.0, 0.75, 0.4, 0.0);
		o_normal = o_depth = o_motion = vec4(0.0);
		o_emit = vec4(vec3(1.0, 0.62, 0.25) * g * 5.0, 0.0);
		return;
	}
	vec2 t = clamp(v_uv, v_rect.xy - 0.5, v_rect.xy + v_rect.zw + 0.5);
	float mag = length(fwidth(v_uv));
	vec4 c = mag < 0.9 ? cubic(t) : atlas(t);
	// outlines: a pixel of softness however far the art is enlarged
	float a = c.a;
	vec3 rgb = c.rgb / max(a, 1e-3);
	bool soft = a < 0.93 && max(rgb.r, max(rgb.g, rgb.b)) < 0.2;
	int bits = int(v_d.w);
	bool smoke = (bits & 16) != 0, house = (bits & 1) != 0;
	float solid = clamp((a - 0.5) / max(mag * 0.8, 0.12) + 0.5, 0.0, 1.0);
	if (!smoke) {
		// the shadows painted into the art are even, half see-through black: ours fall there instead
		float inner = min(min(atlas(t + vec2(1, 0)).a, atlas(t - vec2(1, 0)).a), min(atlas(t + vec2(0, 1)).a, atlas(t - vec2(0, 1)).a));
		float outer = max(max(atlas(t + vec2(1, 0)).a, atlas(t - vec2(1, 0)).a), max(atlas(t + vec2(0, 1)).a, atlas(t - vec2(0, 1)).a));
		if (soft && a < 0.86 && inner < 0.86) a = a * u_cardp.x;
		else if (inner > 0.35 && outer < 0.75) a = a; // half transparent all around
		else a = solid;
	}
	if (smoke) a *= 0.82; // never a wall
	if (a < 0.004) discard;
	float gz = u_cam.w / max(texelFetch(u_gz, ivec2(gl_FragCoord.xy), 0).r, 1e-9);
	if (u_mode == 1 && gz < v_view.z - 90.0) discard; // behind a ridge
	// relief: bulging at the outline, brighter is higher
	vec3 n;
	float cls = 3.0;
	if (u_mode == 0) n = dirView(vec3(0, 0, 1)), cls = 1.0;
	else {
		vec2 g = vec2(0.0);
		for (int k = 0; k < 8; k++) {
			float an = float(k) * 0.7853982;
			vec2 o = vec2(cos(an), sin(an));
			vec4 s = atlas(t + o * 2.5), s2 = atlas(t + o * 6.0);
			if (house) g += o * dot(s.rgb + rgb * (1.0 - s.a), vec3(0.3, 0.6, 0.1)) * 1.4; // its pieces must not show
			else g += o * (s.a * 0.5 + dot(s.rgb, vec3(0.3, 0.6, 0.1)) * 1.1 + s2.a * 0.8);
		}
		g *= 0.45 * u_cardp.y;
		n = normalize(dirView(normalize(vec3(-g.x, 0.85, 0.55 + g.y))));
	}
	vec3 e = vec3(0.0);
	if ((bits & 8) != 0 || v_c.w < 0.0) { // fire
		float f = smoothstep(0.45, 0.8, rgb.r) * smoothstep(0.12, 0.4, rgb.r - rgb.b);
		e = rgb * f * 1.5;
	}
	float self = v_self;
	if (house) { // how far a ray to the sun must go to be out of its own body
		vec3 dir = vec3(u_sun2.y + u_sun2.x, u_sun2.y - u_sun2.x, u_sun2.z);
		dir = mix(dir, vec3(1e-4), lessThan(abs(dir), vec3(1e-4)));
		vec3 away = max(-v_in / dir, (v_box - v_in) / dir);
		self = 8.0 + 1.03 * max(min(away.x, min(away.y, away.z)), 0.0);
	}
	float d = smoke ? step(0.75, a) : step(0.5, a);
	o_color = o_albedo = vec4(rgb, a);
	o_normal = vec4(n, d);
	o_emit = vec4(e, a);
	o_depth = vec4(v_view.z - (u_mode == 0 ? 0.0 : 0.5), cls, u_mode == 0 ? 0.0 : max(self, 6.0), d);
	o_motion = vec4(v_motion, 0.0, d);
}
#endif
)";

// bars, corners, marks: plain colour, no light on them
static const char* LINE_VS = R"(
layout(location = 0) in vec4 a_pos; // map position, colour
flat out float v_col;
out float v_z;
void main() { vec3 v = toView(a_pos.xyz); v_z = v.z; v_col = a_pos.w; gl_Position = clip(v); }
)";
static const char* LINE_FS = R"(
flat in float v_col;
in float v_z;
layout(binding = 5) uniform sampler1D u_pal;
layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_albedo;
layout(location = 2) out vec4 o_normal;
layout(location = 3) out vec4 o_emit;
layout(location = 4) out vec4 o_depth;
layout(location = 5) out vec4 o_motion;
void main()
{
	o_color = o_albedo = vec4(texelFetch(u_pal, int(v_col), 0).rgb, 1.0);
	o_normal = vec4(0, 0, -1, 1);
	o_emit = vec4(0, 0, 0, 1);
	o_depth = vec4(v_z, 9.0, 0.0, 1.0);
	o_motion = vec4(0.0);
}
)";

// where a point was in the last picture
static const char* REPROJ = R"(
uniform vec2 u_jit;   // this picture's jitter (uv)
uniform vec4 u_cur;   // y history valid, w blend
uniform vec4 u_peye, u_pcam, u_eye2, u_cam2; // last and this camera: map position; sin, cos, focal
uniform sampler2D u_motion; // the things' own moves
vec2 prevUV(vec2 uv, float z)
{
	vec3 p = viewPos(uv, z > 0.0 ? z : 20000.0);
	vec3 w = u_eye2.xyz + vec3(p.x, -p.y * u_cam2.x - p.z * u_cam2.y, p.y * u_cam2.y - p.z * u_cam2.x) - u_peye.xyz;
	vec3 e = vec3(w.x, -w.y * u_pcam.x + w.z * u_pcam.y, -w.y * u_pcam.y - w.z * u_pcam.x);
	if (e.z <= 1.0) return vec2(-1.0);
	return e.xy / e.z * u_pcam.z / u_game.xy + 0.5 + texture(u_motion, uv).xy;
}
)";

// ---------------------------------------------------------------- state
static GLuint p_ground, p_gshadow, p_sea, p_card, p_cshadow, p_hshadow, p_line, p_ao, p_blur, p_light, p_shaft, p_down, p_up, p_tone, p_taa, p_sharp,
	p_guide, p_fxg, p_focus, p_dof, p_dofmix;
static GLuint s_vao, s_line_vao, s_line_vbo, s_inst, s_shadow_sampler, s_nodepth_fbo;
static size_t s_line_size, s_inst_size;
static GLuint t_hgt, t_tex, t_water, t_tiles, t_tinfo, t_fog, t_flat, t_pal, t_atlas;
static int s_mapw, s_maph, s_fogw, s_flatw, s_flath;
static uint32_t s_map = 0;
static Target t_scene, t_shadow, t_ao, t_ao2, t_hdr, t_shaft, t_ldr, t_hist[2], t_out, t_guide, t_fx, t_dlss, t_focus[2], t_dofh, t_dof, t_bloom[6];
static int s_hist, s_focus, s_fno;
static bool s_hist_valid, s_focus_valid, s_prev_valid, s_shadow_ok;
static Camera s_cam;
struct Eye { V3 e; float s, c, f; }; // position, pitch, focal length in px
static Eye s_eye, s_prev;
static float s_shadow_far;
static float s_lview[16], s_lworld[16];
static std::vector<int> s_match;                   // sprites of the newest frame: the same one in the frame before (-1)
static uint32_t s_match_no;
static std::unordered_map<uint32_t, V3> s_drawn;   // where a unit's sprite was in the last picture
static char s_stats[1500];
static const char* s_aa = "none";
static GLuint s_traced[3];
struct Flash { V3 p; float power; double t; }; // a gun went off
static std::vector<Flash> s_flashes;
struct Light { V3 p; float r; V3 c; };
static std::vector<Light> s_lights;

static GLuint program(const char* name, const std::string& fs) { return gl_program(name, { { GL_VERTEX_SHADER, FS_VS }, { GL_FRAGMENT_SHADER, std::string(COMMON) + fs } }); }
static void target(Target& t, int w, int h, std::initializer_list<GLenum> f, GLenum depth = 0)
{
	if (!t.n && !t.depth_fmt) { for (GLenum x : f) t.fmt[t.n++] = x; t.depth_fmt = depth; }
	t.resize(std::max(w, 1), std::max(h, 1));
}
static void bind_target(Target& t) { glBindFramebuffer(GL_FRAMEBUFFER, t.fbo); glViewport(0, 0, t.w, t.h); }
static void fs_pass() { glBindVertexArray(s_vao); glDrawArrays(GL_TRIANGLES, 0, 3); }
static void clear_target(Target& t, float v) { float c[4] = { v, v, v, v }; for (int i = 0; i < t.n; i++) glClearNamedFramebufferfv(t.fbo, GL_COLOR, i, c); }

static GLuint map_texture(GLenum fmt, int w, int h, GLenum filter)
{
	GLuint t;
	glCreateTextures(GL_TEXTURE_2D, 1, &t);
	glTextureStorage2D(t, 1, fmt, w, h);
	glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, filter), glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, filter);
	glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE), glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return t;
}

void hd_init()
{
	const std::string sc = std::string(SCENE) + HEIGHT, sh = std::string("#version 460 core\n#define SHADOW\n") + (SCENE + 18) + HEIGHT;
	p_ground = gl_program("ground", { { GL_VERTEX_SHADER, sc + GROUND_VS }, { GL_FRAGMENT_SHADER, sc + GROUND_LIB + GROUND_FS } });
	p_gshadow = gl_program("ground shadow", { { GL_VERTEX_SHADER, sh + GROUND_VS }, { GL_FRAGMENT_SHADER, "#version 460 core\nvoid main() {}\n" } });
	p_sea = gl_program("sea", { { GL_VERTEX_SHADER, sc + SEA_VS }, { GL_FRAGMENT_SHADER, sc + GROUND_LIB + FFT_WAVES_GLSL + SEA_FS } });
	p_card = gl_program("sprites", { { GL_VERTEX_SHADER, sc + CARD_VS }, { GL_FRAGMENT_SHADER, sc + CARD_FS } });
	p_cshadow = gl_program("sprite shadows", { { GL_VERTEX_SHADER, sc + CARD_VS }, { GL_FRAGMENT_SHADER, sh + CARD_FS } });
	p_hshadow = gl_program("house shadows", { { GL_VERTEX_SHADER, "#version 460 core\nlayout(location = 0) in vec3 a;\nuniform mat4 u_lmat;\nvoid main() { gl_Position = u_lmat * vec4(a, 1.0); }\n" }, { GL_FRAGMENT_SHADER, "#version 460 core\nvoid main() {}\n" } });
	p_line = gl_program("lines", { { GL_VERTEX_SHADER, std::string(SCENE) + LINE_VS }, { GL_FRAGMENT_SHADER, std::string(SCENE) + LINE_FS } });
	p_ao = program("ao", AO_FS), p_blur = program("blur", BLUR_FS), p_light = program("light", LIGHT_FS), p_shaft = program("shafts", SHAFT_FS);
	p_down = program("bloom down", DOWN_FS), p_up = program("bloom up", UP_FS), p_tone = program("tone", TONE_FS), p_sharp = program("sharpen", SHARP_FS);
	p_taa = program("taa", std::string(REPROJ) + TAA_FS), p_guide = program("guides", std::string(REPROJ) + GUIDE_FS), p_fxg = program("trace inputs", FXG_FS);
	p_focus = program("focus", FOCUS_FS), p_dof = program("depth of field", DOF_FS), p_dofmix = program("depth of field mix", DOFMIX_FS);
	glCreateVertexArrays(1, &s_vao);
	glCreateVertexArrays(1, &s_line_vao);
	glCreateBuffers(1, &s_line_vbo), glCreateBuffers(1, &s_inst);
	glVertexArrayVertexBuffer(s_line_vao, 0, s_line_vbo, 0, 16);
	glEnableVertexArrayAttrib(s_line_vao, 0);
	glVertexArrayAttribFormat(s_line_vao, 0, 4, GL_FLOAT, GL_FALSE, 0);
	glCreateSamplers(1, &s_shadow_sampler);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR), glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE), glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
	glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE), glSamplerParameteri(s_shadow_sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &t_atlas);
	glTextureStorage3D(t_atlas, 1, GL_RGBA8, ATLAS, ATLAS, ATLAS_LAYERS);
	glTextureParameteri(t_atlas, GL_TEXTURE_MIN_FILTER, GL_LINEAR), glTextureParameteri(t_atlas, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glCreateTextures(GL_TEXTURE_1D, 1, &t_pal);
	glTextureStorage1D(t_pal, 1, GL_RGBA8, 256);
	glCreateFramebuffers(1, &s_nodepth_fbo);
}

// smoke at a gun's muzzle that wasn't there a frame ago: it just fired
static void find_shots(const Frame& f)
{
	static std::vector<V3> before;
	static int wx, wy;
	const bool same = abs(f.wx - wx) + abs(f.wy - wy) < 8;
	wx = f.wx, wy = f.wy;
	std::vector<V3> now;
	for (const Spr& s : f.spr) {
		if (!(s.fx & 32)) continue;
		const float foot = f.wy * 16.f + s.foot;
		const V3 p = { f.wx * 32.f + s.x + s.w / 2.f, foot * 2, (s.foot - s.y - s.h / 2.f) * ZTRUE };
		now.push_back(p);
		bool old = !same;
		for (const V3& q : before) if (V3 d = p - q; fabsf(d.x) + fabsf(d.y) * .5f + fabsf(d.z) < 45) { old = true; break; }
		if (!old && s_flashes.size() < 400) s_flashes.push_back({ p, s.w * s.h > 700 ? 2.2f : 1.f, f.t });
	}
	before.swap(now);
}

// ---------------------------------------------------------------- the scene for the ray tracer
struct Pic { // a sprite, small, and its outline
	uint32_t mask[COSSRT_MASK_H], thumb[COSSRT_THUMB_W * COSSRT_THUMB_H], used, slot;
	int w, h;
	std::vector<bool> solid;
	uint32_t col; // its colour, on average
};
struct House { const Body* b; V3 at; uint32_t col; }; // a building in sight: its body, its left end on the foot line
static std::unordered_map<uint64_t, Body> s_bodies; // by the pictures
static std::vector<House> s_houses;
static std::vector<V3> s_house_v;                   // their triangles, map
static float s_deep;                                // how deep a body is on the map against its picture's
static std::unordered_map<uint32_t, Pic> s_pics; // by atlas place
static uint32_t s_tile_col[256];
static uint32_t pic_key(int u, int v, int layer) { return (uint32_t)u | (uint32_t)v << 13 | (uint32_t)layer << 26; }
static V3 to_view(V3 w);
static void add_pic(const SprUpload& up) // (has a border of 1)
{
	const int w = up.w - 2, h = up.h - 2;
	if (w <= 0 || h <= 0) return;
	Pic p = {};
	p.w = w, p.h = h, p.solid.resize((size_t)w * h);
	float sum[4] = {};
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			if (const uint32_t q = up.px[(size_t)(y + 1) * up.w + x + 1]; q >> 24 >= 200) p.solid[(size_t)y * w + x] = true, sum[0] += q & 255, sum[1] += q >> 8 & 255, sum[2] += q >> 16 & 255, sum[3]++;
	for (int k = 0; k < 3; k++) p.col |= (uint32_t)(sum[k] / std::max(sum[3], 1.f)) << (8 * k);
	auto box = [&](int gx, int gy, int nx, int ny, float out[4]) { // the average of a cell of an nx * ny grid, row 0 at the bottom
		const int x0 = gx * w / nx, x1 = std::max(x0 + 1, (gx + 1) * w / nx), y0 = (ny - 1 - gy) * h / ny, y1 = std::max(y0 + 1, (ny - gy) * h / ny);
		float c[3] = {}, a = 0;
		for (int y = y0; y < y1; y++)
			for (int x = x0; x < x1; x++) {
				const uint32_t q = up.px[(size_t)(y + 1) * up.w + x + 1];
				if (q >> 24 < 200) continue; // (the shadow in the art is not the thing)
				c[0] += q & 255, c[1] += q >> 8 & 255, c[2] += q >> 16 & 255, a++;
			}
		for (int k = 0; k < 3; k++) out[k] = a ? c[k] / a : 0;
		out[3] = a / ((x1 - x0) * (y1 - y0));
	};
	float c[4];
	for (int y = 0; y < COSSRT_MASK_H; y++)
		for (int x = 0; x < COSSRT_MASK_W; x++)
			if (box(x, y, COSSRT_MASK_W, COSSRT_MASK_H, c), c[3] > .35f) p.mask[y] |= 1u << x;
	for (int y = 0; y < COSSRT_THUMB_H; y++)
		for (int x = 0; x < COSSRT_THUMB_W; x++)
			box(x, y, COSSRT_THUMB_W, COSSRT_THUMB_H, c), p.thumb[y * COSSRT_THUMB_W + x] = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)(c[3] * 255) << 24;
	s_pics[pic_key(up.u + 1, up.v + 1, up.layer)] = std::move(p);
}
struct Inst { float a[4], b[4], c[4], d[4]; };
// the buildings' bodies; their pictures learn how to look past them
static void find_houses(const Frame& f, std::vector<Inst>& in, int nd, int nc)
{
	if (s_bodies.size() > 600) s_bodies.clear();
	s_houses.clear(), s_house_v.clear();
	std::map<int, std::vector<int>> parts;
	for (int i = nd; i < nd + nc; i++)
		if (f.spr[i].fx & 1 && !(f.spr[i].fx & 60) && f.spr[i].kind == SPR_CARD && s_pics.count(pic_key(f.spr[i].u, f.spr[i].v, f.spr[i].layer))) parts[f.spr[i].unit].push_back(i);
	for (auto& [unit, list] : parts) {
		float x0 = 1e9f, x1 = -1e9f, top = -1e9f, bot = 1e9f;
		for (int i : list) x0 = std::min(x0, in[i].a[0]), x1 = std::max(x1, in[i].a[0] + in[i].b[0]), top = std::max(top, in[i].a[3]), bot = std::min(bot, in[i].a[3] - in[i].b[1]);
		uint64_t key = 14695981039346656037ull;
		auto mix = [&](uint64_t v) { key = (key ^ v) * 1099511628211ull; };
		struct Part { const Pic* p; int x, y; }; // from the whole's left, top
		std::vector<Part> ps;
		for (int i : list) {
			const uint32_t k = pic_key(f.spr[i].u, f.spr[i].v, f.spr[i].layer);
			ps.push_back({ &s_pics[k], (int)lroundf(in[i].a[0] - x0), (int)lroundf(top - in[i].a[3]) });
			mix(k), mix(ps.back().x), mix(ps.back().y);
		}
		const int w = (int)lroundf(x1 - x0), h = (int)lroundf(top - bot);
		mix(lroundf(bot));
		auto it = s_bodies.find(key);
		if (it == s_bodies.end())
			it = s_bodies.emplace(key, make_body(w, h, -bot, [&](int x, int up) {
				for (const Part& q : ps)
					if (const int px = x - q.x, py = h - 1 - up - q.y; px >= 0 && py >= 0 && px < q.p->w && py < q.p->h && q.p->solid[(size_t)py * q.p->w + px]) return true;
				return false;
			})).first;
		const Body& b = it->second;
		const Inst& s = in[list[0]];
		s_houses.push_back({ &b, { x0 + b.xf, s.a[1], s.a[2] * ZTRUE }, ps[0].p->col });
		for (const V3& v : b.v) s_house_v.push_back({ x0 + b.xf + v.x, s.a[1] - v.y * s_deep, s.a[2] * ZTRUE + v.z * ZTRUE });
		for (int i : list) in[i].b[2] = x0 + b.xf, in[i].c[3] = b.h, in[i].d[0] = b.d0, in[i].d[1] = b.r, in[i].d[2] = b.l;
	}
}
// The land's triangles and the sprites, turned to the sun as in the shadow map; view space.
static void build_rt_scene(const Frame& f, const std::vector<Inst>& in, int nd, int nc, V3 sunw, CossrtTrace& t)
{
	CossrtGeometry& g = rt_geometry();
	uint32_t n = 0;
	auto put = [&](const V3& a, const V3& b, const V3& c, uint32_t col, uint32_t info) {
		float* p = &g.pos[(size_t)n * 9];
		p[0] = a.x, p[1] = a.y, p[2] = a.z, p[3] = b.x, p[4] = b.y, p[5] = b.z, p[6] = c.x, p[7] = c.y, p[8] = c.z;
		g.color[n] = col, g.info[n++] = info;
	};
	std::vector<V3> v((size_t)f.tw * f.th);
	for (int j = 0, i = 0; j < f.th; j++)
		for (int k = 0; k < f.tw; k++, i++) v[i] = to_view({ (f.tx + k) * 32.f, (f.ty + j) * 32.f - 16 * ((f.tx + k) & 1), f.hgt[i] * ZTRUE });
	for (int j = 0; j + 1 < f.th; j++)
		for (int k = 0; k + 1 < f.tw && n + 2 <= COSSRT_MAX_TRIS / 2; k++) {
			const int i = j * f.tw + k;
			const uint32_t col = s_tile_col[f.tex[i]];
			if (std::min({ f.water[i], f.water[i + 1], f.water[i + f.tw], f.water[i + f.tw + 1] }) >= 144) continue; // the sea's bed
			const bool odd = (f.tx + k) & 1; // the shorter diagonal
			if (odd) put(v[i], v[i + 1], v[i + f.tw], col, 0), put(v[i + 1], v[i + f.tw + 1], v[i + f.tw], col, 0);
			else put(v[i], v[i + 1], v[i + f.tw + 1], col, 0), put(v[i], v[i + f.tw + 1], v[i + f.tw], col, 0);
		}
	t.world_tris = n;
	static uint32_t frame;
	frame++;
	uint32_t pics = 0;
	const float hl = std::max(hypotf(sunw.x, sunw.y), 1e-4f), hx = sunw.x / hl, hy = sunw.y / hl, turn = -hy >= 0 ? 1.f : -1.f;
	for (int i = nd; i < nd + nc; i++) {
		const Inst& s = in[i];
		if ((int)s.b[3] & 56 || f.spr[i].kind != SPR_CARD) continue;
		const auto it = s_pics.find(pic_key(f.spr[i].u, f.spr[i].v, f.spr[i].layer));
		if (it == s_pics.end()) continue;
		Pic& p = it->second;
		if (p.used != frame) {
			if (pics == COSSRT_MAX_PICS) continue;
			p.used = frame, p.slot = pics++;
			memcpy(g.mask[p.slot], p.mask, sizeof p.mask), memcpy(g.thumb[p.slot], p.thumb, sizeof p.thumb);
		}
		const bool house = (int)s.b[3] & 1;
		const float gz = s.a[2] * ZTRUE, l = s.a[0] - s.b[2], r = l + s.b[0], top = s.a[3], bot = top - s.b[1];
		if (n + 2 > COSSRT_MAX_TRIS) break;
		auto at = [&](float side, float up) -> V3 { // = CARD_VS, mode 2; a building's picture is only for mirrors
			if (house) return to_view({ s.b[2] + side, s.a[1], gz + up * ZTRUE });
			return to_view({ s.b[2] - hy * side * turn, s.a[1] + hx * side * turn, gz + up * ZTRUE });
		};
		const V3 q[4] = { at(l, bot), at(r, bot), at(r, top), at(l, top) };
		const uint32_t id = COSSRT_CARD | (house ? COSSRT_SEEN : 0) | p.slot;
		put(q[0], q[1], q[2], 0xffffffffu, id), put(q[0], q[2], q[3], 0xffffffffu, id | COSSRT_HALF);
	}
	size_t at = 0;
	for (const House& o : s_houses)
		for (size_t i = 0; i < o.b->v.size(); i += 3, at += 3)
			if (n < COSSRT_MAX_TRIS) put(to_view(s_house_v[at]), to_view(s_house_v[at + 2]), to_view(s_house_v[at + 1]), o.col, COSSRT_BODY); // (this way round their normals point out)
	t.card_tris = n - t.world_tris, t.pics = pics;
}

// ---------------------------------------------------------------- a new frame of the game's: its map, pictures, who is who
void hd_upload(const Frame& f)
{
	find_shots(f);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	std::vector<SprUpload> up;
	bool reset;
	scene_uploads(up, reset);
	if (reset) s_pics.clear(), s_bodies.clear();
	for (auto& u : up) {
		add_pic(u);
		for (uint32_t& c : u.px) { // premultiplied
			const uint32_t a = c >> 24;
			if (a && a < 255) c = ((c & 255) * a / 255) | (((c >> 8) & 255) * a / 255) << 8 | (((c >> 16) & 255) * a / 255) << 16 | a << 24;
		}
		glTextureSubImage3D(t_atlas, 0, u.u, u.v, u.layer, u.w, u.h, 1, GL_RGBA, GL_UNSIGNED_BYTE, u.px.data());
	}
	if (f.map_id != s_map && f.tiles) {
		s_map = f.map_id;
		s_mapw = f.msx + 260, s_maph = f.msy + 260;
		for (GLuint* t : { &t_hgt, &t_tex, &t_water, &t_tiles, &t_tinfo }) glDeleteTextures(1, t);
		t_hgt = map_texture(GL_R16I, s_mapw, s_maph, GL_NEAREST);
		t_tex = map_texture(GL_R8UI, s_mapw, s_maph, GL_NEAREST);
		t_water = map_texture(GL_RGBA8, s_mapw, s_maph, GL_LINEAR);
		glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &t_tiles);
		glTextureStorage3D(t_tiles, 7, GL_RGBA8, 64, 64, std::max(f.tiles->n, 1));
		glTextureSubImage3D(t_tiles, 0, 0, 0, 0, 64, 64, f.tiles->n, GL_RGBA, GL_UNSIGNED_BYTE, f.tiles->px.data());
		glGenerateTextureMipmap(t_tiles);
		for (int i = 0; i < 256; i++) { // the tiles' average colours
			uint64_t c[3] = {};
			for (int k = 0; k < 4096; k++) for (int j = 0; j < 3; j++) c[j] += f.tiles->px[(size_t)std::min(i, std::max(f.tiles->n - 1, 0)) * 4096 + k] >> (8 * j) & 255;
			s_tile_col[i] = (uint32_t)(c[0] / 4096) | (uint32_t)(c[1] / 4096) << 8 | (uint32_t)(c[2] / 4096) << 16 | 0xff000000u;
		}
		glTextureParameteri(t_tiles, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR), glTextureParameteri(t_tiles, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTextureParameteri(t_tiles, GL_TEXTURE_WRAP_S, GL_REPEAT), glTextureParameteri(t_tiles, GL_TEXTURE_WRAP_T, GL_REPEAT);
		glTextureParameterf(t_tiles, GL_TEXTURE_MAX_ANISOTROPY, 8.f);
		t_tinfo = map_texture(GL_RGBA8UI, 256, 2, GL_NEAREST);
		std::vector<uint8_t> inf(256 * 4 * 2, 0);
		memcpy(inf.data(), f.tiles->variant, 1024);
		for (int i = 0; i < 256; i++) inf[1024 + i * 4] = f.tiles->rnd[i], inf[1025 + i * 4] = (uint8_t)f.tiles->flags[i];
		glTextureSubImage2D(t_tinfo, 0, 0, 0, 256, 2, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, inf.data());
		s_hist_valid = s_prev_valid = false;
		logf("map: %d x %d cells, %d ground tiles", f.msx, f.msy, f.tiles->n);
	}
	if (f.tw > 0) {
		glTextureSubImage2D(t_hgt, 0, f.tx, f.ty, f.tw, f.th, GL_RED_INTEGER, GL_SHORT, f.hgt.data());
		glTextureSubImage2D(t_tex, 0, f.tx, f.ty, f.tw, f.th, GL_RED_INTEGER, GL_UNSIGNED_BYTE, f.tex.data());
		// depth, light patches, and the share of water around (3 cells): a wide slope of the bed, where the game's is one cell
		const int W = f.tw, H = f.th, R = 3;
		std::vector<int> row((size_t)W * H);
		std::vector<uint8_t> w((size_t)W * H * 4);
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++)
				for (int k = -R; k <= R; k++) row[(size_t)y * W + x] += f.water[(size_t)y * W + std::clamp(x + k, 0, W - 1)] >= 128;
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++) {
				int n = 0;
				for (int k = -R; k <= R; k++) n += row[(size_t)std::clamp(y + k, 0, H - 1) * W + x];
				uint8_t* o = &w[((size_t)y * W + x) * 4];
				o[0] = f.water[(size_t)y * W + x], o[1] = f.tone[(size_t)y * W + x], o[2] = (uint8_t)(n * 255 / 49);
			}
		glTextureSubImage2D(t_water, 0, f.tx, f.ty, f.tw, f.th, GL_RGBA, GL_UNSIGNED_BYTE, w.data());
	}
	if (f.fw > 0) {
		if (!t_fog) t_fog = map_texture(GL_R8, 1024, 1024, GL_LINEAR);
		glTextureSubImage2D(t_fog, 0, f.fx, f.fy, f.fw, f.fh, GL_RED, GL_UNSIGNED_BYTE, f.fog.data());
	}
	if (f.flat_used) {
		const int w = f.wnx * 32, h = f.wny * 16;
		if (w > s_flatw || h > s_flath) {
			glDeleteTextures(1, &t_flat);
			t_flat = map_texture(GL_R8UI, s_flatw = std::max(w, s_flatw), s_flath = std::max(h, s_flath), GL_NEAREST);
		}
		glTextureSubImage2D(t_flat, 0, 0, 0, w, h, GL_RED_INTEGER, GL_UNSIGNED_BYTE, f.flat.data());
	}
	glTextureSubImage1D(t_pal, 0, 0, 256, GL_RGBA, GL_UNSIGNED_BYTE, f.pal);
}

static void match(const Frame& a, const Frame& b) // the units' sprites of b in a
{
	if (s_match_no == b.no) return;
	s_match_no = b.no;
	s_match.assign(b.spr.size(), -1);
	if (&a == &b) return;
	std::unordered_map<uint32_t, int> at;
	for (size_t i = 0; i < a.spr.size(); i++)
		if (a.spr[i].uid) at[a.spr[i].uid] = (int)i;
	for (size_t i = 0; i < b.spr.size(); i++)
		if (b.spr[i].uid)
			if (auto it = at.find(b.spr[i].uid); it != at.end()) s_match[i] = it->second;
}

// ---------------------------------------------------------------- uniforms
static void scene_uniforms(GLuint p, int w, int h, float jx, float jy, float time)
{
	glUseProgram(p);
	glUniform4f(L(p, "u_eye"), s_eye.e.x, s_eye.e.y, s_eye.e.z, time);
	glUniform4f(L(p, "u_cam"), s_eye.s, s_eye.c, s_eye.f, 16.f);
	glUniform4f(L(p, "u_view"), (float)w, (float)h, jx, jy);
	glUniform4f(L(p, "u_peye"), s_prev.e.x, s_prev.e.y, s_prev.e.z, 0);
	glUniform4f(L(p, "u_pcam"), s_prev.s, s_prev.c, s_prev.f, 0);
	glBindTextureUnit(0, t_hgt), glBindTextureUnit(1, t_tex), glBindTextureUnit(2, t_tiles), glBindTextureUnit(3, t_tinfo), glBindTextureUnit(5, t_pal);
	glUniform1f(L(p, "u_detail"), cfg.detail);
}
static void set_common(GLuint p, int vw, int vh, int tw, int th)
{
	glUseProgram(p);
	glUniform4f(L(p, "u_proj"), vw / 2.f - .5f, vh / 2.f - .5f, s_eye.f, s_eye.f);
	glUniform4f(L(p, "u_game"), (float)vw, (float)vh, (float)tw, (float)th);
}
static void reprojection(GLuint p, float jx, float jy)
{
	glUniform2f(L(p, "u_jit"), jx * .5f, jy * .5f);
	glUniform4f(L(p, "u_peye"), s_prev.e.x, s_prev.e.y, s_prev.e.z, 0), glUniform4f(L(p, "u_pcam"), s_prev.s, s_prev.c, s_prev.f, 0);
	glUniform4f(L(p, "u_eye2"), s_eye.e.x, s_eye.e.y, s_eye.e.z, 0), glUniform4f(L(p, "u_cam2"), s_eye.s, s_eye.c, s_eye.f, 0);
}
static void tex(GLuint p, int unit, const char* name, GLuint t) { glBindTextureUnit(unit, t); glUniform1i(L(p, name), unit); }

static V3 to_view(V3 w)
{
	V3 d = w - s_eye.e;
	return { d.x, -d.y * s_eye.s + d.z * s_eye.c, -d.y * s_eye.c - d.z * s_eye.s };
}
static V3 dir_view(V3 d) { return { d.x, -d.y * s_eye.s + d.z * s_eye.c, -d.y * s_eye.c - d.z * s_eye.s }; }

static float halton(int i, int b)
{
	float f = 1, r = 0;
	for (; i > 0; i /= b) f /= b, r += f * (i % b);
	return r;
}

// COSHD_BENCH=2: ms per pass (serialised by glFinish), in the stats
static struct Prof { std::vector<std::pair<const char*, double>> v; double last = 0; int n = 0; } s_prof;
static void prof(const char* what)
{
	static const bool on = getenv("COSHD_BENCH") && atoi(getenv("COSHD_BENCH")) == 2;
	if (!on) return;
	glFinish();
	LARGE_INTEGER q, hz;
	QueryPerformanceCounter(&q), QueryPerformanceFrequency(&hz);
	const double t = q.QuadPart * 1000.0 / hz.QuadPart;
	if (what) {
		auto it = std::find_if(s_prof.v.begin(), s_prof.v.end(), [&](auto& x) { return !strcmp(x.first, what); });
		if (it == s_prof.v.end()) it = s_prof.v.insert(it, { what, t - s_prof.last });
		it->second += (t - s_prof.last - it->second) * .05;
	}
	s_prof.last = t;
}

// ---------------------------------------------------------------- the picture
GLuint hd_render(const Frame& a, const Frame& b, float t, int ow, int oh, double now)
{
	const auto& h = cfg;
	static const float DLSS[6] = { 1, 1, .6667f, .58f, .5f, .3333f };
	const bool dlss = h.dlss > 0 && !h.debug && rt_dlss();
	const float scale = dlss ? DLSS[std::clamp(h.dlss, 1, 5)] : std::clamp(h.render_scale, .25f, 2.f);
	const int sw = std::max(64, (int)(ow * scale + .5f)), sh = std::max(64, (int)(oh * scale + .5f));
	const float time = (float)fmod(now, 3600.0);
	auto mix = [t](float x, float y) { return x + (y - x) * t; };
	const bool jump = fabsf(a.mx - b.mx) > 24 || fabsf(a.my - b.my) > 24;
	const float mx = jump ? b.mx : mix(a.mx, b.mx), my = jump ? b.my : mix(a.my, b.my), gr = jump ? b.ground : mix(a.ground, b.ground);
	s_cam = camera_for(mx, my, b.vx, b.vy, gr, (float)sw / sh);
	s_eye.s = sinf(s_cam.pitch), s_eye.c = cosf(s_cam.pitch), s_eye.f = sh / 2.f / tanf(s_cam.fov / 2);
	s_eye.e = { s_cam.tx, s_cam.ty + s_cam.dist * s_eye.c, s_cam.tz + s_cam.dist * s_eye.s };
	if (!s_prev_valid || fabsf(s_prev.e.x - s_eye.e.x) > 800 || fabsf(s_prev.e.y - s_eye.e.y) > 800 || s_prev.f != s_eye.f) s_prev = s_eye, s_hist_valid = false, s_drawn.clear();
	const bool reproj_ok = s_prev_valid && s_hist_valid;

	prof("rest");
	const int fno = ++s_fno;
	float jx = 0, jy = 0;
	const int phases = dlss ? (int)(8 / (scale * scale) + .5f) : 8;
	const float jpx = h.taa || dlss ? halton(fno % phases + 1, 2) - .5f : 0, jpy = h.taa || dlss ? halton(fno % phases + 1, 3) - .5f : 0;
	jx = jpx * 2 / sw, jy = jpy * 2 / sh;

	// the sun
	const float az = h.sun_azimuth / 57.29578f, el = std::clamp(h.sun_elevation, 5.f, 89.f) / 57.29578f;
	const V3 sunw = { sinf(az) * cosf(el), -cosf(az) * cosf(el), sinf(el) }, sun = dir_view(sunw);

	// the sprites at this moment
	match(a, b);
	std::vector<Inst> in(b.spr.size());
	std::unordered_map<uint32_t, V3> drawn;
	s_lights.clear();
	int nd = 0, nc = 0;
	const float ax0 = a.wx * 32.f, ay0 = a.wy * 16.f, bx0 = b.wx * 32.f, by0 = b.wy * 16.f;
	for (size_t i = 0; i < b.spr.size(); i++) {
		const Spr& s = b.spr[i];
		float X = bx0 + s.x, foot = by0 + s.foot, top = s.foot - s.gz - s.y, gz = s.gz, px = bx0 + s.px;
		if (s.kind == SPR_DECAL) top = s.h / 2.f, foot = by0 + s.y + s.h / 2.f + s.gz;
		else if (s.kind == SPR_OVER && s.foot >= s.y + s.h) foot += s.gz, top = s.foot - s.y; // foot: where it touches the ground on screen
		V3 mv = { 0, 0, 0 };
		if (int j = s_match[i]; j >= 0) {
			const Spr& p = a.spr[j];
			const float X2 = ax0 + p.px, f2 = ay0 + p.foot, d = fabsf(X2 - px) + fabsf(f2 - foot);
			if (d < 90 && d > 0) {
				const float dx = (X2 - px) * (1 - t), df = (f2 - foot) * (1 - t), dg = (p.gz - s.gz) * (1 - t);
				X += dx, px += dx, foot += df, gz += dg;
			}
		}
		if (s.uid) {
			const V3 at = { px, foot * 2, gz * ZTRUE };
			if (auto it = s_drawn.find(s.uid); it != s_drawn.end()) {
				mv = at - it->second;
				if (fabsf(mv.x) + fabsf(mv.y) > 80) mv = { 0, 0, 0 };
			}
			drawn[s.uid] = at;
		}
		const float self = std::min(std::max(px - X, X + s.w - px) + 6, 90.f);
		const bool hot = s.fx & 8;
		in[i] = { { X, foot * 2, gz, top }, { (float)s.w, (float)s.h, px, (float)s.fx }, { (float)s.u, (float)s.v, (float)s.layer, hot ? -self : self }, { mv.x, mv.y, mv.z, (float)s.fx } };
		if (s.fx & 1) in[i].d[0] = in[i].d[1] = in[i].d[2] = 0; // (a building doesn't move; find_houses)
		if (s.kind == SPR_DECAL && (int)i == nd) nd++;
		if (hot && s.kind != SPR_DECAL && h.lights > 0) { // fire, flashes: light
			const float z = (top - s.ey) * ZTRUE + gz * ZTRUE;
			const float amp = std::min(sqrtf(std::max(s.emit, s.fx & 8 ? 40.f : 0.f)) / 9.f, 1.6f) * (.85f + .15f * sinf(time * 13 + i));
			Light l = { to_view({ X + (s.emit ? s.ex : s.w / 2.f), foot * 2 + 8, std::max(z, gz * ZTRUE + 12) }), 90 + 190 * std::min(amp, 1.4f), V3{ 1.f, .52f, .18f } * (1.7f * amp) };
			bool merged = false;
			for (Light& o : s_lights)
				if (V3 d = o.p - l.p; dot(d, d) < .08f * (o.r + l.r) * (o.r + l.r)) { o.c = o.c + l.c * .35f, o.r = std::max(o.r, l.r) * 1.03f, merged = true; break; }
			if (!merged && l.p.z > 0) s_lights.push_back(l);
		}
	}
	nc = (int)in.size() - nd;
	s_deep = std::clamp(.49f * s_eye.c / s_eye.s, .3f, 1.f); // as much as its picture, standing up, hides of the ground
	find_houses(b, in, nd, nc);
	int nf = 0;
	s_flashes.erase(std::remove_if(s_flashes.begin(), s_flashes.end(), [&](const Flash& f) { return now - f.t > .2 || now < f.t - 1; }), s_flashes.end());
	for (const Flash& f : s_flashes) {
		const float k = std::max(0.f, 1 - (float)(now - f.t) / .2f), r = 13 * f.power;
		in.push_back({ { f.p.x - r, f.p.y, 0, f.p.z / ZTRUE + r }, { 2 * r, 2 * r, f.p.x, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, k } }), nf++;
		if (Light l = { to_view(f.p + V3{ 0, 20, 0 }), 150 * f.power, V3{ 1.f, .66f, .3f } * (2.6f * k * h.lights) }; l.p.z > 0 && h.lights > 0) s_lights.push_back(l);
	}
	std::sort(s_lights.begin(), s_lights.end(), [](const Light& x, const Light& y) { return x.c.x * x.r / std::max(x.p.z, 1.f) > y.c.x * y.r / std::max(y.p.z, 1.f); });
	if (s_lights.size() > 48) s_lights.resize(48);
	for (Light& l : s_lights) l.c = l.c * std::min(1.f, 3.f / l.c.x);
	if (in.size() * sizeof(Inst) > s_inst_size) glNamedBufferData(s_inst, s_inst_size = in.size() * sizeof(Inst) * 3 / 2, nullptr, GL_STREAM_DRAW);
	if (!in.empty()) glNamedBufferSubData(s_inst, 0, in.size() * sizeof(Inst), in.data());
	glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, s_inst);

	prof("sprites");
	// lines
	std::vector<std::array<float, 4>> lv;
	int ground_lines = 0;
	auto put_line = [&](const Line& l) {
		auto P = [&](float x, float y) -> V3 {
			if (l.foot > -9e5f) return { bx0 + x, (by0 + l.foot) * 2 + 1, (l.gz + l.foot - l.gz - y) * ZTRUE };
			// on the ground: the height is what makes the game show it there
			float z = 0;
			const float X = bx0 + x, Y0 = (by0 + y) * 2;
			for (int k = 0; k < 4 && b.tw > 0; k++) {
				const int i = std::clamp((int)(X / 32 + .5f) - b.tx, 0, b.tw - 1), j = std::clamp((int)((Y0 + 2 * z) / 32 + .5f) - b.ty, 0, b.th - 1);
				z = b.hgt[(size_t)j * b.tw + i];
			}
			return { X, Y0 + 2 * z, z * ZTRUE + 1 };
		};
		const float dx = l.x1 - l.x0, dy = l.y1 - l.y0, len = std::max(hypotf(dx, dy), .01f), nx = -dy / len * .55f, ny = dx / len * .55f;
		const V3 q[4] = { P(l.x0 + nx, l.y0 + ny), P(l.x1 + nx, l.y1 + ny), P(l.x1 - nx, l.y1 - ny), P(l.x0 - nx, l.y0 - ny) };
		for (int k : { 0, 1, 2, 0, 2, 3 }) lv.push_back({ q[k].x, q[k].y, q[k].z, (float)l.col });
	};
	for (const Line& l : b.lines) if (l.foot <= -9e5f) put_line(l);
	ground_lines = (int)lv.size();
	for (const Line& l : b.lines) if (l.foot > -9e5f) put_line(l);
	if (lv.size() * 16 > s_line_size) glNamedBufferData(s_line_vbo, s_line_size = lv.size() * 32, nullptr, GL_STREAM_DRAW);
	if (!lv.empty()) glNamedBufferSubData(s_line_vbo, 0, lv.size() * 16, lv.data());

	// ---- the sun's shadow map: the ground in sight plus what can throw a shadow into it
	const V3 lf = sunw * -1.f, lr = norm(cross(V3{ 0, 0, 1 }, lf)), lu = cross(lf, lr);
	const float gx0 = std::max(b.wx - 2, 0) * 32.f, gy0 = std::max(b.wy - 22, 0) * 32.f, gx1 = (b.wx + b.wnx) * 32.f, gy1 = (b.wy + b.wny + 6) * 32.f;
	const float step = 16;
	const int gcx = (int)((gx1 - gx0) / step), gcy = (int)((gy1 - gy0) / step);
	s_shadow_ok = h.shadows > 0 && h.sun > 0 && h.shadow_strength > 0;
	if (s_shadow_ok) {
		s_shadow_far = s_cam.dist * 2.1f;
		float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
		const float tx = tanf(s_cam.fov / 2) * s_cam.aspect, ty = tanf(s_cam.fov / 2);
		for (int k = 0; k < 8; k++) { // the frustum's rays on the lowest and highest ground
			const float vx = k & 1 ? tx : -tx, vy = k & 2 ? ty : -ty;
			const V3 d = { vx, -vy * s_eye.s - s_eye.c, vy * s_eye.c - s_eye.s };
			const float gz = s_cam.tz + (k & 4 ? 260.f : -60.f);
			float q = d.z < -1e-3f ? (gz - s_eye.e.z) / d.z : s_shadow_far;
			q = std::clamp(q, 0.f, s_shadow_far);
			const V3 p = s_eye.e + d * q;
			a0 = std::min(a0, dot(p, lr)), a1 = std::max(a1, dot(p, lr)), b0 = std::min(b0, dot(p, lu)), b1 = std::max(b1, dot(p, lu));
		}
		const int size = h.shadows >= 2 ? 4096 : 2048;
		const float ea = (a1 - a0) / size, eb = (b1 - b0) / size; // whole texels, or shadows crawl as the view scrolls
		a0 = floorf(a0 / ea) * ea, a1 = a0 + ea * size, b0 = floorf(b0 / eb) * eb, b1 = b0 + eb * size;
		const float mid = dot(V3{ s_cam.tx, s_cam.ty, s_cam.tz }, lf), c0 = mid - 4500, c1 = mid + 4500;
		const float sa = 2 / (a1 - a0), sb = 2 / (b1 - b0), sc = 1 / (c1 - c0);
		const V3 A = lr * sa, B = lu * sb, C = lf * sc;
		const float t3[3] = { -(a0 + a1) / (a1 - a0), -(b0 + b1) / (b1 - b0), -c0 * sc };
		const float W[16] = { A.x, B.x, C.x, 0, A.y, B.y, C.y, 0, A.z, B.z, C.z, 0, t3[0], t3[1], t3[2], 1 };
		memcpy(s_lworld, W, sizeof W);
		// from view space: w = eye + x r + y u + z f
		const V3 vr = { 1, 0, 0 }, vu = { 0, -s_eye.s, s_eye.c }, vf = { 0, -s_eye.c, -s_eye.s };
		const V3 rows[3] = { A, B, C };
		for (int i = 0; i < 3; i++) s_lview[i] = dot(rows[i], vr), s_lview[4 + i] = dot(rows[i], vu), s_lview[8 + i] = dot(rows[i], vf), s_lview[12 + i] = dot(rows[i], s_eye.e) + t3[i];
		s_lview[3] = s_lview[7] = s_lview[11] = 0, s_lview[15] = 1;

		target(t_shadow, size, size, {}, GL_DEPTH_COMPONENT32F);
		bind_target(t_shadow);
		glDepthMask(GL_TRUE), glEnable(GL_DEPTH_TEST), glDepthFunc(GL_LESS), glDisable(GL_CULL_FACE), glDisable(GL_BLEND);
		float one = 1;
		glClearBufferfv(GL_DEPTH, 0, &one);
		glEnable(GL_POLYGON_OFFSET_FILL), glPolygonOffset(1.5f, 3.f);
		glBindVertexArray(s_vao);
		scene_uniforms(p_gshadow, size, size, 0, 0, time);
		glUniformMatrix4fv(L(p_gshadow, "u_lmat"), 1, GL_FALSE, s_lworld);
		glUniform4f(L(p_gshadow, "u_grid"), gx0, gy0, step, 0);
		glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 2 * (gcx + 1), gcy);
		scene_uniforms(p_cshadow, size, size, 0, 0, time);
		glUniformMatrix4fv(L(p_cshadow, "u_lmat"), 1, GL_FALSE, s_lworld);
		const float hl = std::max(hypotf(sunw.x, sunw.y), 1e-4f);
		glUniform2f(L(p_cshadow, "u_sunh"), sunw.x / hl, sunw.y / hl);
		glUniform1i(L(p_cshadow, "u_mode"), 2), glUniform1i(L(p_cshadow, "u_base"), nd);
		glBindTextureUnit(8, t_atlas);
		glDrawArraysInstanced(GL_TRIANGLES, 0, 6, nc);
		if (!s_house_v.empty()) {
			static GLuint vao, vbo;
			if (!vao) {
				glCreateVertexArrays(1, &vao), glCreateBuffers(1, &vbo);
				glVertexArrayVertexBuffer(vao, 0, vbo, 0, sizeof(V3)), glEnableVertexArrayAttrib(vao, 0), glVertexArrayAttribFormat(vao, 0, 3, GL_FLOAT, GL_FALSE, 0);
			}
			glNamedBufferData(vbo, s_house_v.size() * sizeof(V3), s_house_v.data(), GL_STREAM_DRAW);
			glUseProgram(p_hshadow), glBindVertexArray(vao);
			glUniformMatrix4fv(L(p_hshadow, "u_lmat"), 1, GL_FALSE, s_lworld);
			glDrawArrays(GL_TRIANGLES, 0, (GLsizei)s_house_v.size());
		}
		glDisable(GL_POLYGON_OFFSET_FILL);
	}

	prof("shadow map");
	// ---- the scene
	target(t_scene, sw, sh, { GL_RGBA8, GL_RGBA8, GL_RGBA16F, GL_RGBA16F, GL_RGBA32F, GL_RG16F }, GL_DEPTH_COMPONENT32F);
	bind_target(t_scene);
	clear_target(t_scene, 0);
	float zero = 0;
	glClearBufferfv(GL_DEPTH, 0, &zero);
	glDisable(GL_CULL_FACE), glDisable(GL_BLEND), glEnable(GL_DEPTH_TEST), glDepthFunc(GL_GREATER), glDepthMask(GL_TRUE);
	glBindVertexArray(s_vao);
	scene_uniforms(p_ground, sw, sh, jx, jy, time);
	glUniform4f(L(p_ground, "u_grid"), gx0, gy0, step, 0);
	glUniform2f(L(p_ground, "u_map"), b.msx * 32.f, b.msy * 32.f);
	glUniform3f(L(p_ground, "u_sunw"), sunw.x, sunw.y, sunw.z);
	glUniform4f(L(p_ground, "u_flatp"), bx0, by0, b.wnx * 32.f, b.flat_used ? b.wny * 16.f : 0.f);
	glBindTextureUnit(4, t_flat);
	glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 2 * (gcx + 1), gcy);

	prof("ground");
	// from here on: over what is there, in order
	for (int i = 0; i < t_scene.n; i++) glNamedFramebufferTexture(s_nodepth_fbo, GL_COLOR_ATTACHMENT0 + i, t_scene.tex[i], 0);
	GLenum bufs[8];
	for (int i = 0; i < 8; i++) bufs[i] = GL_COLOR_ATTACHMENT0 + i;
	glNamedFramebufferDrawBuffers(s_nodepth_fbo, t_scene.n, bufs);
	glBindFramebuffer(GL_FRAMEBUFFER, s_nodepth_fbo);
	glDisable(GL_DEPTH_TEST), glDepthMask(GL_FALSE);
	glEnable(GL_BLEND), glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glBlendFunci(3, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	bool sea = false;
	for (size_t i = 0; i < b.water.size() && !sea; i += 7) sea = b.water[i] > 120;
	if (sea) {
		fft_waves_update(now, 1.f);
		scene_uniforms(p_sea, sw, sh, jx, jy, time);
		glUniform4f(L(p_sea, "u_quad"), gx0, gy0, std::min(gx1, b.msx * 32.f), std::min(gy1, b.msy * 32.f));
		glUniform4f(L(p_sea, "u_sea"), h.wave_height, h.foam, h.water_clarity, std::min(h.sun, 1.5f));
		glUniform3f(L(p_sea, "u_deep"), .010f, .125f, .200f), glUniform3f(L(p_sea, "u_shallow"), .10f, .30f, .36f);
		glBindTextureUnit(6, t_water);
		glBindTextureUnit(7, t_scene.depth);
		fft_waves_bind(p_sea, 9);
		glBindVertexArray(s_vao);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	}
	prof("sea");
	scene_uniforms(p_card, sw, sh, jx, jy, time);
	glUniform4f(L(p_card, "u_cardp"), h.game_shadows ? 1.f : 0.f, h.relief, h.contact, 0);
	glUniform4f(L(p_card, "u_sun2"), sunw.x, -sunw.y / s_deep, sunw.z, s_deep);
	glBindTextureUnit(8, t_atlas), glBindTextureUnit(7, t_scene.depth);
	glBindVertexArray(s_vao);
	auto cards = [&](int mode, int base, int n, int verts) {
		glUniform1i(L(p_card, "u_mode"), mode), glUniform1i(L(p_card, "u_base"), base);
		if (n > 0) glDrawArraysInstanced(GL_TRIANGLES, 0, verts, n);
	};
	cards(0, 0, nd, 96);
	if (h.contact > 0) cards(3, nd, nc, 6);
	auto lines = [&](int from, int n) {
		if (n <= 0) return;
		scene_uniforms(p_line, sw, sh, jx, jy, time);
		glBindVertexArray(s_line_vao);
		glDrawArrays(GL_TRIANGLES, from, n);
	};
	lines(0, ground_lines);
	glUseProgram(p_card), glBindVertexArray(s_vao);
	cards(1, nd, nc, 12);
	cards(4, nd + nc, nf, 12);
	lines(ground_lines, (int)lv.size() - ground_lines);
	glDisable(GL_BLEND);
	s_drawn.swap(drawn);

	prof("cards");
	// ---- lighting (as poptb-hd)
	const GLuint depth = t_scene.tex[4], normal = t_scene.tex[2];

	// the helper: depth and motion at the render size, the ray tracer's inputs at its own
	const int fw = std::max(8, (int)(sw * std::clamp(h.rt_scale, .25f, 1.f))), fh = std::max(8, (int)(sh * std::clamp(h.rt_scale, .25f, 1.f)));
	const bool helper = (h.rt || h.dlss) && rt_ready(sw, sh, ow, oh, fw, fh);
	if (helper) {
		target(t_guide, sw, sh, { GL_R32F, GL_RG16F });
		bind_target(t_guide);
		set_common(p_guide, sw, sh, sw, sh);
		tex(p_guide, 0, "u_depth", depth), tex(p_guide, 3, "u_motion", t_scene.tex[5]);
		reprojection(p_guide, jx, jy);
		glUniform4f(L(p_guide, "u_cur"), 0, 0, reproj_ok ? 1.f : 0.f, 0);
		fs_pass();
	}
	prof("guides");
	GLuint traced[3] = {};
	bool rt = helper && h.rt && rt_traces();
	if (rt) {
		target(t_fx, fw, fh, { GL_RGBA32F, GL_RGBA8 });
		bind_target(t_fx);
		set_common(p_fxg, sw, sh, fw, fh);
		tex(p_fxg, 0, "u_normal", normal), tex(p_fxg, 1, "u_albedo", t_scene.tex[1]), tex(p_fxg, 2, "u_depth", depth);
		fs_pass();
		CossrtTrace tr = {};
		tr.proj[0] = sw / 2.f - .5f, tr.proj[1] = sh / 2.f - .5f, tr.proj[2] = tr.proj[3] = s_eye.f;
		tr.game[0] = tr.render[0] = (float)sw, tr.game[1] = tr.render[1] = (float)sh;
		tr.sun[0] = sun.x, tr.sun[1] = sun.y, tr.sun[2] = sun.z, tr.sun[3] = h.sun;
		tr.sun_color[0] = 1, tr.sun_color[1] = .95f, tr.sun_color[2] = .85f, tr.sun_color[3] = .02f * std::max(h.shadow_softness, 0.f);
		tr.effects = (h.rt_shadows && h.sun > 0 ? 1 : 0) | (h.rt_ao && h.ao > 0 ? 2 : 0) | (h.rt_gi > 0 ? 4 : 0) | (h.rt_reflections > 0 ? 8 : 0);
		tr.ao_radius = h.rt_ao_radius, tr.gi_reach = 500, tr.refl_length = 2500;
		tr.shadow_rays = 1, tr.ao_rays = tr.gi_rays = std::clamp(h.rt_rays, 1, 8);
		tr.temporal = .12f;
		const V3 upv = dir_view({ 0, 0, 1 });
		tr.up[0] = upv.x, tr.up[1] = upv.y, tr.up[2] = upv.z;
		const float hor[3] = { .62f, .70f, .76f }, zen[3] = { .26f, .44f, .66f }; // = the light pass
		memcpy(tr.sky_horizon, hor, sizeof hor), memcpy(tr.sky_zenith, zen, sizeof zen);
	prof("rt inputs");
		build_rt_scene(b, in, nd, nc, sunw, tr);
	prof("rt scene");
		rt = tr.world_tris && rt_trace(t_guide.fbo, t_fx.fbo, tr, !reproj_ok, traced);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	memcpy(s_traced, traced, sizeof traced);

	prof("rt trace");
	const int aw = std::max(1, sw / 2), ah = std::max(1, sh / 2);
	target(t_ao, aw, ah, { GL_R8 }), target(t_ao2, aw, ah, { GL_R8 });
	if (h.ao > 0) {
		bind_target(t_ao);
		set_common(p_ao, sw, sh, aw, ah);
		tex(p_ao, 0, "u_depth", depth), tex(p_ao, 1, "u_normal", normal);
		glUniform4f(L(p_ao, "u_ao"), h.ao_radius, 1.f, (float)(fno % 64), 0);
		fs_pass();
		for (int pass = 0; pass < 2; pass++) {
			bind_target(pass ? t_ao : t_ao2);
			set_common(p_blur, sw, sh, aw, ah);
			tex(p_blur, 0, "u_src", pass ? t_ao2.tex[0] : t_ao.tex[0]), tex(p_blur, 1, "u_depth", depth);
			glUniform2f(L(p_blur, "u_dir"), pass ? 0.f : 1.f / aw, pass ? 1.f / ah : 0.f);
			fs_pass();
		}
	} else clear_target(t_ao, 1);

	prof("ao");
	target(t_hdr, sw, sh, { GL_RGBA16F });
	bind_target(t_hdr);
	set_common(p_light, sw, sh, sw, sh);
	tex(p_light, 0, "u_color", t_scene.tex[0]), tex(p_light, 1, "u_albedo", t_scene.tex[1]), tex(p_light, 2, "u_normal", normal);
	tex(p_light, 3, "u_depth", depth), tex(p_light, 4, "u_aotex", t_ao.tex[0]), tex(p_light, 5, "u_shadow", s_shadow_ok ? t_shadow.depth : 0);
	glBindSampler(5, s_shadow_sampler);
	glUniformMatrix4fv(L(p_light, "u_lmat"), 1, GL_FALSE, s_lview);
	glUniform4f(L(p_light, "u_sun"), sun.x, sun.y, sun.z, h.sun);
	glUniform4f(L(p_light, "u_shadowp"), s_shadow_ok ? h.shadow_strength : 0.f, 1.5f * h.shadow_softness, s_shadow_far * .85f, s_shadow_far);
	glUniform1f(L(p_light, "u_smap"), s_shadow_ok);
	tex(p_light, 6, "u_rtsun", traced[0]), tex(p_light, 7, "u_rtgi", traced[1]), tex(p_light, 8, "u_rtrefl", traced[2]), tex(p_light, 9, "u_fog", t_fog);
	glUniform4f(L(p_light, "u_rt"), rt && h.rt_shadows && h.sun > 0, rt && h.rt_ao && h.ao > 0, rt ? h.rt_gi : 0.f, rt ? h.rt_reflections : 0.f);
	glUniform4f(L(p_light, "u_light"), h.ao, h.lights, (float)(fno % 64), (float)h.debug);
	glUniform4f(L(p_light, "u_haze"), h.haze, s_cam.dist * 1.05f, 1.f / 2600.f, 0);
	glUniform4f(L(p_light, "u_water"), 1, 1, 1, 0);
	const V3 up = dir_view({ 0, 0, 1 });
	glUniform3f(L(p_light, "u_up"), up.x, up.y, up.z);
	glUniform3f(L(p_light, "u_skyh"), .62f, .70f, .76f), glUniform3f(L(p_light, "u_skyz"), .26f, .44f, .66f), glUniform3f(L(p_light, "u_tint"), .10f, .34f, .42f);
	glUniform3f(L(p_light, "u_hazecol"), .60f, .68f, .74f);
	glUniform4f(L(p_light, "u_eye"), s_eye.e.x, s_eye.e.y, s_eye.e.z, 0);
	glUniform4f(L(p_light, "u_pitch"), s_eye.s, s_eye.c, b.msx * 32.f, b.msy * 32.f);
	glUniform4f(L(p_light, "u_fogp"), 0, 0, b.fw > 0 ? 1 / 1024.f : 0, 1 / 1024.f);
	const int nl = (int)s_lights.size();
	glUniform1i(L(p_light, "u_nlights"), nl);
	if (nl) {
		float lp[48 * 4], lc[48 * 4];
		for (int i = 0; i < nl; i++) {
			const Light& l = s_lights[i];
			lp[i * 4] = l.p.x, lp[i * 4 + 1] = l.p.y, lp[i * 4 + 2] = l.p.z, lp[i * 4 + 3] = l.r;
			lc[i * 4] = l.c.x, lc[i * 4 + 1] = l.c.y, lc[i * 4 + 2] = l.c.z, lc[i * 4 + 3] = 0;
		}
		glUniform4fv(L(p_light, "u_lpos"), nl, lp), glUniform4fv(L(p_light, "u_lcol"), nl, lc);
	}
	fs_pass();
	glBindSampler(5, 0);

	prof("light");
	GLuint lit = t_hdr.tex[0];
	if (h.dof > 0 && !h.debug) { // focus on the middle of the view, blur at half resolution, mixed over the sharp picture
		static double last;
		const float dt = (float)std::clamp(now - last, 0.0, .5);
		last = now;
		const int fc = s_focus ^ 1;
		target(t_focus[0], 1, 1, { GL_R32F }), target(t_focus[1], 1, 1, { GL_R32F });
		bind_target(t_focus[fc]);
		set_common(p_focus, sw, sh, 1, 1);
		tex(p_focus, 0, "u_depth", depth), tex(p_focus, 1, "u_emit", t_scene.tex[3]), tex(p_focus, 2, "u_prev", t_focus[s_focus].tex[0]);
		glUniform2f(L(p_focus, "u_ease"), 1 - expf(-dt / .3f), s_focus_valid);
		fs_pass();
		s_focus = fc, s_focus_valid = true;
		target(t_dofh, aw, ah, { GL_RGBA16F });
		bind_target(t_dofh);
		set_common(p_dof, sw, sh, aw, ah);
		tex(p_dof, 0, "u_src", lit), tex(p_dof, 1, "u_depth", depth), tex(p_dof, 2, "u_emit", t_scene.tex[3]), tex(p_dof, 3, "u_focus", t_focus[fc].tex[0]);
		const float far_ = 6.f * h.dof * ah / 1080.f;
		glUniform4f(L(p_dof, "u_dof"), far_, std::min(3.f * far_, 32.f), .5f * std::max(1.f, ah / 540.f), 0);
		fs_pass();
		target(t_dof, sw, sh, { GL_RGBA16F });
		bind_target(t_dof);
		set_common(p_dofmix, sw, sh, sw, sh);
		tex(p_dofmix, 0, "u_src", lit), tex(p_dofmix, 1, "u_blur", t_dofh.tex[0]), tex(p_dofmix, 2, "u_emit", t_scene.tex[3]);
		fs_pass();
		lit = t_dof.tex[0];
	} else s_focus_valid = false;

	prof("dof");
	target(t_shaft, aw, ah, { GL_RGBA16F });
	const bool shafts = h.shafts > 0 && s_shadow_ok && !h.debug;
	if (shafts) {
		bind_target(t_shaft);
		set_common(p_shaft, sw, sh, aw, ah);
		tex(p_shaft, 0, "u_depth", depth), tex(p_shaft, 1, "u_shadow", t_shadow.depth);
		glBindSampler(1, s_shadow_sampler);
		glUniformMatrix4fv(L(p_shaft, "u_lmat"), 1, GL_FALSE, s_lview);
		glUniform4f(L(p_shaft, "u_sun"), sun.x, sun.y, sun.z, h.shafts);
		glUniform4f(L(p_shaft, "u_march"), s_shadow_far, (float)(fno % 64), s_cam.dist * .5f, 0);
		fs_pass();
		glBindSampler(1, 0);
	} else clear_target(t_shaft, 0);

	prof("shafts");
	for (int i = 0, bw = sw, bh = sh; i < 6; i++) bw = std::max(1, bw / 2), bh = std::max(1, bh / 2), target(t_bloom[i], bw, bh, { GL_RGBA16F });
	const bool bloom = h.bloom > 0 && !h.debug;
	if (bloom) {
		for (int i = 0; i < 6; i++) {
			bind_target(t_bloom[i]);
			set_common(p_down, sw, sh, t_bloom[i].w, t_bloom[i].h);
			tex(p_down, 0, "u_src", i ? t_bloom[i - 1].tex[0] : lit), tex(p_down, 1, "u_emit", t_scene.tex[3]);
			glUniform1i(L(p_down, "u_first"), i == 0), glUniform1f(L(p_down, "u_threshold"), .85f);
			glUniform2f(L(p_down, "u_texel"), 1.f / (i ? t_bloom[i - 1].w : sw), 1.f / (i ? t_bloom[i - 1].h : sh));
			fs_pass();
		}
		glEnable(GL_BLEND), glBlendFunc(GL_ONE, GL_ONE);
		for (int i = 5; i > 0; i--) {
			bind_target(t_bloom[i - 1]);
			set_common(p_up, sw, sh, t_bloom[i - 1].w, t_bloom[i - 1].h);
			tex(p_up, 0, "u_src", t_bloom[i].tex[0]);
			glUniform2f(L(p_up, "u_texel"), 1.f / t_bloom[i].w, 1.f / t_bloom[i].h);
			fs_pass();
		}
		glDisable(GL_BLEND);
	} else clear_target(t_bloom[0], 0);

	target(t_ldr, sw, sh, { GL_RGBA16F });
	bind_target(t_ldr);
	set_common(p_tone, sw, sh, sw, sh);
	tex(p_tone, 0, "u_src", lit), tex(p_tone, 1, "u_bloom", t_bloom[0].tex[0]), tex(p_tone, 2, "u_shafts", t_shaft.tex[0]);
	glUniform4f(L(p_tone, "u_tone"), h.exposure, h.contrast, h.saturation, bloom ? h.bloom : 0.f);
	const float sk = shafts ? h.shafts * .22f : 0.f;
	glUniform4f(L(p_tone, "u_shaftp"), sk, .93f * sk, .80f * sk, 0);
	glUniform1f(L(p_tone, "u_raw"), h.debug ? 1.f : 0.f);
	fs_pass();
	GLuint out = t_ldr.tex[0];

	prof("bloom, tone");
	const float nr[9] = { h.nr_strength, h.nr_colour, h.nr_guard, (float)h.nr_style, (float)h.nr_preset, h.nr_intensity, h.nr_structure, h.nr_tone, (float)h.nr_scale };
	bool aa = false;
	if (dlss && helper) {
		target(t_dlss, ow, oh, { GL_RGBA8 });
		aa = rt_present(t_ldr.fbo, t_guide.fbo, t_dlss.fbo, jpx, -jpy, !reproj_ok, h.dlss5 != 0, nr);
	}
	s_aa = aa ? h.dlss5 ? "DLSS 5" : "DLSS" : h.taa ? "TAA" : "none";
	prof("dlss");
	auto sharpen = [&](int w, int hh) {
		if (h.sharpen <= 0) return;
		target(t_out, w, hh, { GL_RGBA8 });
		bind_target(t_out);
		set_common(p_sharp, w, hh, w, hh);
		tex(p_sharp, 0, "u_src", out), tex(p_sharp, 1, "u_orig", out), tex(p_sharp, 2, "u_depth", depth);
		glUniform1f(L(p_sharp, "u_amount"), h.sharpen), glUniform1f(L(p_sharp, "u_restore"), 0);
		fs_pass();
		out = t_out.tex[0];
	};
	if (aa) {
		s_hist_valid = true; // (the motion vectors need the last camera, not our history)
		out = t_dlss.tex[0];
		sharpen(ow, oh);
	} else if (h.taa) {
		target(t_hist[0], sw, sh, { GL_RGBA16F }), target(t_hist[1], sw, sh, { GL_RGBA16F });
		const int cur = s_hist ^ 1;
		bind_target(t_hist[cur]);
		set_common(p_taa, sw, sh, sw, sh);
		tex(p_taa, 0, "u_src", out), tex(p_taa, 1, "u_hist", t_hist[s_hist].tex[0]), tex(p_taa, 2, "u_depth", depth), tex(p_taa, 3, "u_motion", t_scene.tex[5]);
		reprojection(p_taa, jx, jy);
		glUniform4f(L(p_taa, "u_cur"), 0, 0, reproj_ok ? 1.f : 0.f, .1f);
		fs_pass();
		s_hist = cur, s_hist_valid = true;
		out = t_hist[cur].tex[0];
		sharpen(sw, sh);
	} else s_hist_valid = h.debug == 0 && h.rt;
	prof("taa, sharpen");
	s_prev = s_eye, s_prev_valid = true;
	glDepthMask(GL_TRUE);
	int smoke = 0, fire = 0, units = 0, sea_n = 0;
	for (const Spr& x : b.spr) smoke += (x.fx & 32) != 0, fire += (x.fx & 8) != 0, units += (x.fx & 2) != 0;
	for (uint8_t x : b.water) sea_n += x > 143;
	sprintf(s_stats, "no %u: %d units, %d gun smoke, %d fire, %d%% sea, %d decals, %d cards, %d lines, %d lights, window %d,%d %dx%d cells, zoom %.2f of %.2f, ground %.0f, flat %d, %dx%d, rt %d, aa %s (%s)", b.no, units, smoke, fire, (int)(sea_n * 100 / std::max<size_t>(b.water.size(), 1)), nd, nc, (int)b.lines.size(), nl, b.wx, b.wy, b.wnx, b.wny, g_zoom, h.zoom, gr, b.flat_used, sw, sh, rt, s_aa, rt_status());
	if (!s_prof.v.empty()) {
		std::string l;
		for (auto& [n, ms] : s_prof.v) l += (l.empty() ? "" : ", ") + std::string(n) + " " + std::to_string(ms).substr(0, 5);
		strncat(s_stats, (" | " + l).c_str(), sizeof s_stats - strlen(s_stats) - 1);
	}
	return out;
}

const Camera& hd_camera() { return s_cam; }
bool hd_check() { return body_check(); }
std::string hd_stats() { return s_stats; }
void hd_layers(void (*save)(GLuint, int, int, const char*, int))
{
	save(t_scene.tex[0], t_scene.w, t_scene.h, "colour", 0), save(t_scene.tex[2], t_scene.w, t_scene.h, "normal", 1);
	save(t_scene.tex[4], t_scene.w, t_scene.h, "depth", 2), save(t_ao.tex[0], t_ao.w, t_ao.h, "ao", 0);
	if (s_traced[0]) save(s_traced[0], t_fx.w, t_fx.h, "rtsun", 3), save(s_traced[1], t_fx.w, t_fx.h, "rtgi", 3), save(s_traced[2], t_fx.w, t_fx.h, "rtrefl", 3);
}
