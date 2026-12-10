#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace xxmi {

// The float token must be a view of a null-terminated string or its suffix.
bool ParseFloatToken(std::wstring_view input, float &out, std::size_t &length);
bool ParseHashToken(const std::wstring &input, std::uint64_t &out, std::size_t &length);
// Whole-string values used by INI settings and resource declarations.
bool TryParseFloatLiteral(const std::wstring &val, float &out);
bool TryParseIntLiteral(const std::wstring &val, int &out);

}
