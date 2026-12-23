#include "gfx.h"
#include <algorithm>
#include <cmath>
#include <mutex>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

float g_aspect = 16 / 9.f;
int g_out_w = 1920, g_out_h = 1080;
static HDC s_dc;
static HGLRC s_ctx;
static GLuint s_vao, s_present, s_ui, s_palette;
static int s_uiw, s_uih;
static Target s_final;
static HANDLE s_dump_done;
static std::mutex s_dump_mx;
static std::string s_dump;
static int s_dump_what;

void Target::resize(int nw, int nh)
{
	if (nw == w && nh == h && fbo) return;
	w = nw, h = nh;
	if (!fbo) glCreateFramebuffers(1, &fbo);
	auto make = [&](GLuint& t, GLenum f, GLenum filter, GLenum at) {
		if (t) glDeleteTextures(1, &t);
		glCreateTextures(GL_TEXTURE_2D, 1, &t);
		glTextureStorage2D(t, 1, f, w, h);
		glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, filter), glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, filter);
		glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE), glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glNamedFramebufferTexture(fbo, at, t, 0);
	};
	GLenum bufs[8];
	for (int i = 0; i < n; i++) make(tex[i], fmt[i], GL_LINEAR, GL_COLOR_ATTACHMENT0 + i), bufs[i] = GL_COLOR_ATTACHMENT0 + i;
	if (depth_fmt) make(depth, depth_fmt, GL_NEAREST, GL_DEPTH_ATTACHMENT);
	glNamedFramebufferDrawBuffers(fbo, n, bufs);
	GLenum st = glCheckNamedFramebufferStatus(fbo, GL_FRAMEBUFFER);
	if (st != GL_FRAMEBUFFER_COMPLETE) logf("framebuffer incomplete %04x (%dx%d)", st, w, h);
}

GLuint gl_program(const char* name, std::initializer_list<std::pair<GLenum, std::string>> stages)
{
	GLuint p = glCreateProgram();
	std::vector<GLuint> sh;
	char log[4096];
	GLint ok;
	for (auto& st : stages) {
		GLuint s = glCreateShader(st.first);
		const char* src = st.second.c_str();
		glShaderSource(s, 1, &src, nullptr);
		glCompileShader(s);
		glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
		if (!ok) glGetShaderInfoLog(s, sizeof log, nullptr, log), logf("shader %s (stage %x) failed:\n%s", name, st.first, log);
		glAttachShader(p, s);
		sh.push_back(s);
	}
	glLinkProgram(p);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) {
		glGetProgramInfoLog(p, sizeof log, nullptr, log);
		logf("program %s link failed:\n%s", name, log);
		glDeleteProgram(p);
		p = 0;
	}
	for (GLuint s : sh) glDeleteShader(s);
	return p;
}

static void APIENTRY gl_debug(GLenum, GLenum type, GLuint, GLenum sev, GLsizei, const GLchar* msg, const void*)
{
	static int n;
	if (sev != GL_DEBUG_SEVERITY_NOTIFICATION && type != GL_DEBUG_TYPE_PERFORMANCE && n++ < 40) logf("GL: %s", msg);
}

static bool create_context()
{
	PIXELFORMATDESCRIPTOR pfd = { sizeof pfd, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32 };
	s_dc = GetDC(g_hwnd);
	if (!SetPixelFormat(s_dc, ChoosePixelFormat(s_dc, &pfd), &pfd)) logf("SetPixelFormat failed (%lu)", GetLastError());
	HGLRC tmp = wglCreateContext(s_dc);
	wglMakeCurrent(s_dc, tmp);
	glewExperimental = GL_TRUE;
	if (glewInit() != GLEW_OK) { logf("glewInit failed"); return false; }
	const bool dbg = getenv("COSHD_GLDEBUG") != nullptr;
	int attr[] = { WGL_CONTEXT_MAJOR_VERSION_ARB, 4, WGL_CONTEXT_MINOR_VERSION_ARB, 6, WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
		WGL_CONTEXT_FLAGS_ARB, dbg ? WGL_CONTEXT_DEBUG_BIT_ARB : 0, 0 };
	s_ctx = wglCreateContextAttribsARB ? wglCreateContextAttribsARB(s_dc, nullptr, attr) : nullptr;
	wglMakeCurrent(nullptr, nullptr);
	wglDeleteContext(tmp);
	if (!s_ctx) { logf("OpenGL 4.6 is not available"); return false; }
	wglMakeCurrent(s_dc, s_ctx);
	glewInit();
	glGetError();
	logf("OpenGL %s on %s", glGetString(GL_VERSION), glGetString(GL_RENDERER));
	if (dbg) glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS), glDebugMessageCallback(gl_debug, nullptr);
	if (wglSwapIntervalEXT) wglSwapIntervalEXT(g_test ? 0 : cfg.vsync);
	return true;
}

// the interface (or, without a battlefield, the whole picture) over the 3D view
static const char* PRESENT_VS = R"(#version 460 core
out vec2 v_uv;
void main() { vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); v_uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }
)";
static const char* PRESENT_FS = R"(#version 460 core
in vec2 v_uv;
layout(binding = 0) uniform usampler2D u_ui;
layout(binding = 1) uniform sampler1D u_pal;
layout(binding = 2) uniform sampler2D u_world;
uniform vec4 u_p; // interface size, has world, key
uniform vec4 u_rect; // the interface's place in the window (uv): offset, scale
out vec4 o;
vec4 texel(ivec2 p)
{
	uint i = texelFetch(u_ui, clamp(p, ivec2(0), ivec2(u_p.xy) - 1), 0).r;
	if (u_p.z > 0.5 && i == uint(u_p.w)) return vec4(0.0);
	return vec4(texelFetch(u_pal, int(i), 0).rgb, 1.0);
}
void main()
{
	vec3 w = u_p.z > 0.5 ? texture(u_world, v_uv).rgb : vec3(0.0);
	vec2 uv = (vec2(v_uv.x, 1.0 - v_uv.y) - u_rect.xy) / u_rect.zw;
	if (any(lessThan(uv, vec2(0.0))) || any(greaterThanEqual(uv, vec2(1.0)))) { o = vec4(w, 1.0); return; }
	// sharp bilinear: texels keep their shape, their edges are one window pixel wide
	vec2 q = uv * u_p.xy - 0.5, f = fract(q);
	vec2 s = max(1.0 / max(fwidth(q), vec2(1e-4)), 1.0);
	f = clamp((f - 0.5) * s + 0.5, 0.0, 1.0);
	ivec2 b = ivec2(floor(q));
	vec4 c = mix(mix(texel(b), texel(b + ivec2(1, 0)), f.x), mix(texel(b + ivec2(0, 1)), texel(b + ivec2(1, 1)), f.x), f.y);
	o = vec4(w * (1.0 - c.a) + c.rgb, 1.0);
}
)";

static void save_png(GLuint tex, int w, int h, const char* path, int mode) // 0 colour (rows bottom up), 1 normal, 2 depth, 3 upright
{
	std::vector<float> px((size_t)w * 4);
	std::vector<uint8_t> out((size_t)w * h * 3);
	for (int y = 0; y < h; y++) {
		glGetTextureSubImage(tex, 0, 0, mode == 3 ? y : h - 1 - y, 0, w, 1, 1, GL_RGBA, GL_FLOAT, (GLsizei)(px.size() * 4), px.data());
		for (int x = 0; x < w; x++) {
			float v[3] = { px[x * 4], px[x * 4 + 1], px[x * 4 + 2] };
			if (mode == 1) for (float& c : v) c = c * 0.5f + 0.5f;
			if (mode == 2) v[0] = v[1] = v[0] > 0 ? fmodf(v[0] / 500.f, 1.f) : 0, v[2] = px[x * 4 + 1] / 9.f;
			for (int k = 0; k < 3; k++) out[((size_t)y * w + x) * 3 + k] = (uint8_t)std::clamp(v[k] * 255.f + 0.5f, 0.f, 255.f);
		}
	}
	stbi_write_png(path, w, h, 3, out.data(), w * 3);
}

void gfx_dump(const char* path, int what, bool wait)
{
	{ std::lock_guard<std::mutex> l(s_dump_mx); s_dump = path, s_dump_what = what; }
	if (wait && WaitForSingleObject(s_dump_done, 20000) != WAIT_OBJECT_0) logf("dump timed out");
}
bool g_bare; // (test) the battlefield without the interface
static FILE* s_rec;
static int s_rec_left;
static double s_rec_step, s_rec_next;
void gfx_record(const char* path, int n, float fps) // (test) the next n pictures, fps a second at most: w, h, then ms and RGB rows (bottom up) each
{
	std::lock_guard<std::mutex> l(s_dump_mx);
	if (!s_rec && (s_rec = fopen(path, "wb"))) s_rec_left = n, s_rec_step = 1 / std::max(fps, 1.f), s_rec_next = 0;
}
int gfx_recording() { std::lock_guard<std::mutex> l(s_dump_mx); return s_rec ? s_rec_left : 0; }
static void record_frame(int w, int h, double now) // (s_final is bound)
{
	std::lock_guard<std::mutex> l(s_dump_mx);
	if (!s_rec || now < s_rec_next) return;
	static std::vector<uint8_t> px;
	if (!s_rec_next) { int32_t d[2] = { w, h }; fwrite(d, 4, 2, s_rec); s_rec_next = now; }
	px.resize((size_t)w * h * 3);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
	const uint32_t ms = (uint32_t)(uint64_t)(now * 1000);
	fwrite(&ms, 4, 1, s_rec), fwrite(px.data(), 1, px.size(), s_rec);
	s_rec_next = std::max(s_rec_next + s_rec_step, now - s_rec_step);
	if (--s_rec_left <= 0) fclose(s_rec), s_rec = nullptr;
}
static std::string s_dump_base;
static void save_layer(GLuint tex, int w, int h, const char* name, int mode)
{
	std::string p = s_dump_base;
	p.insert(p.size() - 4, std::string("_") + name);
	save_png(tex, w, h, p.c_str(), mode);
}

static DWORD WINAPI render_thread(void*)
{
	if (!create_context()) return 0;
	glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
	glCreateVertexArrays(1, &s_vao);
	s_present = gl_program("present", { { GL_VERTEX_SHADER, PRESENT_VS }, { GL_FRAGMENT_SHADER, PRESENT_FS } });
	glCreateTextures(GL_TEXTURE_1D, 1, &s_palette);
	glTextureStorage1D(s_palette, 1, GL_RGBA8, 256);
	hd_init();
	if (const char* e = getenv("COSHD_SIZE")) sscanf(e, "%dx%d", &g_out_w, &g_out_h);
	std::shared_ptr<Frame> a, b; // the last two frames
	double t0 = 0, span = 0.05;
	LARGE_INTEGER hz, q;
	QueryPerformanceFrequency(&hz);
	int frames = 0;
	double since = 0;
	for (;;) {
		auto f = scene_latest();
		if (!f) { Sleep(5); continue; }
		QueryPerformanceCounter(&q);
		const double now = double(q.QuadPart) / hz.QuadPart;
		if (f != b) {
			a = b ? b : f, b = f;
			if (a->world != b->world || a->map_id != b->map_id) a = b;
			span = std::clamp(b->t - a->t, 0.005, 0.25);
			t0 = now;
			if (b->world) hd_upload(*b);
			if (b->lx != s_uiw || b->ly != s_uih) {
				glDeleteTextures(1, &s_ui);
				glCreateTextures(GL_TEXTURE_2D, 1, &s_ui);
				glTextureStorage2D(s_ui, 1, GL_R8UI, s_uiw = b->lx, s_uih = b->ly);
			}
			glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
			glTextureSubImage2D(s_ui, 0, 0, 0, b->lx, b->ly, GL_RED_INTEGER, GL_UNSIGNED_BYTE, b->ui.data());
			glTextureSubImage1D(s_palette, 0, 0, 256, GL_RGBA, GL_UNSIGNED_BYTE, b->pal);
		}
		if (!g_test) {
			RECT r;
			GetClientRect(g_hwnd, &r);
			if (r.right > 0 && r.bottom > 0) g_out_w = r.right, g_out_h = r.bottom;
		}
		const int w = g_out_w, h = g_out_h;
		static double last = now;
		static float fps;
		const float dt = (float)std::clamp(now - last, 1e-4, .5);
		last = now, fps += (1 / dt - fps) * std::min(1.f, dt * 2);
		g_zoom += (cfg.zoom - g_zoom) * (1 - expf(-dt * 12));
		if (fabsf(g_zoom - cfg.zoom) < .001f) g_zoom = cfg.zoom;
		static int vsync = cfg.vsync, full = 1;
		if (!g_test && vsync != cfg.vsync && wglSwapIntervalEXT) wglSwapIntervalEXT(vsync = cfg.vsync);
		if (!g_test && full != cfg.fullscreen) full = cfg.fullscreen, window_refresh_mode();
		g_aspect = (float)w / h;
		GLuint world = 0;
		const float t = cfg.smooth ? (float)std::clamp((now - t0) / span, 0.0, 1.0) : 1.f;
		if (b->world) world = hd_render(*a, *b, t, w, h, now);
		if (!s_final.n) s_final.fmt[s_final.n++] = GL_RGBA8;
		s_final.resize(w, h);
		glBindFramebuffer(GL_FRAMEBUFFER, s_final.fbo);
		glViewport(0, 0, w, h);
		glDisable(GL_DEPTH_TEST), glDisable(GL_BLEND);
		glUseProgram(s_present);
		glUniform4f(L(s_present, "u_p"), b->lx, b->ly, b->world, KEY);
		const float s = std::min((float)w / b->lx, (float)h / b->ly), rw = b->lx * s / w, rh = b->ly * s / h;
		glUniform4f(L(s_present, "u_rect"), g_bare && b->world ? 2 : (1 - rw) / 2, (1 - rh) / 2, rw, rh);
		glBindTextureUnit(0, s_ui), glBindTextureUnit(1, s_palette), glBindTextureUnit(2, world);
		glBindVertexArray(s_vao);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		menu_frame(w, h, fps);
		std::string dump;
		{ std::lock_guard<std::mutex> l(s_dump_mx); static int late; if (s_dump.empty()) late = 0; else if (t >= 1 || !b->world || ++late > 40) dump.swap(s_dump); }
		if (!dump.empty()) {
			s_dump_base = dump;
			save_png(s_final.tex[0], w, h, dump.c_str(), 0);
			if (s_dump_what && b->world) hd_layers(save_layer);
			logf("dumped %s; %s", dump.c_str(), hd_stats().c_str());
			SetEvent(s_dump_done);
		}
		if (g_test) record_frame(w, h, now);
		static const bool bench = getenv("COSHD_BENCH") != nullptr;
		if (g_test) { glFinish(); if (!bench) Sleep(4); }
		else {
			glBlitNamedFramebuffer(s_final.fbo, 0, 0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			SwapBuffers(s_dc);
		}
		frames++;
		if (now - since > (g_test ? 3 : 10)) logf("%.0f frames/s", frames / (now - since)), frames = 0, since = now;
	}
}

void gfx_start()
{
	s_dump_done = CreateEventA(nullptr, FALSE, FALSE, nullptr);
	CloseHandle(CreateThread(nullptr, 16 << 20, render_thread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
}
