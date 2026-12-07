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
// MSVC runtime helpers with register calling conventions that d3dx8.lib expects. See d3dx8_msvc_compat.c.

	.text

// _alloca_probe: allocates and probes EAX bytes of stack, like MinGW's __chkstk.
	.globl	__alloca_probe
__alloca_probe:
	jmp	___chkstk

// _aullshr: shifts the unsigned 64 bit value in EDX:EAX right by CL bits.
	.globl	__aullshr
__aullshr:
	cmpb	$64, %cl
	jae	3f
	cmpb	$32, %cl
	jae	2f
	shrdl	%cl, %edx, %eax
	shrl	%cl, %edx
	ret
2:
	movl	%edx, %eax
	xorl	%edx, %edx
	andb	$31, %cl
	shrl	%cl, %eax
	ret
3:
	xorl	%eax, %eax
	xorl	%edx, %edx
	ret

// MSVC reaches the head of the structured exception handler chain as FS:[__except_list].
	.globl	__except_list
	.set	__except_list, 0
