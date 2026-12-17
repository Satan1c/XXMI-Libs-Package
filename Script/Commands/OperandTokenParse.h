#pragma once

#include <cstdint>
#include <string>

namespace xxmi {

enum class ScissorSide : uint32_t { Left, Top, Right, Bottom };

struct ScissorToken {
	unsigned index = 0;
	ScissorSide side = ScissorSide::Left;
};

// Matches the indexed form, e.g. `scissor0_top`, for an index below count:
// the unindexed `scissor_top` is a plain keyword.
bool ParseScissorToken(const std::wstring &token, unsigned count, ScissorToken *out);

// The keywords that stand for a constant picked by a suffix: `dxgi_format_*` and `d3d11_bind_*`.
bool ParseConstantKeyword(const std::wstring &token, float *out);

}
