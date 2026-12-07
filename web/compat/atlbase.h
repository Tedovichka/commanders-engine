// The browser port: Windows header atlbase.h, see win32_compat.h.
#pragma once
#include "win32_compat.h"

// The module of ATL that GameEngine.cpp starts and ends: the browser port has no COM objects.
class CComModule
{
public:
	HRESULT Init(void*, HINSTANCE, const void* = nullptr) { return S_OK; }
	void Term() {}
};
