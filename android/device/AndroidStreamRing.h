// The Android app: GL buffers into which the device of WebD3D8 gives the locks of its dynamic vertex and index buffers that
// draws read again and again (WebBuffer::glSegment). Each is mapped once for good (GL_EXT_buffer_storage) and filled in
// turn; a fence at the end of each frame frees the frame's bytes once the GPU is through with them.
//
// TheSuperHackers @performance tedovichka 15/11/2026 Given as buffers of their own, each lock was memory of its own for the
// Mali of Android, which it allocated and cleared with memset: a sixth of the render thread in a big battle.
#pragma once

#include <GLES3/gl3.h>

#include <cstddef>
#include <cstdint>
#include <deque>

class AndroidStreamRing
{
public:
	/// A buffer of size bytes (a multiple of 256) for the target; false without GL_EXT_buffer_storage.
	bool create(GLenum target, size_t size);
	bool ready() const { return m_data != nullptr; }
	GLuint buffer() const { return m_buffer; }
	/// Room for bytes at an offset of the buffer (a multiple of alignment, a power of two up to 256), to be written before
	/// the draw that reads them; null when they would not fit at all.
	uint8_t* allocate(size_t bytes, size_t alignment, size_t& offset);
	/// The bytes of an allocation are written: they are flushed to the GPU (the buffer is bound to its target for that).
	void written(size_t offset, size_t bytes);
	/// The bytes of this frame's draws: a fence after them frees them once the GPU is through.
	void endFrame();
	/// Bytes serve the draws of the epoch in which they were allocated, which a frame's end or a wait within a frame
	/// ends: the fence of a later frame would not cover their draws, and after a wait the ring goes over them again.
	uint64_t epoch() const { return m_epoch; }
	/// The bytes of the last frame, and the waits for the GPU within frames (the ring too small) so far.
	size_t lastFrameBytes() const { return m_lastFrameBytes; }
	int stalls() const { return m_stalls; }

private:
	struct Fence
	{
		GLsync sync;
		uint64_t end;
	};
	void wait(const Fence& fence);

	GLuint m_buffer = 0;
	GLenum m_target = 0;
	size_t m_size = 0;
	uint8_t* m_data = nullptr;
	uint64_t m_head = 0;			// where the next bytes go, counted from the start without wrapping
	uint64_t m_done = 0;			// the bytes before it the GPU is through with
	uint64_t m_frameStart = 0;
	uint64_t m_epoch = 0;
	size_t m_lastFrameBytes = 0;
	int m_stalls = 0;
	std::deque<Fence> m_fences;
};

/// The rings of the device, made with its GL context (WebDevice's constructor); not ready without the extension, or with
/// COMMANDERS_RINGS=0 in the engine's environment.
void AndroidStreamRings_create();
AndroidStreamRing& AndroidVertexRing();
AndroidStreamRing& AndroidIndexRing();
/// Both rings: the frame ended (WebDevice::Present).
void AndroidStreamRings_endFrame();
/// The bytes of the last frame in each ring and the waits so far, to the engine's output.
void AndroidStreamRings_report();
