// The full-screen passes, from poptb-hd (lighting, ambient occlusion, bloom, shafts, depth of field, TAA, guides for the
// ray tracer and DLSS). View space: x right, y up, z forward, in map pixels.
#pragma once
// ---------------------------------------------------------------- shaders
static const char* FS_VS = R"(#version 460 core
out vec2 v_uv;
void main()
{
	vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
	v_uv = p;
	gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// shared by the full-screen passes: view space from a screen point and its depth, and back
static const char* COMMON = R"(#version 460 core
in vec2 v_uv;
uniform vec4 u_proj; // cx, cy, fx, fy (game px)
uniform vec4 u_game; // game w, h, target w, h
vec3 viewPos(vec2 uv, float z)
{
	vec2 g = vec2(uv.x * u_game.x, (1.0 - uv.y) * u_game.y) - 0.5;
	return vec3((g.x - u_proj.x) * z / u_proj.z, (u_proj.y - g.y) * z / u_proj.w, z);
}
vec2 toUV(vec3 p)
{
	vec2 g = vec2(u_proj.x + u_proj.z * p.x / p.z, u_proj.y - u_proj.w * p.y / p.z);
	return vec2((g.x + 0.5) / u_game.x, 1.0 - (g.y + 0.5) / u_game.y);
}
float ign(vec2 px) { return fract(52.9829189 * fract(dot(px, vec2(0.06711056, 0.00583715)))); }
float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
)";

// scalable ambient obscurance (McGuire et al.) on the view depth, half resolution
static const char* AO_FS = R"(
uniform sampler2D u_depth;
uniform sampler2D u_normal;
uniform vec4 u_ao; // radius (game units), strength, frame noise
out vec4 o;
void main()
{
	float z = texture(u_depth, v_uv).r;
	if (z <= 0.0) { o = vec4(1.0); return; }
	vec3 p = viewPos(v_uv, z);
	vec3 n = texture(u_normal, v_uv).xyz;
	float r = u_ao.x;
	float r_uv = r * u_proj.z / z / u_game.x; // the radius on screen
	if (r_uv < 0.0015) { o = vec4(1.0); return; }
	float aspect = u_game.x / u_game.y * u_proj.w / u_proj.z;
	float a0 = ign(gl_FragCoord.xy + u_ao.z * 5.588238) * 6.2831853;
	float sum = 0.0;
	const int N = 12;
	for (int i = 0; i < N; i++) {
		float t = (float(i) + 0.5) / float(N);
		float a = a0 + float(i) * 2.3999632; // golden angle spiral
		vec2 uv = v_uv + vec2(cos(a), sin(a) * aspect) * r_uv * t;
		float zs = texture(u_depth, uv).r;
		if (zs <= 0.0) continue;
		vec3 v = (viewPos(uv, zs) - p) / r; // in units of the radius
		float vv = dot(v, v);
		float vn = dot(v, n);
		float f = max(1.0 - vv, 0.0);
		sum += f * f * f * max((vn - 0.03) / (vv + 0.05), 0.0);
	}
	float ao = max(0.0, 1.0 - sum * 2.5 / float(N) * u_ao.y);
	o = vec4(ao);
}
)";

// depth-aware blur, one direction per pass
static const char* BLUR_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_depth;
uniform vec2 u_dir; // texel step
out vec4 o;
void main()
{
	float z = texture(u_depth, v_uv).r;
	vec4 sum = vec4(0.0);
	float wsum = 0.0;
	for (int i = -4; i <= 4; i++) {
		vec2 uv = v_uv + u_dir * float(i);
		float zs = texture(u_depth, uv).r;
		float w = exp(-float(i * i) / 8.0) * exp(-abs(zs - z) / max(z * 0.02, 1.0));
		sum += texture(u_src, uv) * w;
		wsum += w;
	}
	o = sum / max(wsum, 1e-5);
}
)";

// lighting: the game's image shaped by the sun (shadows, relief), ambient occlusion, point lights, haze
static const char* LIGHT_FS = R"(
uniform sampler2D u_color;
uniform sampler2D u_albedo;
uniform sampler2D u_normal;
uniform sampler2D u_depth;
uniform sampler2D u_aotex;
uniform sampler2DShadow u_shadow;
uniform mat4 u_lmat;
uniform vec4 u_sun;     // xyz view direction toward the sun, w strength
uniform vec4 u_shadowp; // x strength, y softness (shadow texels), z fade start (view depth), w fade end
uniform vec4 u_light;   // x ao strength, y point light strength, z frame noise, w debug view
uniform vec4 u_haze;    // x strength, y start depth, z depth scale
uniform vec3 u_hazecol;
uniform int u_nlights;
uniform vec4 u_lpos[48]; // view xyz, radius
uniform vec4 u_lcol[48]; // rgb
uniform float u_smap;    // 1: the shadow map is there
uniform sampler2D u_rtsun, u_rtgi, u_rtrefl; // traced (upright rows): sun visibility; bounce + AO; reflection + hit
uniform vec4 u_rt;       // x traced sun shadows, y traced AO, z bounce strength, w reflection strength
uniform vec4 u_water;    // x the new sea (terrain.cpp) is drawn, y sun glints, z light through the crests
uniform vec3 u_up;       // world up, view space
uniform vec3 u_skyh, u_skyz; // the level's sky: horizon, zenith
uniform vec3 u_tint;     // the sea's colour
uniform sampler2D u_fog; // the game's fog of war, 128 map pixels a texel
uniform vec4 u_fogp;     // origin (texels), 1 / size; z size 0: none
uniform vec4 u_eye;      // map position of the eye
uniform vec4 u_pitch;    // sin, cos, map size
out vec4 o;
const vec2 POISSON[12] = vec2[](vec2(-0.326, -0.406), vec2(-0.840, -0.074), vec2(-0.696, 0.457), vec2(-0.203, 0.621),
	vec2(0.962, -0.195), vec2(0.473, -0.480), vec2(0.519, 0.767), vec2(0.185, -0.893), vec2(0.507, 0.064),
	vec2(0.896, 0.412), vec2(-0.322, -0.933), vec2(-0.792, -0.598));
float sunShadow(vec3 p, vec3 n, float tag, float z)
{
	if (u_smap < 0.5) return 1.0;
	// normal offset against acne; people (cards facing the camera) step toward the sun past their own card
	float texel = 1.0 / float(textureSize(u_shadow, 0).x);
	vec3 q = p + n * (z * 0.0025) + (tag > 1.5 && tag < 3.5 ? u_sun.xyz * texture(u_depth, v_uv).b : vec3(0.0));
	vec4 lc = u_lmat * vec4(q, 1.0);
	vec3 s = vec3(lc.xy * 0.5 + 0.5, lc.z);
	if (any(lessThan(s.xy, vec2(0.0))) || any(greaterThan(s.xy, vec2(1.0))) || s.z > 1.0) return 1.0;
	float a = ign(gl_FragCoord.xy + u_light.z * 7.0) * 6.2831853;
	mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));
	float lit = 0.0;
	for (int i = 0; i < 12; i++)
		lit += texture(u_shadow, vec3(s.xy + rot * POISSON[i] * u_shadowp.y * texel, s.z - texel * 0.5));
	lit /= 12.0;
	return mix(lit, 1.0, smoothstep(u_shadowp.z, u_shadowp.w, z));
}
void main()
{
	vec4 base = texture(u_color, v_uv);
	vec2 dz = texture(u_depth, v_uv).rg;
	float z = dz.r;
	if (z <= 0.0 || dz.g > 8.5) { o = u_light.w > 0.5 ? vec4(0.0, 0.0, 0.0, 1.0) : base; return; } // nothing there; marks and bars
	vec3 p = viewPos(v_uv, z);
	vec3 n = normalize(texture(u_normal, v_uv).xyz);
	vec3 alb = texture(u_albedo, v_uv).rgb;
	vec2 ruv = vec2(v_uv.x, 1.0 - v_uv.y);
	vec4 gi = u_rt.y > 0.5 || u_rt.z > 0.0 ? texture(u_rtgi, ruv) : vec4(0.0, 0.0, 0.0, 1.0);
	float ao = mix(1.0, min(texture(u_aotex, v_uv).r, u_rt.y > 0.5 ? gi.a : 1.0), u_light.x);
	vec3 c;
	float lit, ndl;
	vec3 add = vec3(0.0);
	vec4 rf = vec4(0.0);
	if (u_water.x > 0.5 && abs(dz.g - 4.0) < 0.5) {
		// the sea (its colour is the light that came up through it: the bed, absorbed, and the water's own)
		lit = sunShadow(p, n, dz.g, z);
		if (u_rt.x > 0.5) lit = min(lit, texture(u_rtsun, ruv).r);
		lit = mix(1.0, lit, u_shadowp.x);
		vec3 V = -normalize(p), N = n, L = u_sun.xyz;
		float ndv = dot(N, V);
		if (ndv < 0.03) N = normalize(N + V * (0.03 - ndv)), ndv = 0.03;
		ndl = dot(N, L);
		// reflection: the sky by the reflected direction, or what the rays hit
		vec3 R = reflect(-V, N);
		float el = dot(R, u_up);
		vec3 refl = el > 0.0 ? mix(u_skyh, u_skyz, sqrt(clamp(el, 0.0, 1.0))) : u_skyh * 0.75;
		if (u_rt.w > 0.0) {
			rf = texture(u_rtrefl, ruv);
			refl = mix(refl, rf.rgb, clamp(rf.a * 1.2, 0.0, 1.0) * clamp(u_rt.w * 1.5, 0.0, 1.0));
		}
		float F = 0.02 + 0.98 * pow(1.0 - ndv, 5.0);
		// the sun's glints (GGX, glassy)
		vec3 H = normalize(V + L);
		float ndh = max(dot(N, H), 0.0), a2 = 0.0049 + 0.5 * alb.b * alb.b; // + 2 x the unresolved slope variance
		float dd = ndh * ndh * (a2 - 1.0) + 1.0;
		float Fh = 0.02 + 0.98 * pow(1.0 - max(dot(H, V), 0.0), 5.0);
		float spec = a2 / (3.14159 * dd * dd) * Fh / (4.0 * max(ndv, 0.1)) * step(0.0, ndl);
		vec3 sunc = vec3(1.0, 0.93, 0.80) * u_sun.w;
		float high = max(dot(u_up, L), 0.0);
		vec3 body = base.rgb * mix(0.55, 1.0, lit) * (0.8 + 0.3 * u_sun.w * high);
		// light through the crests, most when looking toward the sun
		float sss = alb.g * (0.3 + 2.0 * pow(max(dot(-V, L), 0.0), 4.0)) * lit * u_sun.w * u_water.z;
		vec3 hue = u_tint / max(max(u_tint.r, max(u_tint.g, u_tint.b)), 1e-3); // the level's sea colour
		body += hue * sss * 0.25;
		c = mix(body, refl, F) + sunc * spec * lit * u_water.y;
		// foam: white, lit like a rough surface
		vec3 fc = vec3(0.92, 0.95, 0.97) * (0.5 + 0.5 * lit * clamp(ndl * 0.6 + 0.4, 0.0, 1.0)) * (0.75 + 0.3 * u_sun.w);
		c = mix(c, fc, clamp(alb.r, 0.0, 1.0));
	} else {

	// sun: shadows only where it would shine; relief: a little brighter facing it, darker turned away
	ndl = dot(n, u_sun.xyz);
	lit = sunShadow(p, n, dz.g, z);
	if (u_rt.x > 0.5) lit = min(lit, texture(u_rtsun, ruv).r); // the map: crisp near; the rays: all the way out
	float shade = 1.0 - u_shadowp.x * (1.0 - lit) * smoothstep(-0.05, 0.25, ndl);
	shade *= 1.0 + 0.18 * (clamp(ndl, -1.0, 1.0) - 0.45);
	// relief (as d2-hd's): bumps turned toward the sun brighter, away darker, flat ground unchanged; a third of it in
	// the shade, where the sky still lights them
	float rb = dz.g < 1.5 ? texture(u_depth, v_uv).b : 0.0, gloss = floor((rb + 2.0) / 4.0); // relief + 4 x gloss (render.cpp)
	rb -= 4.0 * gloss, gloss /= 63.0;
	shade *= clamp(1.0 + 3.0 * rb * mix(0.35, 1.0, lit), 0.25, 2.5);
	// up to 1 the sun shapes the game's own lighting; past it, it shines harder on what it reaches, by how squarely
	float s1 = min(u_sun.w, 1.0), s2 = max(u_sun.w - 1.0, 0.0) * 0.5; // at 3: twice as bright in full sun
	float direct = lit * smoothstep(0.0, 0.3, ndl) * (0.35 + 0.65 * clamp(ndl, 0.0, 1.0));
	c = base.rgb * mix(1.0, shade, s1) * (1.0 + s2 * direct * vec3(1.0, 0.95, 0.86)) * ao;
	// glossy ground (wet sand, snow): the sun's highlight (GGX, rougher as it dries)
	if (gloss > 0.0) {
		vec3 V = -normalize(p), H = normalize(V + u_sun.xyz);
		float ndh = max(dot(n, H), 0.0), a2 = mix(0.09, 0.0025, gloss), dd = ndh * ndh * (a2 - 1.0) + 1.0;
		float F = 0.02 + 0.98 * pow(1.0 - max(dot(H, V), 0.0), 5.0);
		float spec = min(a2 / (3.14159 * dd * dd) * F / (4.0 * max(dot(n, V), 0.1)), 40.0) * step(0.0, ndl);
		c += vec3(1.0, 0.93, 0.80) * u_sun.w * spec * lit * gloss;
	}

	// point lights (wrapped so people, cards facing the camera, catch them too)
	for (int i = 0; i < u_nlights; i++) {
		vec3 l = u_lpos[i].xyz - p;
		float d = length(l);
		float r = u_lpos[i].w;
		if (d >= r) continue;
		float x = d / r;
		float att = (1.0 - x * x) * (1.0 - x * x) / (1.0 + 16.0 * x * x);
		float wrap = clamp(dot(n, l / max(d, 1e-3)) * 0.7 + 0.3, 0.0, 1.0);
		add += u_lcol[i].rgb * att * wrap;
	}
	c += alb * add * u_light.y * ao;
	c += alb * gi.rgb * u_rt.z; // sunlight bounced off what's around

	// reflections on the game's own sea: the sky by Fresnel (strong toward the horizon), what's on the shore a little more
	if (u_rt.w > 0.0 && abs(dz.g - 4.0) < 0.5) {
		rf = texture(u_rtrefl, ruv);
		float fres = 0.04 + 0.96 * pow(1.0 - clamp(dot(n, -normalize(p)), 0.0, 1.0), 5.0);
		c = mix(c, rf.rgb, clamp(u_rt.w * mix(fres, 0.25 + 0.75 * fres, rf.a), 0.0, 1.0));
	}
	}

	// distance haze toward the air colour
	float h = 1.0 - exp(-max(z - u_haze.y, 0.0) * u_haze.z);
	c = mix(c, u_hazecol, clamp(h * u_haze.x, 0.0, 0.85));

	// the fog of war lies on the game's flat projection: map y less twice the height
	vec3 wp = u_eye.xyz + vec3(p.x, -p.y * u_pitch.x - p.z * u_pitch.y, p.y * u_pitch.y - p.z * u_pitch.x);
	float seen = 1.0;
	if (u_fogp.z > 0.0) {
		vec2 fuv = ((vec2(wp.x, wp.y - 2.0 * wp.z / 1.1547005) / 128.0 + 0.5) - u_fogp.xy) * u_fogp.zw;
		seen = 1.0 - smoothstep(0.22, 0.376, texture(u_fog, fuv).r);
	}
	vec2 rim = min(wp.xy, u_pitch.zw - wp.xy); // the map ends
	seen *= smoothstep(-40.0, 60.0, min(rim.x, rim.y));
	if (dz.g < 8.5) c = mix(vec3(luma(c)) * 0.3, c, seen) * seen;

	int dbg = int(u_light.w + 0.5);
	if (dbg == 1) c = n * 0.5 + 0.5;
	else if (dbg == 2) c = vec3(fract(z / 1000.0), z / 20000.0, dz.g / 9.0);
	else if (dbg == 3) c = vec3(ao);
	else if (dbg == 4) c = vec3(lit) * (ndl > 0.0 ? 1.0 : 0.5);
	else if (dbg == 5) c = add * u_light.y + vec3(0.05);
	else if (dbg == 6) c = vec3(texture(u_rtsun, ruv).r);
	else if (dbg == 7) c = vec3(gi.a);
	else if (dbg == 8) c = gi.rgb * 3.0;
	else if (dbg == 9) c = rf.rgb;
	o = vec4(c, 1.0);
}
)";

// volumetric sunlight: march the view ray through the shadow map (half resolution, noise averaged by TAA)
static const char* SHAFT_FS = R"(
uniform sampler2D u_depth;
uniform sampler2DShadow u_shadow;
uniform mat4 u_lmat;
uniform vec4 u_sun;   // view direction toward the sun, w strength
uniform vec4 u_march; // x max distance, y frame noise, z near start
out vec4 o;
void main()
{
	float z = texture(u_depth, v_uv).r;
	vec3 dir = normalize(viewPos(v_uv, 1.0));
	float tmax = z > 0.0 ? length(viewPos(v_uv, z)) : u_march.x;
	tmax = min(tmax, u_march.x);
	float t0 = u_march.z;
	const int N = 16;
	float j = ign(gl_FragCoord.xy + u_march.y * 3.1);
	float lit = 0.0;
	for (int i = 0; i < N; i++) {
		float t = mix(t0, tmax, (float(i) + j) / float(N));
		vec4 lc = u_lmat * vec4(dir * t, 1.0);
		vec3 s = vec3(lc.xy * 0.5 + 0.5, lc.z);
		float v = (any(lessThan(s.xy, vec2(0.0))) || any(greaterThan(s.xy, vec2(1.0))) || s.z > 1.0) ? 1.0 : texture(u_shadow, s);
		lit += v;
	}
	lit /= float(N);
	// forward scattering: brighter looking toward the sun
	float mu = dot(dir, u_sun.xyz);
	float phase = 0.35 + 0.65 * pow(max(mu, 0.0), 6.0);
	float amount = clamp((tmax - t0) / u_march.x, 0.0, 1.0);
	o = vec4(vec3(lit * phase * amount), amount);
}
)";

// bloom: bright pass + 13-tap downsample, tent upsample (Jimenez, CoD AW)
static const char* DOWN_FS = R"(
uniform sampler2D u_src;
uniform vec2 u_texel; // source texel
uniform int u_first;  // 1: bright pass from the lit image + glow
uniform sampler2D u_emit;
uniform float u_threshold;
out vec4 o;
vec3 tap(vec2 uv)
{
	vec3 c = texture(u_src, uv).rgb;
	if (u_first != 0) c = max(c - u_threshold, 0.0) + texture(u_emit, uv).rgb * 0.6;
	return c;
}
void main()
{
	vec2 t = u_texel;
	vec3 a = tap(v_uv + t * vec2(-2, 2)), b = tap(v_uv + t * vec2(0, 2)), c = tap(v_uv + t * vec2(2, 2));
	vec3 d = tap(v_uv + t * vec2(-2, 0)), e = tap(v_uv), f = tap(v_uv + t * vec2(2, 0));
	vec3 g = tap(v_uv + t * vec2(-2, -2)), h = tap(v_uv + t * vec2(0, -2)), i = tap(v_uv + t * vec2(2, -2));
	vec3 j = tap(v_uv + t * vec2(-1, 1)), k = tap(v_uv + t * vec2(1, 1)), l = tap(v_uv + t * vec2(-1, -1)), m = tap(v_uv + t * vec2(1, -1));
	vec3 r = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
	o = vec4(r, 1.0);
}
)";

static const char* UP_FS = R"(
uniform sampler2D u_src;  // the smaller level
uniform vec2 u_texel;
out vec4 o;
void main()
{
	vec2 t = u_texel;
	vec3 r = texture(u_src, v_uv).rgb * 4.0;
	r += (texture(u_src, v_uv + vec2(t.x, 0)).rgb + texture(u_src, v_uv - vec2(t.x, 0)).rgb + texture(u_src, v_uv + vec2(0, t.y)).rgb + texture(u_src, v_uv - vec2(0, t.y)).rgb) * 2.0;
	r += texture(u_src, v_uv + t).rgb + texture(u_src, v_uv - t).rgb + texture(u_src, v_uv + vec2(t.x, -t.y)).rgb + texture(u_src, v_uv + vec2(-t.x, t.y)).rgb;
	o = vec4(r / 16.0, 1.0);
}
)";

// tone mapping and grading -> display image (before the anti-aliasing)
static const char* TONE_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_bloom;
uniform sampler2D u_shafts;
uniform vec4 u_tone;    // exposure, contrast, saturation, bloom
uniform vec4 u_shaftp;  // rgb sun colour * strength
uniform float u_raw;    // 1: debug view, no grading
out vec4 o;
vec3 shoulder(vec3 c)
{
	// identity below the knee, smooth roll-off above (the game's image is display-referred: keep it)
	const float k = 0.75;
	vec3 x = max(c - k, 0.0);
	return min(c, vec3(k)) + (1.0 - k) * (1.0 - exp(-x / (1.0 - k)));
}
void main()
{
	vec3 c = texture(u_src, v_uv).rgb;
	if (u_raw > 0.5) { o = vec4(c, 1.0); return; }
	c += texture(u_bloom, v_uv).rgb * u_tone.w;
	vec4 sh = texture(u_shafts, v_uv);
	c += u_shaftp.rgb * sh.rgb;
	c *= u_tone.x;
	c = shoulder(c);
	float l = luma(c);
	c = mix(vec3(l), c, u_tone.z);
	c = clamp((c - 0.5) * u_tone.y + 0.5, 0.0, 1.0);
	o = vec4(c, 1.0);
}
)";

// temporal anti-aliasing: reproject through the game's camera, clip history to the neighbourhood (YCoCg)
static const char* TAA_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_hist;
uniform sampler2D u_depth;
out vec4 o;
vec3 ycocg(vec3 c) { return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b); }
vec3 rgb(vec3 y) { return vec3(y.x + y.y - y.z, y.x + y.z, y.x - y.y - y.z); }
void main()
{
	vec2 texel = 1.0 / u_game.zw;
	vec3 c = texture(u_src, v_uv).rgb;
	vec2 dz0 = texture(u_depth, v_uv).rg;
	if (u_cur.z < 0.5 || (dz0.r <= 0.0 && abs(dz0.g - 6.0) > 0.5)) { o = vec4(c, 1.0); return; } // interface: as is
	// nearest depth of the 3x3 (edges keep the foreground's motion)
	float z = texture(u_depth, v_uv).r;
	vec3 m1 = vec3(0.0), m2 = vec3(0.0);
	for (int y = -1; y <= 1; y++)
		for (int x = -1; x <= 1; x++) {
			vec2 uv = v_uv + vec2(x, y) * texel;
			vec3 s = ycocg(texture(u_src, uv).rgb);
			m1 += s, m2 += s * s;
			float zs = texture(u_depth, uv).r;
			if (zs > 0.0 && (z <= 0.0 || zs < z)) z = zs;
		}
	vec2 puv = prevUV(v_uv - u_jit, z);
	if (any(lessThan(puv, vec2(0.0))) || any(greaterThan(puv, vec2(1.0)))) { o = vec4(c, 1.0); return; }
	vec3 h = ycocg(texture(u_hist, puv).rgb);
	vec3 mu = m1 / 9.0, sigma = sqrt(max(m2 / 9.0 - mu * mu, 0.0));
	vec3 hi = mu + sigma * 1.25;
	// clip toward the centre of the box (less flicker than clamping)
	vec3 d = h - mu;
	vec3 ext = max(hi - mu, vec3(1e-4));
	float k = max(max(abs(d.x) / ext.x, abs(d.y) / ext.y), abs(d.z) / ext.z);
	if (k > 1.0) h = mu + d / k;
	vec3 r = rgb(mix(h, ycocg(c), u_cur.w));
	o = vec4(max(r, 0.0), 1.0);
}
)";

// for poprt (upright rows, as D3D has them): depth 0..1 and motion vectors (render px to last frame, y down)
static const char* GUIDE_FS = R"(
uniform sampler2D u_depth;
layout(location = 0) out vec4 o_depth;
layout(location = 1) out vec4 o_motion;
void main()
{
	vec2 uv = vec2(v_uv.x, 1.0 - v_uv.y);
	ivec2 sz = textureSize(u_depth, 0);
	vec2 dz = texelFetch(u_depth, min(ivec2(uv * vec2(sz)), sz - 1), 0).rg;
	float z = dz.r;
	o_depth = vec4(z > 0.0 ? 1.0 - 32.0 / max(z, 32.0) : 1.0);
	vec2 mv = vec2(0.0);
	if (u_cur.z > 0.5 && (z > 0.0 || abs(dz.g - 6.0) < 0.5)) { // the world and the sky; the interface stays put
		vec2 c = uv - u_jit;
		vec2 p = prevUV(c, z);
		if (p.x >= 0.0) mv = (p - c) * u_game.zw * vec2(1.0, -1.0);
	}
	o_motion = vec4(mv, 0.0, 0.0);
}
)";

// for the ray tracer, at its resolution (upright, nearest: depths never mixed across edges): view normal + depth, albedo + class
static const char* FXG_FS = R"(
uniform sampler2D u_normal;
uniform sampler2D u_albedo;
uniform sampler2D u_depth;
layout(location = 0) out vec4 o_geom;
layout(location = 1) out vec4 o_alb;
void main()
{
	ivec2 sz = textureSize(u_depth, 0);
	ivec2 p = min(ivec2(vec2(v_uv.x, 1.0 - v_uv.y) * vec2(sz)), sz - 1);
	vec2 dz = texelFetch(u_depth, p, 0).rg;
	vec3 n = texelFetch(u_normal, p, 0).xyz;
	vec3 d = texelFetch(u_depth, p, 0).rgb;
	o_geom = vec4((dot(n, n) > 1e-8 ? normalize(n) : vec3(0.0, 0.0, -1.0)) * (d.g > 1.5 && d.g < 3.5 ? 1.0 + d.b : 1.0), dz.r);
	o_alb = vec4(texelFetch(u_albedo, p, 0).rgb, dz.g / 9.0);
}
)";

// contrast-adaptive sharpening (after TAA / DLSS); after DLSS it also puts the interface back as it was
static const char* SHARP_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_orig;
uniform sampler2D u_depth;
uniform float u_amount;
uniform float u_restore;
out vec4 o;
void main()
{
	vec2 t = 1.0 / u_game.zw;
	if (u_restore > 0.5) {
		vec2 dz = texture(u_depth, v_uv).rg;
		if (dz.r <= 0.0 && abs(dz.g - 6.0) > 0.5) { o = vec4(texture(u_orig, v_uv).rgb, 1.0); return; }
	}
	vec3 c = texture(u_src, v_uv).rgb;
	vec3 n = texture(u_src, v_uv + vec2(0, t.y)).rgb, s = texture(u_src, v_uv - vec2(0, t.y)).rgb;
	vec3 e = texture(u_src, v_uv + vec2(t.x, 0)).rgb, w = texture(u_src, v_uv - vec2(t.x, 0)).rgb;
	vec3 mn = min(c, min(min(n, s), min(e, w))), mx = max(c, max(max(n, s), max(e, w)));
	vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, 1e-4), 0.0, 1.0));
	vec3 wgt = -amp * mix(0.125, 0.2, u_amount);
	vec3 r = (c + (n + s + e + w) * wgt) / (1.0 + 4.0 * wgt);
	o = vec4(mix(c, clamp(r, 0.0, 1.0), clamp(u_amount * 2.0, 0.0, 1.0)), 1.0);
}
)";

// Depth of field: a thin lens, its blur circle B |1 - focus / z| (B: the blur far away). It focuses by itself on the
// middle of the screen, as a camera does: the median depth of a 5 x 5 grid there (the sky and the interface don't
// count), eased over time.
static const char* FOCUS_FS = R"(
uniform sampler2D u_depth;
uniform sampler2D u_emit; // a: the interface's cover
uniform sampler2D u_prev; // last frame's focus (1 x 1)
uniform vec2 u_ease;      // how far toward the new focus this frame, 1: the last one is there
out vec4 o;
void main()
{
	ivec2 sz = textureSize(u_depth, 0);
	float d[25];
	int n = 0;
	for (int y = 0; y < 5; y++)
		for (int x = 0; x < 5; x++) {
			ivec2 p = ivec2((vec2(0.38) + vec2(x, y) * 0.06) * vec2(sz));
			float z = texelFetch(u_depth, p, 0).r;
			if (z > 0.0 && texelFetch(u_emit, p, 0).a < 0.5) d[n++] = z;
		}
	for (int i = 1; i < n; i++) {
		float v = d[i];
		int j = i - 1;
		for (; j >= 0 && d[j] > v; j--) d[j + 1] = d[j];
		d[j + 1] = v;
	}
	float prev = texelFetch(u_prev, ivec2(0), 0).r, f = prev;
	if (n > 0) f = u_ease.y > 0.5 ? exp(mix(log(prev), log(d[n / 2]), u_ease.x)) : d[n / 2];
	else if (u_ease.y < 0.5) f = 1e6;
	o = vec4(f);
}
)";

// The blur at half resolution, in one pass (D. Gustafsson's "bokeh depth of field in a single pass"): a golden-angle
// spiral out to the largest blur; a point adds in where its own blur circle reaches the centre, one behind the centre
// no wider than twice the centre's (a sharp front keeps its edge, a blurred front spreads over what's behind it).
// Alpha: how much of the blurred picture to take (the point's own blur, or a nearer one's over it).
static const char* DOF_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_depth;
uniform sampler2D u_emit;
uniform sampler2D u_focus;
uniform vec4 u_dof; // blur far away (this target's px), the largest, the spiral's step
out vec4 o;
ivec2 full(vec2 uv) { ivec2 s = textureSize(u_depth, 0); return clamp(ivec2(uv * vec2(s)), ivec2(0), s - 1); }
float zAt(vec2 uv) { float z = texelFetch(u_depth, full(uv), 0).r; return z > 0.0 ? z : 1e7; } // the sky: far away
float coc(float z, float zf) { return min(u_dof.x * abs(1.0 - zf / z), u_dof.y); }
void main()
{
	float zf = texelFetch(u_focus, ivec2(0), 0).r;
	vec2 px = 1.0 / u_game.zw;
	float zc = zAt(v_uv), rc = coc(zc, zf);
	vec3 sum = texture(u_src, v_uv).rgb;
	float tot = 1.0, near = 0.0, r = u_dof.z;
	for (float a = 0.0; r < u_dof.y; a += 2.39996323) {
		vec2 uv = v_uv + vec2(cos(a), sin(a)) * px * r;
		float z = zAt(uv), rs = coc(z, zf);
		if (z > zc) rs = min(rs, rc * 2.0);
		float m = smoothstep(r - 0.5, r + 0.5, rs) * (1.0 - min(texelFetch(u_emit, full(uv), 0).a, 1.0)); // not the interface
		sum += mix(sum / tot, texture(u_src, uv).rgb, m);
		tot += 1.0;
		if (z < zc) near = max(near, rs * m);
		r += u_dof.z / r;
	}
	o = vec4(sum / tot, smoothstep(0.25, 1.0, max(rc, near)));
}
)";

// over the sharp picture at full resolution; the interface stays sharp
static const char* DOFMIX_FS = R"(
uniform sampler2D u_src;
uniform sampler2D u_blur;
uniform sampler2D u_emit;
out vec4 o;
void main()
{
	vec3 c = texture(u_src, v_uv).rgb;
	vec4 b = texture(u_blur, v_uv);
	o = vec4(mix(c, b.rgb, b.a * (1.0 - min(texture(u_emit, v_uv).a, 1.0))), 1.0);
}
)";

