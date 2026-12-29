// The Android app: the stream rings of the device of WebD3D8, see AndroidStreamRing.h.
#include "AndroidStreamRing.h"

#include <EGL/egl.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

// The binding cache of the device (WebD3D8Resources.cpp).
void WebBindBuffer(GLenum target, GLuint buffer);

namespace
{
const GLbitfield MAP_PERSISTENT_BIT_EXT = 0x0040;
typedef void (*BufferStorageEXT)(GLenum target, GLsizeiptr size, const void* data, GLbitfield flags);

AndroidStreamRing theVertexRing;
AndroidStreamRing theIndexRing;
} // namespace

bool AndroidStreamRing::create(GLenum target, size_t size)
{
	const char* extensions = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
	const BufferStorageEXT storage = reinterpret_cast<BufferStorageEXT>(eglGetProcAddress("glBufferStorageEXT"));
	if (extensions == nullptr || strstr(extensions, "GL_EXT_buffer_storage") == nullptr || storage == nullptr)
		return false;
	m_target = target;
	m_size = size;
	glGenBuffers(1, &m_buffer);
	WebBindBuffer(target, m_buffer);
	// Not coherent: memory the CPU caches, flushed after each write (written()). A coherent mapping is memory the CPU does
	// not cache, which the driver reads slowly where it reads it itself (the indices of a draw for its range of vertices).
	const GLbitfield flags = GL_MAP_WRITE_BIT | MAP_PERSISTENT_BIT_EXT;
	storage(target, static_cast<GLsizeiptr>(size), nullptr, flags);
	m_data = static_cast<uint8_t*>(glMapBufferRange(target, 0, static_cast<GLsizeiptr>(size), flags | GL_MAP_FLUSH_EXPLICIT_BIT));
	if (m_data == nullptr)
	{
		printf("Android: a stream ring of %zu bytes could not be mapped (GL error 0x%x)\n", size, glGetError());
		glDeleteBuffers(1, &m_buffer);
		m_buffer = 0;
		return false;
	}
	return true;
}

void AndroidStreamRing::written(size_t offset, size_t bytes)
{
	WebBindBuffer(m_target, m_buffer);
	glFlushMappedBufferRange(m_target, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(bytes));
}

void AndroidStreamRing::wait(const Fence& fence)
{
	// The GPU ends its work in well under a second; a context that is gone ends the waiting too.
	for (int i = 0; i < 50; ++i)
	{
		const GLenum result = glClientWaitSync(fence.sync, GL_SYNC_FLUSH_COMMANDS_BIT, 100000000ull);
		if (result != GL_TIMEOUT_EXPIRED)
			break;
	}
	glDeleteSync(fence.sync);
	m_done = fence.end;
}

uint8_t* AndroidStreamRing::allocate(size_t bytes, size_t alignment, size_t& offset)
{
	if (m_data == nullptr || bytes == 0 || bytes > m_size / 2)
		return nullptr;
	uint64_t at = (m_head + alignment - 1) & ~static_cast<uint64_t>(alignment - 1);
	// The bytes of one allocation lie together: past the end, they start again at the start.
	if (at % m_size + bytes > m_size)
		at = (at / m_size + 1) * m_size;
	while (at + bytes - m_done > m_size)
	{
		if (m_fences.empty())
		{
			// This frame alone fills the ring: the GPU draws what it has of it first.
			m_fences.push_back({ glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0), m_head });
			++m_stalls;
			++m_epoch;
		}
		const Fence fence = m_fences.front();
		m_fences.pop_front();
		wait(fence);
	}
	m_head = at + bytes;
	offset = static_cast<size_t>(at % m_size);
	return m_data + offset;
}

void AndroidStreamRing::endFrame()
{
	if (m_data == nullptr)
		return;
	// The fences the GPU passed already free their bytes without waiting.
	while (!m_fences.empty())
	{
		const GLenum result = glClientWaitSync(m_fences.front().sync, 0, 0);
		if (result != GL_ALREADY_SIGNALED && result != GL_CONDITION_SATISFIED)
			break;
		glDeleteSync(m_fences.front().sync);
		m_done = m_fences.front().end;
		m_fences.pop_front();
	}
	if (m_head != m_frameStart)
		m_fences.push_back({ glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0), m_head });
	m_lastFrameBytes = static_cast<size_t>(m_head - m_frameStart);
	m_frameStart = m_head;
	++m_epoch;
}

void AndroidStreamRings_create()
{
	static bool made = false;
	if (made)
		return;
	made = true;
	const char* wanted = getenv("COMMANDERS_RINGS");
	if (wanted != nullptr && wanted[0] == '0')
		return;
	// Some 5 MB of locks a frame in a big battle, and the GPU up to two frames behind.
	const bool vertices = theVertexRing.create(GL_ARRAY_BUFFER, 16u << 20);
	const bool indices = vertices && theIndexRing.create(GL_ELEMENT_ARRAY_BUFFER, 2u << 20);
	printf("Android: stream rings for the locks of dynamic buffers %s\n", indices ? "made" : "not made: no GL_EXT_buffer_storage");
}

AndroidStreamRing& AndroidVertexRing()
{
	return theVertexRing;
}

AndroidStreamRing& AndroidIndexRing()
{
	return theIndexRing;
}

void AndroidStreamRings_endFrame()
{
	theVertexRing.endFrame();
	theIndexRing.endFrame();
}

void AndroidStreamRings_report()
{
	if (!theVertexRing.ready())
		return;
	printf("Rings: a frame %zu KB of vertices, %zu KB of indices; waits %d, %d\n", theVertexRing.lastFrameBytes() >> 10,
		theIndexRing.lastFrameBytes() >> 10, theVertexRing.stalls(), theIndexRing.stalls());
}
