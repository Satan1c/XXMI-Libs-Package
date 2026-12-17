#pragma once

#include <cstdio>
#include <share.h>
#include <string>

inline bool ReadIniFileBytes(const wchar_t *ini, std::string *bytes)
{
	// Text mode so CRLF line endings are translated as before.
	FILE *f = _wfsopen(ini, L"rt", _SH_DENYNO);
	if (!f)
		return false;

	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		bytes->append(buf, n);
	fclose(f);

	return true;
}
