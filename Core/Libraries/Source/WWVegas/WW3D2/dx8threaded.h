/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// TheSuperHackers @performance tedovichka 10/11/2026 The render thread of Direct3D 8: a device that stands in for the
// one of Direct3D and passes its calls to a thread of their own. See dx8threaded.cpp.

#pragma once

struct IDirect3DDevice8;

namespace DX8Threaded
{
	// True when the render thread is asked for: COMMANDERS_RENDER_THREAD=1 in the environment of the game. In the browser,
	// true once StartThread() started it. Always false in the server and in the browser's engine without threads.
	bool Requested();

	// The device that queues the calls for the given one, which it owns from now on: its last Release stops the thread
	// and releases the given device. The device must be made with D3DCREATE_MULTITHREADED, since the game still calls
	// some objects of it directly (the textures and the surfaces). Returns the given device if the thread cannot start.
	// In the browser the thread runs already (StartThread), and the device was made on it.
	IDirect3DDevice8* Wrap(IDirect3DDevice8* device);

#if defined(__EMSCRIPTEN__) || RTS_ANDROID || defined(RTS_NATIVE_WEBGPU) || RTS_MACOS
	// The Windows engine with the engine's own device (web/device/native/NativeDevice.cpp) has these too, for that
	// device: there the thread starts with Wrap, and without it the work runs where it is asked for.
	// TheSuperHackers @performance tedovichka 10/11/2026 The browser: the objects of WebGPU and the contexts of WebGL belong
	// to the worker that made them, so the device of WebD3D8, its GPU and the canvas live on the render thread from the
	// start, and the game's thread only queues calls to it. Direct3DCreate8 starts the thread when the page asks for it
	// (and the engine has threads and the canvas): the canvas goes to the thread's worker, which asks for a device of
	// WebGPU of its own when the page draws on WebGPU. False when it did not start; the canvas stays then. gpu: whether
	// the thread has a device of WebGPU (when not, WebGL2 draws there: the canvas is the thread's).
	bool StartThread(bool* gpu);

	// Runs the work on the render thread, after every call queued before, and returns when it ran. Inline without the
	// thread, or on it.
	void RunOnThread(void (*work)(void*), void* context);

	// From the game's thread: queues the work for the render thread, in order with the calls of the device, and returns.
	// False without the thread or on it, where the caller does the work itself.
	bool DeferToThread(void (*work)(void*), void* context);

	// The device that the game calls (the one that queues), or null without the thread.
	IDirect3DDevice8* Device();
	// TheSuperHackers @performance tedovichka 15/11/2026 The Android app draws with the device of web/ on its context of
	// EGL, which the render thread makes and owns as the browser's worker does its canvas (COMMANDERS_RENDER_THREAD=0 in
	// the engine's environment keeps them on the game's thread).
#endif
}
