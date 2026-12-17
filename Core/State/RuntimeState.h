#pragma once

#include "../../Graphics/Common/EnumName.h"

enum class GetResolutionFrom {
	INVALID       = -1,
	SWAP_CHAIN,
	DEPTH_STENCIL,
};
static constexpr xxmi::EnumName_t<const wchar_t *, GetResolutionFrom> GetResolutionFromNames[] = {
	{.name = L"swap_chain", .val = GetResolutionFrom::SWAP_CHAIN},
	{.name = L"depth_stencil", .val = GetResolutionFrom::DEPTH_STENCIL},
	{.name = nullptr, .val = GetResolutionFrom::INVALID} // End of list marker
};

struct ResolutionInfo
{
	int width, height;
	GetResolutionFrom from;

	ResolutionInfo() :
		width(-1),
		height(-1),
		from(GetResolutionFrom::INVALID)
	{}
};

struct RuntimeState
{
	bool dump_all_profiles = false;
	bool SCISSOR_DISABLE = false;
	bool ENABLE_TUNE = false;
	float gTuneValue[4]{};
	float gTuneStep = 0.001f;
	ResolutionInfo mResolutionInfo{};
	bool constants_run = false;
	bool gForceDetectColorSpace = false;
};
