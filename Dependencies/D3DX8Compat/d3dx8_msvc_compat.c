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

// TheSuperHackers @build tedovichka 31/10/2026
// Runtime helpers that the MSVC compiled d3dx8.lib of min-dx8-sdk expects from the MSVC runtime.
// With them, MinGW builds link D3DX8 statically like MSVC builds, instead of importing d3dx8d.dll,
// which neither Windows nor Wine provides. The assembly helpers live in d3dx8_msvc_compat.S.

#include <stdlib.h>

// MSVC emits a reference to this symbol in every object that uses floating point.
int _fltused = 0x9875;

// operator new(unsigned int) and operator delete(void*) as MSVC decorates them.
void* __cdecl msvc_operator_new(unsigned int size) __asm__("??2@YAPAXI@Z");
void __cdecl msvc_operator_delete(void* block) __asm__("??3@YAXPAX@Z");

void* __cdecl msvc_operator_new(unsigned int size)
{
	return malloc(size != 0 ? size : 1);
}

void __cdecl msvc_operator_delete(void* block)
{
	free(block);
}

typedef void (__attribute__((thiscall)) *MsvcStructor)(void* object);

// The "eh vector constructor iterator" and "eh vector destructor iterator" that construct and
// destroy arrays of objects. D3DX8 throws no exceptions, so a failed constructor needs no unwinding.
void __attribute__((stdcall)) msvc_eh_vector_ctor(void* array, unsigned int size, int count, MsvcStructor ctor, MsvcStructor dtor)
	__asm__("??_L@YGXPAXIHP6EX0@Z1@Z");
void __attribute__((stdcall)) msvc_eh_vector_dtor(void* array, unsigned int size, int count, MsvcStructor dtor)
	__asm__("??_M@YGXPAXIHP6EX0@Z@Z");

void __attribute__((stdcall)) msvc_eh_vector_ctor(void* array, unsigned int size, int count, MsvcStructor ctor, MsvcStructor dtor)
{
	char* object = (char*)array;
	int i;
	(void)dtor;
	for (i = 0; i < count; ++i)
		ctor(object + (size_t)i * size);
}

void __attribute__((stdcall)) msvc_eh_vector_dtor(void* array, unsigned int size, int count, MsvcStructor dtor)
{
	char* object = (char*)array;
	int i;
	for (i = count - 1; i >= 0; --i)
		dtor(object + (size_t)i * size);
}
