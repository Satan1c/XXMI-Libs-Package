#pragma once

#include <string_view>

namespace xxmi {

inline std::size_t Utf8BomLength(std::string_view bytes)
{
	if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF)
		return 3;
	return 0;
}

}
