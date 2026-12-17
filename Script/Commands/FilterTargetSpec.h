#pragma once

#include <cstdint>

#include "../../Graphics/Common/EnumName.h"
#include "BackendObject.h"

namespace xxmi {

enum class ResourceFilterTargetType : uint32_t {
	INVALID = 0b00000000000000000000000000000000,

	FILTER = 0b00000000000000000000000000000001,
	EMPTY = 0b00000000000000000000000000000010,
};
SENSIBLE_ENUM(ResourceFilterTargetType);
static constexpr EnumName_t<const wchar_t*, ResourceFilterTargetType> ResourceFilterTypeNames[] = {
	{L"Filter", ResourceFilterTargetType::FILTER},
	{L"Empty", ResourceFilterTargetType::EMPTY},

	{nullptr, ResourceFilterTargetType::INVALID} // End of list marker
};

enum class ResourceFilterTargetEvaluationMode : uint32_t {
	INVALID         = 0b00000000000000000000000000000000,

	FILTER_IDENTITY = 0b00000000000000000000000000000001,
	FORMAT          = 0b00000000000000000000000000000010,
	CONFIDENCE      = 0b00000000000000000000000000000100,
};
SENSIBLE_ENUM(ResourceFilterTargetEvaluationMode);
static constexpr EnumName_t<const wchar_t*, ResourceFilterTargetEvaluationMode> ResourceFilterTargetEvaluationModeNames[] = {
	{L"FilterIdentity", ResourceFilterTargetEvaluationMode::FILTER_IDENTITY},
	{L"Format", ResourceFilterTargetEvaluationMode::FORMAT},
	{L"Confidence", ResourceFilterTargetEvaluationMode::CONFIDENCE},

	{nullptr, ResourceFilterTargetEvaluationMode::INVALID} // End of list marker
};

// What a filter reference says in the ini, with the backend filter it names already looked up.
struct ParsedFilterTarget {
	ResourceFilterTargetType type = ResourceFilterTargetType::INVALID;
	ResourceFilterTargetEvaluationMode evaluation_mode = ResourceFilterTargetEvaluationMode::INVALID;
	BackendObject *filter = nullptr;
};

}
