// The wide strings of the C library for the wchar_t of two bytes that the browser port is built with
// (-fshort-wchar), as on Windows. Copied from linux-server/compat of feature/linux-server. The
// functions of musl take a wchar_t of four bytes, so the port has its own, which the linker takes
// before those of the C library. vswprintf reads its format as MSVC
// does: %s and %c are wide, %hs, %S, %hc and %C narrow, %ls and %lc wide. Narrow text converts byte
// for byte, as the C locale of Windows does.
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <locale.h>

static_assert(sizeof(wchar_t) == 2, "The browser port is built with -fshort-wchar");

// glibc declares them noexcept, musl does not.
#if defined(__GLIBC__)
#define WCHAR16_NOEXCEPT noexcept
#else
#define WCHAR16_NOEXCEPT
#endif

namespace
{

// Writes into a buffer of a given size and counts what it would have written.
struct WideWriter
{
	wchar_t* out;
	size_t size;
	size_t count;

	void put(wchar_t c)
	{
		if (count + 1 < size)
			out[count] = c;
		++count;
	}
	void pad(int width, size_t length, wchar_t c)
	{
		for (size_t i = length; (int)i < width; ++i)
			put(c);
	}
};

size_t narrowLength(const char* text, int precision)
{
	size_t length = 0;
	while (text[length] != '\0' && (precision < 0 || (int)length < precision))
		++length;
	return length;
}

size_t wideLength(const wchar_t* text, int precision)
{
	size_t length = 0;
	while (text[length] != L'\0' && (precision < 0 || (int)length < precision))
		++length;
	return length;
}

} // namespace

extern "C" {

size_t wcslen(const wchar_t* s) WCHAR16_NOEXCEPT
{
	const wchar_t* p = s;
	while (*p != L'\0')
		++p;
	return p - s;
}

wchar_t* wcscpy(wchar_t* dest, const wchar_t* src) WCHAR16_NOEXCEPT
{
	wchar_t* d = dest;
	while ((*d++ = *src++) != L'\0') {}
	return dest;
}

wchar_t* wcsncpy(wchar_t* dest, const wchar_t* src, size_t n) WCHAR16_NOEXCEPT
{
	size_t i = 0;
	for (; i < n && src[i] != L'\0'; ++i)
		dest[i] = src[i];
	for (; i < n; ++i)
		dest[i] = L'\0';
	return dest;
}

wchar_t* wcscat(wchar_t* dest, const wchar_t* src) WCHAR16_NOEXCEPT
{
	wcscpy(dest + wcslen(dest), src);
	return dest;
}

int wcscmp(const wchar_t* a, const wchar_t* b) WCHAR16_NOEXCEPT
{
	while (*a != L'\0' && *a == *b)
	{
		++a;
		++b;
	}
	return (int)(unsigned short)*a - (int)(unsigned short)*b;
}

int wcscasecmp(const wchar_t* a, const wchar_t* b) WCHAR16_NOEXCEPT
{
	for (;; ++a, ++b)
	{
		const wint_t ca = towlower((unsigned short)*a);
		const wint_t cb = towlower((unsigned short)*b);
		if (ca != cb || ca == 0)
			return (int)ca - (int)cb;
	}
}

wchar_t* wcschr(const wchar_t* s, wchar_t c) WCHAR16_NOEXCEPT
{
	for (;; ++s)
	{
		if (*s == c)
			return const_cast<wchar_t*>(s);
		if (*s == L'\0')
			return nullptr;
	}
}

// TheSuperHackers @build tedovichka 17/11/2026 Not on macOS: its iswspace is an inline function of the system's header
// that looks the character up in a table of the locale by its number, whatever the size of wchar_t.
#if !defined(__APPLE__)
// The spaces of musl's iswspace, which looks a character up with wcschr in its table of wchar_t of four bytes. The
// wcschr above takes that table for one of two-byte characters, which ends after the space: a tab, a new line and a
// carriage return were no space in the browser port. A string file with CRLF kept the CR of "END", whose label then
// never ended, and the whole text of a mod went (GameText.cpp). glibc, of the Linux server, has tables.
int iswspace(wint_t c) WCHAR16_NOEXCEPT
{
	return c == L' ' || (c >= L'\t' && c <= L'\r') || c == 0x85 || c == 0x1680 || (c >= 0x2000 && c <= 0x2006)
		|| (c >= 0x2008 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x205F || c == 0x3000;
}

// The other names of musl's iswspace.o, which the C++ library uses (locale): with them all here, the linker takes
// none of its own.
extern "C" int __iswspace_l(wint_t c, locale_t) { return iswspace(c); }
int iswspace_l(wint_t c, locale_t) WCHAR16_NOEXCEPT { return iswspace(c); }
#endif

wchar_t* wcsrchr(const wchar_t* s, wchar_t c) WCHAR16_NOEXCEPT
{
	const wchar_t* found = nullptr;
	for (;; ++s)
	{
		if (*s == c)
			found = s;
		if (*s == L'\0')
			return const_cast<wchar_t*>(found);
	}
}

size_t wcsspn(const wchar_t* s, const wchar_t* accept) WCHAR16_NOEXCEPT
{
	size_t n = 0;
	while (s[n] != L'\0' && wcschr(accept, s[n]) != nullptr)
		++n;
	return n;
}

size_t wcscspn(const wchar_t* s, const wchar_t* reject) WCHAR16_NOEXCEPT
{
	size_t n = 0;
	while (s[n] != L'\0' && wcschr(reject, s[n]) == nullptr)
		++n;
	return n;
}

wchar_t* wcsstr(const wchar_t* haystack, const wchar_t* needle) WCHAR16_NOEXCEPT
{
	const size_t length = wcslen(needle);
	if (length == 0)
		return const_cast<wchar_t*>(haystack);
	for (; *haystack != L'\0'; ++haystack)
		if (*haystack == *needle && memcmp(haystack, needle, length * sizeof(wchar_t)) == 0)
			return const_cast<wchar_t*>(haystack);
	return nullptr;
}

size_t mbstowcs(wchar_t* dest, const char* src, size_t n) WCHAR16_NOEXCEPT
{
	const size_t length = strlen(src);
	if (dest == nullptr)
		return length;
	size_t i = 0;
	for (; i < n && i < length; ++i)
		dest[i] = (unsigned char)src[i];
	if (i < n)
		dest[i] = L'\0';
	return i;
}

size_t wcstombs(char* dest, const wchar_t* src, size_t n) WCHAR16_NOEXCEPT
{
	const size_t length = wcslen(src);
	if (dest == nullptr)
		return length;
	size_t i = 0;
	for (; i < n && i < length; ++i)
		dest[i] = (unsigned short)src[i] < 0x100 ? (char)src[i] : '?';
	if (i < n)
		dest[i] = '\0';
	return i;
}

size_t wcsftime(wchar_t* dest, size_t size, const wchar_t* format, const struct tm* time) WCHAR16_NOEXCEPT
{
	char narrowFormat[256];
	size_t i = 0;
	for (; format[i] != L'\0' && i + 1 < sizeof(narrowFormat); ++i)
		narrowFormat[i] = (unsigned short)format[i] < 0x80 ? (char)format[i] : '?';
	narrowFormat[i] = '\0';
	char narrow[512];
	const size_t length = strftime(narrow, sizeof(narrow), narrowFormat, time);
	if (length == 0 || length >= size)
		return 0;
	for (i = 0; i <= length; ++i)
		dest[i] = (unsigned char)narrow[i];
	return length;
}

int vswprintf(wchar_t* dest, size_t size, const wchar_t* format, va_list args) WCHAR16_NOEXCEPT
{
	WideWriter w = { dest, size, 0 };
	while (*format != L'\0')
	{
		if (*format != L'%')
		{
			w.put(*format++);
			continue;
		}
		++format;
		if (*format == L'%')
		{
			w.put(*format++);
			continue;
		}

		// %[flags][width][.precision][length]conversion
		char flags[8];
		int flagCount = 0;
		bool left = false;
		while (wcschr(L"-+ #0", *format) != nullptr && *format != L'\0' && flagCount < 7)
		{
			left = left || *format == L'-';
			flags[flagCount++] = (char)*format++;
		}
		flags[flagCount] = '\0';
		int width = -1;
		if (*format == L'*')
		{
			width = va_arg(args, int);
			if (width < 0)
			{
				left = true;
				width = -width;
			}
			++format;
		}
		else if (iswdigit(*format))
		{
			width = 0;
			while (iswdigit(*format))
				width = width * 10 + (*format++ - L'0');
		}
		int precision = -1;
		if (*format == L'.')
		{
			++format;
			precision = 0;
			if (*format == L'*')
			{
				precision = va_arg(args, int);
				++format;
			}
			else
			{
				while (iswdigit(*format))
					precision = precision * 10 + (*format++ - L'0');
			}
		}
		enum { NONE, SHORT, CHAR, LONG, LONGLONG, LONGDOUBLE, SIZE } length = NONE;
		if (*format == L'h')
		{
			++format;
			length = SHORT;
			if (*format == L'h')
			{
				++format;
				length = CHAR;
			}
		}
		else if (*format == L'l' || *format == L'w')
		{
			++format;
			length = LONG;
			if (*format == L'l')
			{
				++format;
				length = LONGLONG;
			}
		}
		else if (*format == L'L')
		{
			++format;
			length = LONGDOUBLE;
		}
		else if (*format == L'I' && format[1] == L'6' && format[2] == L'4')
		{
			format += 3;
			length = LONGLONG;
		}
		else if (*format == L'I' && format[1] == L'3' && format[2] == L'2')
		{
			format += 3;
		}
		else if (*format == L'z' || *format == L'I' || *format == L't' || *format == L'j')
		{
			length = *format == L'j' ? LONGLONG : SIZE;
			++format;
		}

		const wchar_t conversion = *format;
		if (conversion == L'\0')
			break;
		++format;

		// The narrow spec of a number, which snprintf of the C library writes.
		char spec[48];
		auto numberSpec = [&](const char* lengthText) {
			int n = snprintf(spec, sizeof(spec), "%%%s", flags);
			if (width >= 0)
				n += snprintf(spec + n, sizeof(spec) - n, "%d", width);
			if (precision >= 0)
				n += snprintf(spec + n, sizeof(spec) - n, ".%d", precision);
			snprintf(spec + n, sizeof(spec) - n, "%s%c", lengthText, (char)conversion);
		};
		char number[512];
		number[0] = '\0';

		switch (conversion)
		{
		case L'd':
		case L'i':
		case L'u':
		case L'o':
		case L'x':
		case L'X':
		{
			const bool isSigned = conversion == L'd' || conversion == L'i';
			if (length == LONGLONG)
			{
				numberSpec("ll");
				if (isSigned)
					snprintf(number, sizeof(number), spec, va_arg(args, long long));
				else
					snprintf(number, sizeof(number), spec, va_arg(args, unsigned long long));
			}
			else
			{
				numberSpec(length == SHORT ? "h" : length == CHAR ? "hh" : "");
				if (isSigned)
					snprintf(number, sizeof(number), spec, length == SIZE ? (int)va_arg(args, ptrdiff_t) : va_arg(args, int));
				else
					snprintf(number, sizeof(number), spec, length == SIZE ? (unsigned)va_arg(args, size_t) : va_arg(args, unsigned));
			}
			break;
		}
		case L'f':
		case L'F':
		case L'e':
		case L'E':
		case L'g':
		case L'G':
		case L'a':
		case L'A':
			if (length == LONGDOUBLE)
			{
				numberSpec("L");
				snprintf(number, sizeof(number), spec, va_arg(args, long double));
			}
			else
			{
				numberSpec("");
				snprintf(number, sizeof(number), spec, va_arg(args, double));
			}
			break;
		case L'p':
			numberSpec("");
			snprintf(number, sizeof(number), spec, va_arg(args, void*));
			break;
		case L'n':
			*va_arg(args, int*) = (int)w.count;
			continue;
		case L'c':
		case L'C':
		{
			const bool narrow = conversion == L'C' ? length != LONG : length == SHORT;
			const wchar_t c = narrow ? (wchar_t)(unsigned char)va_arg(args, int) : (wchar_t)va_arg(args, int);
			if (!left)
				w.pad(width, 1, L' ');
			w.put(c);
			if (left)
				w.pad(width, 1, L' ');
			continue;
		}
		case L's':
		case L'S':
		{
			const bool narrow = conversion == L'S' ? length != LONG : length == SHORT;
			const void* text = va_arg(args, const void*);
			if (text == nullptr)
				text = narrow ? (const void*)"(null)" : (const void*)L"(null)";
			const size_t textLength = narrow ? narrowLength((const char*)text, precision) : wideLength((const wchar_t*)text, precision);
			if (!left)
				w.pad(width, textLength, L' ');
			for (size_t i = 0; i < textLength; ++i)
				w.put(narrow ? (wchar_t)(unsigned char)((const char*)text)[i] : ((const wchar_t*)text)[i]);
			if (left)
				w.pad(width, textLength, L' ');
			continue;
		}
		default:
			// Not a conversion: written as it stands.
			w.put(L'%');
			w.put(conversion);
			continue;
		}
		for (const char* c = number; *c != '\0'; ++c)
			w.put((unsigned char)*c);
	}

	if (size > 0)
		dest[w.count < size ? w.count : size - 1] = L'\0';
	return w.count < size ? (int)w.count : -1;
}

int swprintf(wchar_t* dest, size_t size, const wchar_t* format, ...) WCHAR16_NOEXCEPT
{
	va_list args;
	va_start(args, format);
	const int result = vswprintf(dest, size, format, args);
	va_end(args);
	return result;
}

} // extern "C"
