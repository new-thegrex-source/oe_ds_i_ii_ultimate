/* Minimal qcommon compat for renderer_dx12_rtx DLL (link-time stubs/impls) */
#include "../qcommon/q_shared.h"
#include <string.h>

char *COM_SkipPath(char *pathname)
{
	char *last = pathname;
	while (*pathname) {
		if (*pathname == '/' || *pathname == '\\') last = pathname + 1;
		pathname++;
	}
	return last;
}

void COM_StripExtension(const char *in, char *out, int destsize)
{
	const char *dot = NULL;
	int i, n;
	if (!in || !out || destsize <= 0) return;
	for (i = 0; in[i]; i++) if (in[i] == '.') dot = in + i;
	n = dot ? (int)(dot - in) : i;
	if (n >= destsize) n = destsize - 1;
	memcpy(out, in, n);
	out[n] = '\0';
}

#include <stdio.h>
#include <stdarg.h>
#include <ctype.h>

void Com_sprintf(char *dest, int size, const char *fmt, ...)
{
	va_list ap;
	if (!dest || size <= 0) return;
	va_start(ap, fmt);
	vsnprintf(dest, (size_t)size, fmt ? fmt : "", ap);
	va_end(ap);
	dest[size - 1] = '\0';
}

int Q_stricmp(const char *s1, const char *s2)
{
	if (!s1) s1 = ""; if (!s2) s2 = "";
	while (*s1 && *s2) {
		int c1 = tolower((unsigned char)*s1++);
		int c2 = tolower((unsigned char)*s2++);
		if (c1 != c2) return c1 - c2;
	}
	return tolower((unsigned char)*s1) - tolower((unsigned char)*s2);
}
