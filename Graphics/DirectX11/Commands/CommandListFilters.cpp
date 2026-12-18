// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandListLog.h"
#include "../../../Core/Commands/IndexedParamOverride.h"
#include "../../../Core/Expressions/Operators.h"
#include "../../../Core/CacheReadTypes.h"
#include "../../../Core/Hash.h"
#include "D3D11Operands.h"
#include "D3D11CommandFactory.h"

#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include "../D3D11Device.h"
#include "../D3D11Context.h"
#include "Override.h"
#include "../Diagnostics/profiling.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../Diagnostics/Hunting.h"
#include "../../../Platform/Windows/Os/cursor.h"

#include <D3DCompiler.h>
#include "CommandListInternal.h"


#pragma region ResourceFilter

ResourceFilter* ResourceFilter::ResolveFilter()
{
	return source_filter ? source_filter->ResolveFilter() : this;
}

bool ResourceFilter::SetSource(ResourceFilter* src)
{
	if (src == source_filter)
		return true;

	if (!src)
	{
		source_filter = nullptr;
		return true;
	}

	ResourceFilter* root = src->ResolveFilter();

	// Prevent self-reference.
	if (root == this) {
		LogOverlayW(LOG_NOTICE, L"Ignoring cyclic filter reference `%ls` <=> `%ls`\n",
			name.c_str(), src->name.c_str());
		return false;
	}

	source_filter = root;
	return true;
}

void ResourceFilter::CopyMetadataFrom(const ResourceFilter& src)
{
	is_empty = src.is_empty;

	match_dhash = src.match_dhash;
	match_format = src.match_format;
	match_confidence = src.match_confidence;
}

float ResourceFilterTarget::GetFilterId(CommandListState* state)
{
	ResourceFilter* resource_filter = GetFilter();

	if (!resource_filter || resource_filter->is_empty)
		return 0.0f;

	// Hash 64-bit pointer to mix bits
	uint64_t hash = xxmi::core::HashPointer(resource_filter);

	// Encode 64-bit hash as float30 to preserve as much precision as possible at low cost.
	return xxmi::core::EncodeFloat30((uint32_t)hash);
}

#pragma endregion ResourceFilter


// A Core command has no keeps_binds:
// a copy that must not run over pending binds flushes them through this action.
void flush_pending_binds_action(xxmi::ExecutionContext &context)
{
	EnterD3D11Command(context, false);
}

// What the portable filter copy acts on, shared by the actions injected into it:
struct FilterCopyTargets {
	ResourceFilterTarget src;
	ResourceFilterTarget dst;
	ResourceCopyOptions options;
	ResourceFilter* failed_root = nullptr;
};

static void copy_filter_fields(FilterCopyTargets& targets, CommandListState* state)
{
	// Operation enters "failed" state when recursively resolved SRC root is DST.
	// It allows to bail on cyclic reference to avoid runtime overhead from warnings spam.
	if (targets.failed_root) {
		if (targets.src.filter && targets.failed_root != targets.src.filter->ResolveFilter())
			targets.failed_root = nullptr;  // Recover from "failed" state if SRC root changed.
		else
			return;
	}

	if (targets.options & ResourceCopyOptions::COPY_MASK)
	{
		if (targets.options & ResourceCopyOptions::COPY) {
			COMMAND_LIST_LOG(state, "  copying filter fields\n");
			targets.dst.filter->CopyMetadataFrom(*targets.src.filter);
		}
	}
	else {
		COMMAND_LIST_LOG(state, "  copying filter by reference\n");
		if (!targets.dst.filter->SetSource(targets.src.filter)) {
			// Cyclic reference encountered. Enter "failed" state.
			targets.failed_root = targets.src.filter->ResolveFilter();
		}
	}
}

// The dispatch shape is portable (Core FilterCopy.h).
// The filter actions keep their original bodies,
// and the failed_root cycle logic stays here because it compares ResourceFilter* roots:
static void wire_filter_copy_operation(xxmi::ResourceFilterCopyOperation& portable, const std::shared_ptr<FilterCopyTargets>& targets)
{
	portable.src_kind = (targets->src.type == ResourceFilterTargetType::FILTER)
		? xxmi::ResourceFilterCopyOperation::SourceKind::FILTER
		: xxmi::ResourceFilterCopyOperation::SourceKind::EMPTY;

	portable.enter_command = flush_pending_binds_action;
	portable.copy_filter_fields = [targets](xxmi::ExecutionContext &context) {
		copy_filter_fields(*targets, &as_d3d11_state(context));
	};
	portable.reset_filter = [targets]() {
		// Reset filter proxy state.
		targets->dst.filter->SetSource(nullptr);
	};
}

// Defined here, next to the actions it wires, which are local to this file.
std::unique_ptr<xxmi::ScriptCommand> xxmi::d3d11::D3D11CommandFactory::CreateFilterCopy(xxmi::FilterCopySpec &&spec)
{
	auto targets = std::make_shared<FilterCopyTargets>();
	targets->src.Adopt(std::move(spec.src));
	targets->dst.Adopt(std::move(spec.dst));
	targets->options = spec.options;

	auto operation = std::make_unique<xxmi::ResourceFilterCopyOperation>();
	wire_filter_copy_operation(*operation, targets);

	return operation;
}


float MemberArg::GetValue(CommandListState* state)
{
	if (expression)
		return expression->evaluate(state);

	return 0.0f;
}

const std::wstring& MemberArg::GetString() const
{
	return constant_string;
}

bool contains_whitespace(const wchar_t* str, size_t len)
{
	while (len--)
		if (iswspace(*str++))
			return true;
	return false;
}

bool ResourceCopyTarget::IsRange() const
{
	return spec.IsRange();
}

static xxmi::CacheReadTypes cache_read_types;

void ClearRegionHashTypes()
{
	cache_read_types.Clear();
}

DataCacheBindFlags RegionHashTypes()
{
	return cache_read_types.Types();
}

static DataCacheBindFlags cache_read_target_types(ResourceCopyTargetType type)
{
	switch (type) {
		case ResourceCopyTargetType::VERTEX_BUFFER:
			return DataCacheBindFlags::VERTEX_BUFFER;
		case ResourceCopyTargetType::INDEX_BUFFER:
			return DataCacheBindFlags::INDEX_BUFFER;
		case ResourceCopyTargetType::CONSTANT_BUFFER:
			return DataCacheBindFlags::CONSTANT_BUFFER;
		case ResourceCopyTargetType::SHADER_RESOURCE:
			return DataCacheBindFlags::SHADER_RESOURCE;
		case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
			return DataCacheBindFlags::UNORDERED_ACCESS;
		default:
			break;
	}

	// A custom resource, pool, `this` or a view can hold a buffer of any type:
	return DataCacheBindFlags::ALL_MASK;
}

void NoteCacheReadTarget(const xxmi::ResourceTargetSpec &spec)
{
	cache_read_types.Note(cache_read_target_types(spec.type));
}
