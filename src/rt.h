// cossrt.exe, the ray tracing and DLSS helper (helper/cossrt_shared.h), seen from the renderer. rt_bridge.cpp
#pragma once
#include "../helper/cossrt_shared.h"
const char* rt_status();
bool rt_traces();
bool rt_dlss();
bool rt_ready(int w, int h, int ow, int oh, int fw, int fh); // starts it, asks for images; true: they are there
CossrtGeometry& rt_geometry();
bool rt_trace(GLuint guide_fbo, GLuint fx_fbo, const CossrtTrace& t, bool reset, GLuint out[3]);
bool rt_present(GLuint color_fbo, GLuint guide_fbo, GLuint target_fbo, float jx, float jy, bool reset, bool dlss5, const float nr[9]);
