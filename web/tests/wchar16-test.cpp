// The wide characters of the browser port (compat/wchar16.cpp, -fshort-wchar) against what the game expects of the C
// library. musl's iswspace looked its table up with the two-byte wcschr of compat, so a tab, a new line and a carriage
// return were no space, and a string file with CRLF lost all of its text (GameText.cpp). Build and run, as the engine
// is built:
//   em++ -std=c++17 -fshort-wchar -sNODERAWFS=1 web/tests/wchar16-test.cpp web/compat/wchar16.cpp -o wchar16-test.js
//   node wchar16-test.js
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>

static int failures = 0;

static void check(bool ok, const char* what)
{
	if (!ok)
		++failures;
	std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
}

// As GameTextManager::removeLeadingAndTrailing: the spaces at both ends of a line go.
static void trim(char* buffer)
{
	char* first = buffer;
	char* ptr = buffer;
	char ch;
	while ((ch = *first) != 0 && iswspace(ch))
		++first;
	while ((*ptr++ = *first++) != 0)
		;
	ptr -= 2;
	while (ptr > buffer && (ch = *ptr) != 0 && iswspace(ch))
		--ptr;
	*++ptr = 0;
}

int main()
{
	check(iswspace(L' ') && iswspace(L'\t') && iswspace(L'\n') && iswspace(L'\r') && iswspace(L'\v') && iswspace(L'\f'),
		"iswspace: space, tab, new line, carriage return, vertical tab, form feed");
	check(iswspace(0x3000) && iswspace(0x2028) && iswspace(0x85), "iswspace: the wide spaces");
	check(!iswspace(L'E') && !iswspace(0) && !iswspace(0xA0) && !iswspace(L'"'), "iswspace: no space for letters, 0, no-break space, quote");
	char end[] = "END\r";
	trim(end);
	check(std::strcmp(end, "END") == 0, "a CRLF line \"END\\r\" trims to \"END\"");
	char blank[] = " \t\r";
	trim(blank);
	check(blank[0] == 0, "a blank CRLF line trims to nothing");
	check(std::wcschr(L"abc", L'b') != nullptr && std::wcschr(L"abc", L'x') == nullptr, "wcschr of two-byte strings");
	std::printf(failures ? "%d FAILED\n" : "all ok\n", failures);
	return failures ? 1 : 0;
}
