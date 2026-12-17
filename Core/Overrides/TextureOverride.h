#pragma once

#include <cfloat>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "../FuzzyMatch.h"
#include "../Runtime/ScriptProgram.h"

struct TextureOverride {
	std::wstring ini_section;
	int format;
	int width;
	int height;
	float width_multiply;
	float height_multiply;
	int override_byte_width;
	int override_num_elements;
	std::vector<int> iterations;
	bool expand_region_copy;
	bool deny_cpu_read;
	float filter_index;
	float backup_filter_index;

	bool has_draw_context_match;
	bool has_match_priority;
	int priority;
	xxmi::core::FuzzyMatch match_first_vertex;
	xxmi::core::FuzzyMatch match_first_index;
	xxmi::core::FuzzyMatch match_first_instance;
	xxmi::core::FuzzyMatch match_vertex_count;
	xxmi::core::FuzzyMatch match_index_count;
	xxmi::core::FuzzyMatch match_instance_count;

	xxmi::ScriptProgram command_list;
	xxmi::ScriptProgram post_command_list;

	TextureOverride() :
		format(-1),
		width(-1),
		height(-1),
		width_multiply(1.0),
		height_multiply(1.0),
		override_byte_width(-1),
		override_num_elements(-1),
		expand_region_copy(false),
		deny_cpu_read(false),
		filter_index(FLT_MAX),
		has_draw_context_match(false),
		has_match_priority(false),
		priority(0)
	{}
};

// The TextureOverrideList will be sorted because we want multiple
// [TextureOverrides] that share the same hash (differentiated by draw context
// matching) to always be processed in the same order for consistent results.
// We can't use a std::set to enforce this ordering, as that makes the
// TextureOverrides const, but there are a few places we modify it. Instead, we
// will sort it in the ini parser when we create the list.
typedef std::vector<struct TextureOverride> TextureOverrideList;
typedef std::unordered_map<uint32_t, TextureOverrideList> TextureOverrideMap;
