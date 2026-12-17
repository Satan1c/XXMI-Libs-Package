#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace xxmi::core {

// Why a wav that DirectXTK refused will not load, in words a mod author can act on.
// `head` is the front of the file, which is as much as its headers need.
std::wstring DescribeWavProblem(const std::vector<uint8_t> &head);

}
