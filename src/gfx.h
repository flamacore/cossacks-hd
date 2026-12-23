// OpenGL helpers and the renderer's thread.
#pragma once
#define GLEW_STATIC
#include "scene.h"
#include "config.h"
#include <GL/glew.h>
#include <GL/wglew.h>
#include <initializer_list>
#include <utility>

struct Target {
	GLuint fbo = 0, tex[8] = {}, depth = 0;
	GLenum fmt[8] = {}, depth_fmt = 0;
	int n = 0, w = 0, h = 0;
	void resize(int w, int h);
};
GLuint gl_program(const char* name, std::initializer_list<std::pair<GLenum, std::string>> stages);
inline GLint L(GLuint p, const char* n) { return glGetUniformLocation(p, n); }

void gfx_start();                          // the game's window is there
void gfx_dump(const char* path, int what, bool wait = true); // (any thread) saves the next picture: 0 the screen, 1 + the layers under it
void gfx_record(const char* path, int n, float fps); // (test) a clip, raw; gfx_recording: pictures still to come
int gfx_recording();
extern bool g_bare;
extern int g_out_w, g_out_h;               // the picture's size

// hd.cpp (renderer's thread)
void hd_init();
GLuint hd_render(const Frame& a, const Frame& b, float t, int w, int h, double now); // from frame a toward b, t 0..1
void hd_upload(const Frame& f);
void hd_layers(void (*save)(GLuint tex, int w, int h, const char* name, int mode));
std::string hd_stats();
bool hd_check(); // (tests)
const Camera& hd_camera();

// waves.cpp
extern const char* FFT_WAVES_GLSL;
bool fft_waves_update(double time, float amp);
void fft_waves_bind(GLuint prog, int unit);
