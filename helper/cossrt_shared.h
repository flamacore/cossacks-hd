/* cossrt: what ddraw.dll (32-bit OpenGL, in Cossacks: Back to War) and cossrt.exe (64-bit D3D12: NVIDIA NGX, DXR)
 * share. Same design as d2rt (D2GL HD-2D), with real 3D geometry instead of a height grid.
 *
 * DLSS (NGX) is 64-bit only and the game is 32-bit, so DLSS and ray tracing run in a helper process on the same GPU.
 * The helper creates the images as shared D3D12 resources plus one shared fence and duplicates their NT handles into
 * the game, which imports them into OpenGL (EXT_memory_object_win32 / EXT_semaphore_win32): pictures stay on the GPU.
 *
 * Request N (lockstep, one at a time): the game fills the inputs, signals the fence to 2N-1, writes slot N%4, bumps
 * `submitted` and sets the "go" event. The helper queues a GPU wait for 2N-1, its work and a signal of 2N, then writes
 * `acked` and sets the "ack" event. Only then does the game queue its GPU wait for 2N and read the outputs.
 * Two kinds of request per frame: COSSRT_TRACE (ray tracing, before the lighting pass; the frame's triangles are in this
 * shared memory) and COSSRT_PRESENT (DLSS, on the tone-mapped world).
 *
 * Images: inputs are shared buffers the game reads its pictures into (OpenGL writes to shared textures don't reach
 * D3D12), outputs shared textures the helper writes. Rows upright (top row first). Shared memory: Local\COSSRT_<pid>.
 *
 * MIT licence. */
#pragma once
#include <stdint.h>

#define COSSRT_MAGIC 0x54525343u // "CSRT"
#define COSSRT_VERSION 2
#define COSSRT_SLOTS 4
#define COSSRT_MAX_TRIS 262144
#define COSSRT_MAX_PICS 8192 // different sprites in a frame
#define COSSRT_MASK_W 32 // a sprite's outline: 32 x 64 bits, row 0 at the bottom
#define COSSRT_MASK_H 64
#define COSSRT_THUMB_W 8 // and its colours, small (reflections, bounced light)
#define COSSRT_THUMB_H 16

enum {
	// inputs (buffers)
	COSSRT_COLOR,  // RGBA8   render size: the tone-mapped world, before anti-aliasing
	COSSRT_DEPTH,  // R32F    render size: 0 near .. 1 far
	COSSRT_MOTION, // RG16F   render size: render px from this pixel to where it was last frame (y down), jitter removed
	COSSRT_GEOM,   // RGBA32F fx size: view-space normal xyz times (1 + how far a sprite must look past itself), view depth w (0: nothing there)
	COSSRT_ALBEDO, // RGBA8   fx size: surface colour, a: surface class / 9 (hd.h DrawClass)
	COSSRT_INPUTS,
	// outputs (textures)
	COSSRT_OUT = COSSRT_INPUTS, // RGBA8 output size: DLSS result
	COSSRT_SUN,                // RGBA8 fx size: r sun visibility
	COSSRT_GI,                 // RGBA16F fx size: rgb bounced sunlight, a ambient occlusion
	COSSRT_REFL,               // RGBA16F fx size: rgb reflected light (geometry or sky), a how much of it is geometry
	COSSRT_IMAGES
};
static const uint8_t COSSRT_BPP[COSSRT_IMAGES] = { 4, 4, 4, 16, 4, 4, 4, 8, 8 };
static const uint8_t COSSRT_IS_FX[COSSRT_IMAGES] = { 0, 0, 0, 1, 1, 0, 1, 1, 1 };
#define COSSRT_PITCH(w, bpp) ((((uint32_t)(w)) * (uint32_t)(bpp) + 255u) & ~255u) // input buffer row bytes

enum { // status bits from the helper
	COSSRT_OK_DEVICE = 1, // D3D12 device on the game's GPU
	COSSRT_OK_DLSS = 2,   // DLSS Super Resolution available (nvngx_dlss.dll)
	COSSRT_OK_DLSS5 = 4,  // DLSS 5 model loaded (nvngx_dlssnr.dll, unofficial)
	COSSRT_OK_RT = 8,     // DXR inline ray queries available
	COSSRT_DEAD = 0x80000000u,
};

enum { COSSRT_PRESENT, COSSRT_TRACE };

// triangle info bits (geometry.info)
#define COSSRT_CARD 0x80000000u  // a sprite: tested against its outline
#define COSSRT_HALF 0x40000000u  // second triangle of the card (bl, tr, tl); first is (bl, br, tr)
#define COSSRT_SEEN 0x20000000u  // the picture of a building: for reflections only
#define COSSRT_BODY 0x10000000u  // and its body: for everything else, solid
#define COSSRT_INDEX 0xffffu     // picture (mask, thumb)

typedef struct {
	float proj[4];      // cx, cy, fx, fy: screen = (cx + fx x / z, cy - fy y / z), game px
	float game[2];      // game size (px)
	float render[2];    // render size (px), for the motion vectors
	float sun[4];       // view-space direction toward the sun, w strength
	float sun_color[4]; // rgb, w angular radius (radians)
	uint32_t effects;   // bits: 1 sun shadows, 2 AO, 4 GI, 8 reflections
	float ao_radius;    // game units
	float gi_reach;     // game units
	float refl_length;  // game units
	int32_t ao_rays, gi_rays, shadow_rays;
	float temporal;     // weight of each new frame (1: no history)
	uint32_t world_tris, card_tris; // triangles in geometry: [0, world) opaque world, [world, world + card) cards
	uint32_t pics;        // masks and thumbs in geometry
	float up[4];          // view-space world up
	float sky_horizon[4]; // the level's sky (rgb): what reflections that hit nothing see
	float sky_zenith[4];
} CossrtTrace;

typedef struct {
	uint32_t frame;
	uint32_t kind;          // COSSRT_PRESENT or COSSRT_TRACE
	uint32_t width, height; // images of this request (render or effects size)
	uint32_t reset;         // history invalid (camera jumped)
	// COSSRT_PRESENT
	float jitter[2];        // render px the projection moved this frame (x right, y down)
	uint32_t dlss;          // 0 off, 1 on (upscales from the render size to the output size)
	uint32_t dlss5;         // 1: run the DLSS 5 model on the result
	float nr[9];            // DLSS 5: strength, colour, guard, style, preset, intensity, structure, tone, resolution %
	// COSSRT_TRACE
	CossrtTrace rt;
} CossrtFrame;

typedef struct { // this frame's triangles in view space (x right, y up, z forward, game units), written with the trace
	float pos[COSSRT_MAX_TRIS * 9];          // 3 vertices per triangle
	uint32_t color[COSSRT_MAX_TRIS];         // RGBA8 surface colour (r in the low byte)
	uint32_t info[COSSRT_MAX_TRIS];          // COSSRT_CARD | COSSRT_HALF | card index
	uint32_t mask[COSSRT_MAX_PICS][COSSRT_MASK_W * COSSRT_MASK_H / 32];
	uint32_t thumb[COSSRT_MAX_PICS][COSSRT_THUMB_W * COSSRT_THUMB_H]; // RGBA8
} CossrtGeometry;

typedef struct {
	uint32_t magic, version;
	uint32_t game_pid;
	uint32_t luid_low, luid_high; // the game's GPU (OpenGL DEVICE_LUID)
	volatile uint32_t quit;      // game -> helper: exit now

	volatile uint32_t req_gen, req_w, req_h, req_out_w, req_out_h, req_fx_w, req_fx_h; // game asks for images of these sizes
	volatile uint32_t ready_gen;            // helper made them
	uint64_t image_bytes[COSSRT_IMAGES];     // allocation sizes, for the OpenGL import
	uint64_t handle[COSSRT_IMAGES + 1];      // the images, then the fence: NT handles in the game process (it closes them)

	volatile uint32_t status; // COSSRT_OK_* bits
	char message[256];        // one line for the menu

	volatile uint32_t dlss_done; // the last present: the output is there
	volatile uint32_t submitted, acked;
	CossrtFrame slot[COSSRT_SLOTS];
	CossrtGeometry geo;
} CossrtShared;
