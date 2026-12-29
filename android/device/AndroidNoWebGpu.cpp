// The Android app draws with GLES3 only: the WebGPU half of the device of web/ (WebGpuDevice.cpp in the browser) is never
// started (web_gpu_available is 0), and these stand in for it at link time.
#include "PreRTS.h"

#include "WebD3D8.h"

bool WebGpuStart(int, int, bool*) { return false; }
const char* WebGpuCanvasFormat() { return "none"; }
void WebGpuRelease(WGPUTexture, WGPUTextureView, uint64_t) {}
void WebGpuRelease(WGPUBuffer, uint64_t) {}

WGPUTexture WebSurface::gpuTexture() { return nullptr; }
WGPUTextureView WebSurface::gpuView() { return nullptr; }
void WebTexture::gpuCreate() {}
WGPUTextureView WebTexture::gpuView() { return nullptr; }
void WebTexture::gpuUploadLevel(UINT) {}
bool WebBuffer::gpuInPlace() const { return false; }
void WebBuffer::gpuUse(size_t, size_t) {}
WGPUBuffer WebBuffer::gpuUpload() { return nullptr; }
uint64_t WebDevice::gpuBatch() const { return 0; }
void WebDevice::gpuCreate() {}
void WebDevice::gpuDestroy() {}
void WebDevice::gpuSubmit() {}
void WebDevice::gpuBeginPass() {}
void WebDevice::gpuForgetBuffer(WGPUBuffer) {}
void WebDevice::gpuEndPass() {}
void WebDevice::gpuTargetsChanged() {}
HRESULT WebDevice::gpuClear(DWORD, CONST D3DRECT*, DWORD, D3DCOLOR, float, DWORD) { return D3DERR_INVALIDCALL; }
void WebDevice::gpuClearRect(const D3DRECT&, DWORD, D3DCOLOR, float, DWORD) {}
void WebDevice::gpuPresentThroughRamp(WGPUTexture) {}
HRESULT WebDevice::gpuPresent() { return D3DERR_INVALIDCALL; }
bool WebDevice::gpuCopyRect(WebSurface*, const RECT&, WebSurface*, const POINT&) { return false; }
bool WebDevice::gpuDraw(const WebVertexLayout&, UINT, const GpuGeometry&) { return false; }
HRESULT WebDevice::gpuDrawPrimitive(D3DPRIMITIVETYPE, UINT, UINT) { return D3DERR_INVALIDCALL; }
HRESULT WebDevice::gpuDrawIndexedPrimitive(D3DPRIMITIVETYPE, UINT, UINT) { return D3DERR_INVALIDCALL; }
HRESULT WebDevice::gpuDrawPrimitiveUP(D3DPRIMITIVETYPE, UINT, const void*, UINT) { return D3DERR_INVALIDCALL; }
HRESULT WebDevice::gpuDrawIndexedPrimitiveUP(D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*, D3DFORMAT, const void*, UINT)
{
	return D3DERR_INVALIDCALL;
}
// The modern renderer's draws on WebGPU (dx8modern.h); on GLES3 the device draws them itself.
void WebDevice::gpuDrawIndexedInstanced(D3DPRIMITIVETYPE, UINT, UINT, const void*, UINT, unsigned) {}
void WebDevice::gpuSetLightSets(unsigned, unsigned, const DX8Modern::LightSet*) {}
void WebDevice::gpuSetBones(unsigned, unsigned, const float*) {}
