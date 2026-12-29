// The Android app: the handles of WebGPU that the device of web/ keeps beside its GL objects (WebD3D8.h). The app draws
// with GLES3 only, so they stay null and android/device/AndroidNoWebGpu.cpp answers the device's WebGPU half.
#pragma once

typedef struct WGPUTextureImpl* WGPUTexture;
typedef struct WGPUTextureViewImpl* WGPUTextureView;
typedef struct WGPUBufferImpl* WGPUBuffer;
typedef enum WGPUTextureFormat
{
	WGPUTextureFormat_Undefined = 0,
} WGPUTextureFormat;
