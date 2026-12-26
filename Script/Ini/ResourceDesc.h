#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "Common/EnumName.h"

namespace xxmi {

enum class CustomResourceType {
	INVALID,
	BUFFER,
	STRUCTURED_BUFFER,
	RAW_BUFFER,
	TEXTURE1D,
	TEXTURE2D,
	TEXTURE3D,
	CUBE,
};
static constexpr EnumName_t<const wchar_t *, CustomResourceType> CustomResourceTypeNames[] = {
	// Use the same names as HLSL here since they are what shaderhackers will see in the shaders,
	// even if some of these have no distinction from our point of view, or are just a misc flag:
	{L"Buffer", CustomResourceType::BUFFER},
	{L"StructuredBuffer", CustomResourceType::STRUCTURED_BUFFER},
	{L"AppendStructuredBuffer", CustomResourceType::STRUCTURED_BUFFER},
	{L"ConsumeStructuredBuffer", CustomResourceType::STRUCTURED_BUFFER},
	{L"ByteAddressBuffer", CustomResourceType::RAW_BUFFER},
	{L"Texture1D", CustomResourceType::TEXTURE1D},
	{L"Texture2D", CustomResourceType::TEXTURE2D},
	{L"Texture3D", CustomResourceType::TEXTURE3D},
	{L"TextureCube", CustomResourceType::CUBE},
	// RW variants are identical to the above (it's the usage that counts):
	{L"RWBuffer", CustomResourceType::BUFFER},
	{L"RWStructuredBuffer", CustomResourceType::STRUCTURED_BUFFER},
	{L"RWByteAddressBuffer", CustomResourceType::RAW_BUFFER},
	{L"RWTexture1D", CustomResourceType::TEXTURE1D},
	{L"RWTexture2D", CustomResourceType::TEXTURE2D},
	{L"RWTexture3D", CustomResourceType::TEXTURE3D},

	{nullptr, CustomResourceType::INVALID} // End of list marker
};

// Values match DirectX::WIC_LOADER_FLAGS and DDS_LOADER_FLAGS, which the DX11 side asserts.
enum class CustomColorSpace {
	DEFAULT = 0,
	SRGB    = 0x1,
	LINEAR  = 0x2,
};
static constexpr EnumName_t<const wchar_t *, CustomColorSpace> CustomColorSpaceNames[] = {
	{L"sRGB", CustomColorSpace::SRGB},
	{L"Linear", CustomColorSpace::LINEAR},

	{nullptr, CustomColorSpace::DEFAULT} // End of list marker
};

// The bind flags are usually set automatically,
// but there are cases where these can be used to influence driver heuristics (e.g.
// a buffer that includes a render target or UAV bind flag may be stereoised),
// so we allow them to be set manually as well.
// If specified these will *replace* the bind flags 3DMigoto sets automatically - if you use these,
// you presumably know what you are doing. This enumeration is essentially the same as D3D11_BIND_FLAG,
// but this allows us to use parse_enum_option_string.
// The DX11 side asserts that the values match.
enum class CustomResourceBindFlags {
	INVALID         = 0x00000000,
	VERTEX_BUFFER   = 0x1,
	INDEX_BUFFER    = 0x2,
	CONSTANT_BUFFER = 0x4,
	SHADER_RESOURCE = 0x8,
	STREAM_OUTPUT   = 0x10,
	RENDER_TARGET   = 0x20,
	DEPTH_STENCIL   = 0x40,
	UNORDERED_ACCESS= 0x80,
	DECODER         = 0x200,
	VIDEO_ENCODER   = 0x400,
};
SENSIBLE_ENUM(CustomResourceBindFlags);
static constexpr EnumName_t<const wchar_t *, CustomResourceBindFlags> CustomResourceBindFlagNames[] = {
	{L"vertex_buffer", CustomResourceBindFlags::VERTEX_BUFFER},
	{L"index_buffer", CustomResourceBindFlags::INDEX_BUFFER},
	{L"constant_buffer", CustomResourceBindFlags::CONSTANT_BUFFER},
	{L"shader_resource", CustomResourceBindFlags::SHADER_RESOURCE},
	{L"stream_output", CustomResourceBindFlags::STREAM_OUTPUT},
	{L"render_target", CustomResourceBindFlags::RENDER_TARGET},
	{L"depth_stencil", CustomResourceBindFlags::DEPTH_STENCIL},
	{L"unordered_access", CustomResourceBindFlags::UNORDERED_ACCESS},
	{L"decoder", CustomResourceBindFlags::DECODER},
	{L"video_encoder", CustomResourceBindFlags::VIDEO_ENCODER},
	{nullptr, CustomResourceBindFlags::INVALID} // End of list marker
};

enum class ResourceMiscFlags {
	INVALID                          = 0,
	GENERATE_MIPS                    = 0x00000001,
	SHARED                           = 0x00000002,
	TEXTURECUBE                      = 0x00000004,
	DRAWINDIRECT_ARGS                = 0x00000010,
	BUFFER_ALLOW_RAW_VIEWS           = 0x00000020,
	BUFFER_STRUCTURED                = 0x00000040,
	RESOURCE_CLAMP                   = 0x00000080,
	SHARED_KEYEDMUTEX                = 0x00000100,
	GDI_COMPATIBLE                   = 0x00000200,
	SHARED_NTHANDLE                  = 0x00000800,
	RESTRICTED_CONTENT               = 0x00001000,
	RESTRICT_SHARED_RESOURCE         = 0x00002000,
	RESTRICT_SHARED_RESOURCE_DRIVER  = 0x00004000,
	GUARDED                          = 0x00008000,
	TILE_POOL                        = 0x00020000,
	TILED                            = 0x00040000,
	HW_PROTECTED                     = 0x00080000,
};
SENSIBLE_ENUM(ResourceMiscFlags);
static constexpr EnumName_t<const wchar_t *, ResourceMiscFlags> ResourceMiscFlagNames[] = {
	{L"generate_mips", ResourceMiscFlags::GENERATE_MIPS},
	{L"shared", ResourceMiscFlags::SHARED},
	{L"texturecube", ResourceMiscFlags::TEXTURECUBE},
	{L"drawindirect_args", ResourceMiscFlags::DRAWINDIRECT_ARGS},
	{L"buffer_allow_raw_views", ResourceMiscFlags::BUFFER_ALLOW_RAW_VIEWS},
	{L"buffer_structured", ResourceMiscFlags::BUFFER_STRUCTURED},
	{L"resource_clamp", ResourceMiscFlags::RESOURCE_CLAMP},
	{L"shared_keyedmutex", ResourceMiscFlags::SHARED_KEYEDMUTEX},
	{L"gdi_compatible", ResourceMiscFlags::GDI_COMPATIBLE},
	{L"shared_nthandle", ResourceMiscFlags::SHARED_NTHANDLE},
	{L"restricted_content", ResourceMiscFlags::RESTRICTED_CONTENT},
	{L"restrict_shared_resource", ResourceMiscFlags::RESTRICT_SHARED_RESOURCE},
	{L"restrict_shared_resource_driver", ResourceMiscFlags::RESTRICT_SHARED_RESOURCE_DRIVER},
	{L"guarded", ResourceMiscFlags::GUARDED},
	{L"tile_pool", ResourceMiscFlags::TILE_POOL},
	{L"tiled", ResourceMiscFlags::TILED},
	{L"hw_protected", ResourceMiscFlags::HW_PROTECTED},
	{nullptr, ResourceMiscFlags::INVALID} // End of list marker
};

// Whether D3D11 accepts the structured flag on a buffer with these values:
inline bool CanBeStructuredBuffer(const unsigned misc_flags, const unsigned bind_flags, const unsigned byte_width, const unsigned stride)
{
	constexpr unsigned MAX_STRIDE = 2048;
	const unsigned refused_misc_flags = static_cast<unsigned>(ResourceMiscFlags::BUFFER_ALLOW_RAW_VIEWS)
		| static_cast<unsigned>(ResourceMiscFlags::DRAWINDIRECT_ARGS)
		| static_cast<unsigned>(ResourceMiscFlags::TILE_POOL);
	const unsigned accepted_bind_flags = CustomResourceBindFlags::SHADER_RESOURCE | CustomResourceBindFlags::UNORDERED_ACCESS;

	if ((misc_flags & refused_misc_flags) || (bind_flags & ~accepted_bind_flags))
		return false;

	return stride && stride <= MAX_STRIDE && stride % 4 == 0 && byte_width % stride == 0;
}

// Whether D3D11 accepts the raw views flag on a buffer with these values:
inline bool CanAllowRawViews(const unsigned misc_flags, const unsigned bind_flags)
{
	const unsigned refused_misc_flags = static_cast<unsigned>(ResourceMiscFlags::BUFFER_STRUCTURED)
		| static_cast<unsigned>(ResourceMiscFlags::TILE_POOL);
	const unsigned needed_bind_flags = CustomResourceBindFlags::SHADER_RESOURCE | CustomResourceBindFlags::UNORDERED_ACCESS;

	return !(misc_flags & refused_misc_flags) && (bind_flags & needed_bind_flags);
}

// Whether D3D11 accepts the cube flag on a 2D texture with these values:
inline bool CanBeCube(const unsigned width, const unsigned height, const unsigned array_size, const unsigned sample_count)
{
	constexpr unsigned CUBE_FACES = 6;

	return width == height && array_size && array_size % CUBE_FACES == 0 && sample_count == 1;
}

// The flags a custom resource must support, gathered from every target it is bound to.
struct ResourceUsageFlags {
	CustomResourceBindFlags bind = CustomResourceBindFlags::INVALID;
	ResourceMiscFlags misc = ResourceMiscFlags::INVALID;
};

enum class UsageFlagsResult {
	ADDED,
	// A constant buffer cannot share a resource with any other bind flag, whichever of the two comes second:
	CONSTANT_BUFFER_ADDED_TO_OTHER_FLAGS,
	OTHER_FLAGS_ADDED_TO_CONSTANT_BUFFER,
};

// The misc flags are merged even when the bind flags are refused, as the resource has always done.
inline UsageFlagsResult MergeUsageFlags(ResourceUsageFlags &flags, const ResourceUsageFlags &extra)
{
	const int constant_buffer = static_cast<int>(CustomResourceBindFlags::CONSTANT_BUFFER);
	const int bind = static_cast<int>(flags.bind);
	int misc = static_cast<int>(flags.misc) | static_cast<int>(extra.misc);

	flags.misc = static_cast<ResourceMiscFlags>(misc);

	if (static_cast<int>(extra.bind) & constant_buffer) {
		if (bind && bind != constant_buffer)
			return UsageFlagsResult::CONSTANT_BUFFER_ADDED_TO_OTHER_FLAGS;

		flags.bind = CustomResourceBindFlags::CONSTANT_BUFFER;

		// Structured and raw buffer flags are meaningless for constant buffers.
		misc &= ~(static_cast<int>(ResourceMiscFlags::BUFFER_STRUCTURED) | static_cast<int>(ResourceMiscFlags::BUFFER_ALLOW_RAW_VIEWS));
		flags.misc = static_cast<ResourceMiscFlags>(misc);

		return UsageFlagsResult::ADDED;
	}

	if (bind & constant_buffer)
		return UsageFlagsResult::OTHER_FLAGS_ADDED_TO_CONSTANT_BUFFER;

	flags.bind = static_cast<CustomResourceBindFlags>(bind | static_cast<int>(extra.bind));

	return UsageFlagsResult::ADDED;
}

// A DXGI_FORMAT value, kept as a plain integer so that this header names no DXGI type.
using DxgiFormatCode = int32_t;
inline constexpr DxgiFormatCode kFormatCodeUnset = -1;

// What a [Resource] section says; the D3D objects it becomes live in CustomResource.
struct CustomResourceDesc {
	std::wstring filename;
	int max_copies_per_frame = 0;

	// Used to override description when copying or synthesise resources from scratch:
	CustomResourceType override_type = CustomResourceType::INVALID;
	CustomResourceBindFlags override_bind_flags = CustomResourceBindFlags::INVALID;
	ResourceMiscFlags override_misc_flags = ResourceMiscFlags::INVALID;
	DxgiFormatCode override_format = kFormatCodeUnset;
	CustomColorSpace override_color_space = CustomColorSpace::DEFAULT;
	int override_width = -1;
	int override_height = -1;
	int override_depth = -1;
	int override_mips = -1;
	int override_array = -1;
	int override_msaa = -1;
	int override_msaa_quality = -1;
	int override_byte_width = -1;
	int override_stride = -1;

	float width_multiply = 1.0f;
	float height_multiply = 1.0f;

	// Shared and never modified: pool elements copy the template's desc and must not free or resize it.
	std::shared_ptr<const std::vector<unsigned char>> initial_data;
};

}

namespace xxmi {

// Returned by ParseDxgiFormatCode for text that is neither a name nor an allowed number:
// UNKNOWN (0) is a valid format, so it cannot signal the error.
constexpr DxgiFormatCode kDxgiFormatInvalid = -1;

const char *DxgiFormatName(unsigned int code);

DxgiFormatCode ParseDxgiFormatCode(const char *text, bool allow_numeric);
DxgiFormatCode ParseDxgiFormatCode(const wchar_t *text, bool allow_numeric);

}
