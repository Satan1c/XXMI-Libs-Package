#pragma once

#include <cfloat>
#include <cstdint>
#include <string>
#include <unordered_map>

#include "../../Graphics/Common/EnumName.h"
#include "../Runtime/ScriptProgram.h"

enum class DepthBufferFilter {
	INVALID = -1,
	NONE,
	DEPTH_ACTIVE,
	DEPTH_INACTIVE,
};
static constexpr xxmi::EnumName_t<const wchar_t *, DepthBufferFilter> DepthBufferFilterNames[] = {
	{L"none", DepthBufferFilter::NONE},
	{L"depth_active", DepthBufferFilter::DEPTH_ACTIVE},
	{L"depth_inactive", DepthBufferFilter::DEPTH_INACTIVE},
	{nullptr, DepthBufferFilter::INVALID} // End of list marker
};

struct ShaderOverride {
	std::wstring first_ini_section;
	DepthBufferFilter depth_filter;
	char model[20]; // More than long enough for even ps_4_0_level_9_0
	int allow_duplicate_hashes;
	float filter_index, backup_filter_index;

	xxmi::ScriptProgram command_list;
	xxmi::ScriptProgram post_command_list;

	ShaderOverride() :
		depth_filter(DepthBufferFilter::NONE),
		allow_duplicate_hashes(1),
		filter_index(FLT_MAX),
		backup_filter_index(FLT_MAX)
	{
		model[0] = '\0';
	}
};
typedef std::unordered_map<std::uint64_t, struct ShaderOverride> ShaderOverrideMap;
