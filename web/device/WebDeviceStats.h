// What the Direct3D 8 device of the browser port did, for the log of the frames (WebD3D8.cpp, WebMain.cpp).
#pragma once

#include <emscripten.h>

#include <atomic>

// What the device did since the log of the frames last said it (WebMain.cpp), for where a frame goes.
struct WebDeviceStats
{
	int draws = 0;
	int targets = 0;           ///< Framebuffers bound for drawing: each costs a GPU of tiles a store and a load
	int clears = 0;
	int reads = 0;             ///< Pixels read back from a framebuffer, which waits for the GPU
	int bufferUpdates = 0;     ///< Parts of buffers given again (glBufferSubData) between draws
	int textureUpdates = 0;    ///< Levels of textures given again between draws
	double drawMs = 0.0;       ///< In the draw calls: the states, the program, the uploads and the calls of GL
	double presentMs = 0.0;
	double uploadBytes = 0.0;  ///< Vertices, indices and textures given to GL
	double ringUniformBytes = 0.0, ringRecordBytes = 0.0, ringStreamBytes = 0.0;  ///< WebGPU: of them, its rings of a frame
	double gpuMs = 0.0;        ///< What the GPU took for the frames it measured, where the browser has timer queries
	int gpuFrames = 0;
	int repeats = 0;           ///< WebGPU: draws of the pipeline, textures, buffers and range of the draw before, but for their uniforms
	int repeatsLit = 0;        ///< ... and with its lighting too: only what the draw block holds (the transform) differs
	int stageFilters[4] = {};  ///< Draws by the minification filter of their first texture: none, point, linear, anisotropic
	int anisotropy = 0;        ///< The highest anisotropy an anisotropic first texture was drawn with
	int instancedDraws = 0;    ///< The modern renderer: instanced draws (among the draws), and the instances of them
	int instances = 0;
	int spriteDraws = 0;       ///< ... and draws of sprites (among the draws)
	int lightSetUpdates = 0;   ///< ... and how often the light sets went to the GPU
	double streamSkinBytes = 0.0;   ///< WebGPU: of its stream, the vertices of a dynamic buffer drawn with static indices (the skins)
	double streamSortedBytes = 0.0; ///< ... and those drawn with dynamic indices (the sorting renderer, the particles)
	int streamSkinDraws = 0, streamSortedDraws = 0;
	double streamLockBytes = 0.0;   ///< ... and the locks of dynamic buffers given whole, for all their draws
	int streamLockDraws = 0;        ///< ... and the draws that read them there
};
extern WebDeviceStats theDeviceStats;

// What tells a world that is not drawn while the interface is (WebMain.cpp), since the start: the draws of
// the 3D world, all but the pretransformed ones of the screen, and the shaders that did not compile or link. The render
// thread counts them (dx8threaded.cpp), the game's thread reads them.
extern std::atomic<unsigned> theWorldDraws;
extern std::atomic<unsigned> theShaderFailures;

// What the frame that is drawn makes for the first time, as a new model brings it: for the log of a long
// frame (WebMain.cpp), which tells a frame that waited for its programs from one that loaded its files.
struct WebFrameWork
{
	int count = 0;
	double ms = 0.0;
	void add(double spent) { ++count; ms += spent; }
};
struct WebFrameCosts
{
	WebFrameWork programs;  ///< Programs of GL, or shaders and pipelines of WebGPU, built
	WebFrameWork textures;  ///< Levels of textures given to the GPU
};
extern WebFrameCosts theFrameCosts;

/// Adds the time of its scope to a work of the frame.
struct WebFrameTimer
{
	WebFrameWork& work;
	const double started;
	explicit WebFrameTimer(WebFrameWork& w) : work(w), started(emscripten_get_now()) {}
	~WebFrameTimer() { work.add(emscripten_get_now() - started); }
};
/// The browser has timer queries (EXT_disjoint_timer_query_webgl2): the GPU time of the frames is measured.
extern bool theGpuTimer;
