// The Android app: the GLES3 context of EGL on the shell's Surface (AndroidEgl.cpp).
#pragma once

struct ANativeWindow;

/// The window of the shell's Surface, or null when it went: from any thread; the engine's thread takes it at its next
/// frame. Takes over the reference of the window.
void AndroidEgl_setWindow(ANativeWindow* window);
/// On the context's thread (the render thread when it runs): makes the surface of a window that came or went. True when
/// it changed.
bool AndroidEgl_update();
/// From any thread: a window came or went since the last AndroidEgl_update.
bool AndroidEgl_pending();
/// The frames go to a window (else to the pbuffer of a pixel).
bool AndroidEgl_hasWindow();
/// The size of the shell's Surface in pixels; 0 without one.
void AndroidEgl_windowSize(int* width, int* height);

extern "C" {
/// The frame to the screen, at the end of WebDevice::Present.
void web_gl_present();
}
