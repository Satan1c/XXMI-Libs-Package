#pragma once

#include "../../Graphics/Common/EnumName.h"
#include "ResourceTargetParse.h"

namespace xxmi {

enum class ResourceCopyOptions {
	INVALID         = 0b0000000000000000,

	COPY            = 0b0000000000000001,
	RESOLVE_MSAA    = 0b0000000000001000,
	COPY_DESC       = 0b0000000010000000,
	REFERENCE       = 0b0000000000000010,
	
	COPY_MASK       = 0b0000000011001001, // Anything that implies a copy
	COPY_TYPE_MASK  = 0b0000000011001011, // Anything that implies a copy or a reference

	UNLESS_NULL     = 0b0000000000000100,
	MONO            = 0b0000000000100000,
	SET_VIEWPORT    = 0b0000000100000000,
	NO_VIEW_CACHE   = 0b0000001000000000,
	RAW_VIEW        = 0b0000010000000000,
	
	UNKNOWN         = 0b1000000000000000, // Parsing encountered unknown options
};
SENSIBLE_ENUM(ResourceCopyOptions);
static constexpr EnumName_t<const wchar_t *, ResourceCopyOptions> ResourceCopyOptionNames[] = {
	{L"copy", ResourceCopyOptions::COPY},
	{L"ref", ResourceCopyOptions::REFERENCE},
	{L"reference", ResourceCopyOptions::REFERENCE},
	{L"copy_desc", ResourceCopyOptions::COPY_DESC},
	{L"copy_description", ResourceCopyOptions::COPY_DESC},
	{L"unless_null", ResourceCopyOptions::UNLESS_NULL},
	{L"mono", ResourceCopyOptions::MONO},
	{L"set_viewport", ResourceCopyOptions::SET_VIEWPORT},
	{L"no_view_cache", ResourceCopyOptions::NO_VIEW_CACHE},
	{L"raw", ResourceCopyOptions::RAW_VIEW},

	// This one currently depends on device support for resolving the
	// given texture format (D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE), and
	// currently has no fallback, so we can't rely on it - don't encourage
	// people to use it and don't document it. TODO: Implement a fallback
	// using a shader to resolve any unsupported formats.
	{L"resolve_msaa", ResourceCopyOptions::RESOLVE_MSAA},

	{nullptr, ResourceCopyOptions::INVALID} // End of list marker
};
// TODO: Add support for more behaviour modifiers, here's a few ideas
// off the top of my head - I don't intend to implement all these
// unless we have a proven need for them or maybe if they are trivial
// and have real potential to be useful later. For now they are just
// food for thought:
//
// view_format= - override DXGI Format when creating a view
// if_dest_is_null - only perform the operation if the destination is not currently assigned
// if_dest_is_compatible - only perform the operation if the destination exists, and is compatible with the source
// if_dest_is_null_or_incompatible - only perform the operation if the destination is not currently assigned, or is incompatible
// copy_subresource_region=... - Use copy_subresource_region instead of copy_resource
// mip_map, array, etc. - create a view that exposes only part of the resource
// overwrite - instead of creating a new resource for a copy operation, overwrite the resource already assigned to the destination (if it exists and is compatible)

// A resource copy as the ini wrote it: the two targets and the options between them.
struct ResourceCopySpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

}
