// The Android app: the GLES3 context of EGL, which the D3D8 device of web/ draws into as it draws into the WebGL2 context
// of the page's canvas. The canvas is the Surface of the shell's SurfaceView, which the engine's process gets over Binder
// (EngineService.java); while there is none (the app in the background) the context draws into a pbuffer of a pixel, keeps
// every texture, and the frames are not drawn (AndroidMain.cpp). With the render thread (dx8threaded.cpp) the context and
// its surfaces are that thread's: it makes them (web_gl_create, AndroidEgl_update) and presents.
#include "AndroidEgl.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <android/native_window.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "CommandersEngine", __VA_ARGS__)

namespace
{
EGLDisplay theDisplay = EGL_NO_DISPLAY;
EGLConfig theConfig = nullptr;
EGLContext theContext = EGL_NO_CONTEXT;
EGLSurface theSurface = EGL_NO_SURFACE;
std::atomic<bool> theSurfaceIsWindow{ false };
ANativeWindow* theWindow = nullptr;	///< the context's thread's; changed under theMutex
int theWidth = 0;
int theHeight = 0;

/// The window that the shell gave last, from its thread, until the context's thread takes it.
std::mutex theMutex;
ANativeWindow* thePendingWindow = nullptr;
bool theWindowChanged = false;

void dropSurface()
{
	if (theSurface != EGL_NO_SURFACE)
	{
		eglMakeCurrent(theDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		eglDestroySurface(theDisplay, theSurface);
		theSurface = EGL_NO_SURFACE;
	}
	theSurfaceIsWindow = false;
}

/// The surface to draw into: the window's when there is one, else a pbuffer of a pixel.
bool makeSurface()
{
	dropSurface();
	if (theWindow != nullptr)
	{
		// The buffers of the size of the back buffer: the compositor stretches them over the SurfaceView.
		if (theWidth > 0 && theHeight > 0)
			ANativeWindow_setBuffersGeometry(theWindow, theWidth, theHeight, 0);
		theSurface = eglCreateWindowSurface(theDisplay, theConfig, theWindow, nullptr);
		if (theSurface != EGL_NO_SURFACE)
			theSurfaceIsWindow = true;
		else
			LOG("EGL: no window surface (0x%x), a pbuffer instead", eglGetError());
	}
	if (theSurface == EGL_NO_SURFACE)
	{
		const EGLint attributes[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
		theSurface = eglCreatePbufferSurface(theDisplay, theConfig, attributes);
	}
	if (theSurface == EGL_NO_SURFACE || !eglMakeCurrent(theDisplay, theSurface, theSurface, theContext))
	{
		LOG("EGL: the context could not be made current (0x%x)", eglGetError());
		return false;
	}
	if (theSurfaceIsWindow)
		eglSwapInterval(theDisplay, 1);
	return true;
}
} // namespace

void AndroidEgl_setWindow(ANativeWindow* window)
{
	std::lock_guard<std::mutex> lock(theMutex);
	if (thePendingWindow != nullptr)
		ANativeWindow_release(thePendingWindow);
	thePendingWindow = window;
	theWindowChanged = true;
}

bool AndroidEgl_update()
{
	ANativeWindow* window = nullptr;
	{
		std::lock_guard<std::mutex> lock(theMutex);
		if (!theWindowChanged)
			return false;
		window = thePendingWindow;
		thePendingWindow = nullptr;
		theWindowChanged = false;
	}
	{
		std::lock_guard<std::mutex> lock(theMutex);
		if (theWindow != nullptr)
			ANativeWindow_release(theWindow);
		theWindow = window;
	}
	if (theContext != EGL_NO_CONTEXT)
	{
		makeSurface();
		LOG("EGL: %s", theSurfaceIsWindow.load() ? "drawing into the window" : "no window: a pbuffer");
	}
	return true;
}

bool AndroidEgl_pending()
{
	std::lock_guard<std::mutex> lock(theMutex);
	return theWindowChanged;
}

bool AndroidEgl_hasWindow()
{
	return theSurfaceIsWindow;
}

void AndroidEgl_windowSize(int* width, int* height)
{
	std::lock_guard<std::mutex> lock(theMutex);
	ANativeWindow* window = thePendingWindow != nullptr ? thePendingWindow : theWindow;
	*width = window != nullptr ? ANativeWindow_getWidth(window) : 0;
	*height = window != nullptr ? ANativeWindow_getHeight(window) : 0;
}

extern "C" {

int web_gl_create(int width, int height)
{
	if (theContext != EGL_NO_CONTEXT)
		return 1;
	theWidth = width;
	theHeight = height;
	theDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	if (theDisplay == EGL_NO_DISPLAY || !eglInitialize(theDisplay, nullptr, nullptr))
	{
		LOG("EGL: no display");
		return 0;
	}
	// As the WebGL2 context of the page: no alpha, depth or stencil in the default framebuffer, which the device only
	// blits its back buffer into (WebDevice::Present); its own render targets have their depth.
	const EGLint attributes[] = {
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT,
		EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0,
		EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0,
		EGL_NONE,
	};
	EGLint count = 0;
	if (!eglChooseConfig(theDisplay, attributes, &theConfig, 1, &count) || count < 1)
	{
		LOG("EGL: no config of GLES3");
		return 0;
	}
	const EGLint context[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
	theContext = eglCreateContext(theDisplay, theConfig, EGL_NO_CONTEXT, context);
	if (theContext == EGL_NO_CONTEXT)
	{
		LOG("EGL: no GLES3 context (0x%x)", eglGetError());
		return 0;
	}
	AndroidEgl_update();
	if (!makeSurface())
		return 0;
	LOG("EGL: %s, %s, GLES %s", glGetString(GL_VENDOR), glGetString(GL_RENDERER), glGetString(GL_VERSION));
	return 1;
}

void web_gl_resize(int width, int height)
{
	if (width == theWidth && height == theHeight)
		return;
	theWidth = width;
	theHeight = height;
	if (theContext != EGL_NO_CONTEXT && theWindow != nullptr)
		makeSurface();
}

void web_gl_present()
{
	if (!theSurfaceIsWindow)
		return;
	if (!eglSwapBuffers(theDisplay, theSurface))
	{
		// The shell's Surface went (the app went to the background) before the engine heard of it: draw into the pbuffer
		// until the next one comes.
		const EGLint error = eglGetError();
		LOG("EGL: the frame did not go to the window (0x%x): the window is dropped", error);
		{
			std::lock_guard<std::mutex> lock(theMutex);
			if (theWindow != nullptr)
			{
				ANativeWindow_release(theWindow);
				theWindow = nullptr;
			}
		}
		makeSurface();
	}
}

/// The GLES extension of each WebGL extension that the device asks for.
int emscripten_webgl_enable_extension(int, const char* extension)
{
	const char* wanted[3] = {};
	if (strcmp(extension, "WEBGL_compressed_texture_s3tc") == 0)
		wanted[0] = "GL_EXT_texture_compression_s3tc";
	else if (strcmp(extension, "EXT_texture_filter_anisotropic") == 0)
		wanted[0] = "GL_EXT_texture_filter_anisotropic";
	else if (strcmp(extension, "EXT_disjoint_timer_query_webgl2") == 0)
		return 0; // the timer queries of GLES are functions of an extension, which the device does not load
	else
		return 0;
	GLint count = 0;
	glGetIntegerv(GL_NUM_EXTENSIONS, &count);
	for (GLint i = 0; i < count; ++i)
	{
		const char* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
		for (const char* want : wanted)
			if (want != nullptr && name != nullptr && strcmp(name, want) == 0)
				return 1;
	}
	return 0;
}

} // extern "C"
