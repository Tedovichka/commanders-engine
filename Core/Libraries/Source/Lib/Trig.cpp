/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// Trig.cpp
// fast trig functions
// Author: Michael S. Booth, March 1994
// Converted to Generals by Matthew D. Campbell, February 2002

#include <math.h>

#include "Lib/BaseDefines.h"
#include "Lib/trig.h"

#if USE_DETERMINISTIC_MATH
#include "gmath.h"

// TheSuperHackers @performance tedovichka 01/11/2026 As in wwmath.h: the SSE square root has the
// bits of gm_sqrtf and gm_sqrt, which compute it bit by bit.
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
static inline float WWMath_Exact_Sqrtf(float x) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x))); }
static inline double WWMath_Exact_Sqrt(double x) { return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(x))); }
#elif defined(__wasm__) || defined(__aarch64__)
// TheSuperHackers @performance tedovichka 04/11/2026 WebAssembly's sqrt is IEEE 754's as well: the same bits, without
// the loop, which cost the browser a twentieth of its frame in a battle (terrain lighting, shadows). And arm64's
// (wwmath.h).
static inline float WWMath_Exact_Sqrtf(float x) { return __builtin_sqrtf(x); }
static inline double WWMath_Exact_Sqrt(double x) { return __builtin_sqrt(x); }
#else
static inline float WWMath_Exact_Sqrtf(float x) { return gm_sqrtf(x); }
static inline double WWMath_Exact_Sqrt(double x) { return gm_sqrt(x); }
#endif
#endif

Real Sin(Real x)
{
#if USE_DETERMINISTIC_MATH
	return gm_sinf(x);
#else
	return sinf(x);
#endif
}

Real Cos(Real x)
{
#if USE_DETERMINISTIC_MATH
	return gm_cosf(x);
#else
	return cosf(x);
#endif
}

Real Tan(Real x)
{
#if USE_DETERMINISTIC_MATH
	return gm_tanf(x);
#else
	return tanf(x);
#endif
}

Real ACos(Real x)
{
#if USE_DETERMINISTIC_MATH
	return gm_acosf(x);
#else
	return acosf(x);
#endif
}

Real ASin(Real x)
{
#if USE_DETERMINISTIC_MATH
	return gm_asinf(x);
#else
	return asinf(x);
#endif
}

Real Sqrt(Real x)
{
#if USE_DETERMINISTIC_MATH
	return WWMath_Exact_Sqrtf(x);
#else
	return (Real)sqrt((double)x);
#endif
}

double Sqrt(double x)
{
#if USE_DETERMINISTIC_MATH
	return WWMath_Exact_Sqrt(x);
#else
	return sqrt(x);
#endif
}
