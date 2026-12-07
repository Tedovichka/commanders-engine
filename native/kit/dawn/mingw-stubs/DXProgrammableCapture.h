// A stand-in for the Windows SDK header DXProgrammableCapture.h, which mingw-w64 (v15 headers of llvm-mingw 20261020)
// does not have. Dawn includes it in src/dawn/native/d3d/d3d_platform.h for one interface, IDXGraphicsAnalysis (the
// programmatic capture of the Visual Studio graphics debugger / PIX), asked for with DXGIGetDebugInterface1 in
// BackendD3D12.cpp. Only that interface is declared here, with the IID of the SDK header.
#ifndef DXPROGRAMMABLECAPTURE_STUB_H_
#define DXPROGRAMMABLECAPTURE_STUB_H_

#include <unknwn.h>

#ifdef __cplusplus
struct DECLSPEC_UUID("9f251514-9d4d-4902-9d60-18988ab7d4b5") DECLSPEC_NOVTABLE IDXGraphicsAnalysis : public IUnknown {
    virtual void STDMETHODCALLTYPE BeginCapture() = 0;
    virtual void STDMETHODCALLTYPE EndCapture() = 0;
};
#ifdef __CRT_UUID_DECL
__CRT_UUID_DECL(IDXGraphicsAnalysis, 0x9f251514, 0x9d4d, 0x4902, 0x9d, 0x60, 0x18, 0x98, 0x8a, 0xb7, 0xd4, 0xb5)
#endif
#endif  // __cplusplus

#endif  // DXPROGRAMMABLECAPTURE_STUB_H_
