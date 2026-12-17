#include "ResourceDataParse.h"
#include "DxgiFormatNames.h"
#include "IniSettings.h"
#include "../Host/IniHost.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <sstream>
#include <vector>

namespace xxmi {

namespace {

enum class ResourceDataFormat : DxgiFormatCode {
	UNSET = kFormatCodeUnset,
	R32G32B32A32_FLOAT = 2,
	R32G32B32A32_UINT = 3,
	R32G32B32A32_SINT = 4,
	R32G32B32_FLOAT = 6,
	R32G32B32_UINT = 7,
	R32G32B32_SINT = 8,
	R16G16B16A16_FLOAT = 10,
	R16G16B16A16_UNORM = 11,
	R16G16B16A16_UINT = 12,
	R16G16B16A16_SNORM = 13,
	R16G16B16A16_SINT = 14,
	R32G32_FLOAT = 16,
	R32G32_UINT = 17,
	R32G32_SINT = 18,
	R8G8B8A8_UNORM = 28,
	R8G8B8A8_UNORM_SRGB = 29,
	R8G8B8A8_UINT = 30,
	R8G8B8A8_SNORM = 31,
	R8G8B8A8_SINT = 32,
	R16G16_FLOAT = 34,
	R16G16_UNORM = 35,
	R16G16_UINT = 36,
	R16G16_SNORM = 37,
	R16G16_SINT = 38,
	D32_FLOAT = 40,
	R32_FLOAT = 41,
	R32_UINT = 42,
	R32_SINT = 43,
	R8G8_UNORM = 49,
	R8G8_UINT = 50,
	R8G8_SNORM = 51,
	R8G8_SINT = 52,
	R16_FLOAT = 54,
	D16_UNORM = 55,
	R16_UNORM = 56,
	R16_UINT = 57,
	R16_SNORM = 58,
	R16_SINT = 59,
	R8_UNORM = 61,
	R8_UINT = 62,
	R8_SNORM = 63,
	R8_SINT = 64,
	A8_UNORM = 65,
	R1_UNORM = 66,
	R8G8_B8G8_UNORM = 68,
	G8R8_G8B8_UNORM = 69,
	B8G8R8A8_UNORM = 87,
	B8G8R8X8_UNORM = 88,
	B8G8R8A8_UNORM_SRGB = 91,
	B8G8R8X8_UNORM_SRGB = 93,
};

void warn(const std::wstring &message)
{
	const auto &policy = host::GetIniHostPolicy();
	if (policy.warn)
		policy.warn(message);
}

void warn_narrow_value(const std::wstring &prefix, const std::string &value, const std::wstring &suffix)
{
	const auto &policy = host::GetIniHostPolicy();
	if (policy.warn_narrow_value)
		policy.warn_narrow_value(prefix, value, suffix);
}

void warn_float(ResourceDataWarning warn_narrow, const char *format, float value)
{
	char message[160];
	std::snprintf(message, std::size(message), format, value);
	warn_narrow(message);
}

static const char *type_to_format(float)
{
	return "%f%n";
}

static const char *type_to_format(unsigned int)
{
	return "%u%n";
}

static const char *type_to_format(signed int)
{
	return "%i%n";
}

static const char *type_to_format(unsigned short)
{
	return "%hu%n";
}

static const char *type_to_format(signed short)
{
	return "%hi%n";
}

static const char *type_to_format(unsigned char)
{
	return "%hhu%n";
}

static const char *type_to_format(signed char)
{
	return "%hhi%n";
}

template <typename T>
static std::vector<T> string_to_typed_array(std::istringstream *tokens)
{
	std::string token;
	std::vector<T> list;
	T val = 0;
	int ret, len = 0;
	unsigned uval;

	while (std::getline(*tokens, token, ' ')) {
		if (token.empty())
			continue;

		ret = std::sscanf(token.c_str(), "0x%x%n", &uval, &len);
		if (ret != 0 && ret != EOF && static_cast<size_t>(len) == token.length()) {
			// Hex tokens are bit patterns, truncated to the destination width.
			// Keep the original little-endian byte interpretation without aliasing.
			static_assert(sizeof(T) <= sizeof(uval));
			if constexpr (sizeof(T) == 1)
				list.push_back(std::bit_cast<T>(static_cast<uint8_t>(uval)));
			else if constexpr (sizeof(T) == 2)
				list.push_back(std::bit_cast<T>(static_cast<uint16_t>(uval)));
			else
				list.push_back(std::bit_cast<T>(static_cast<uint32_t>(uval)));
			continue;
		}

		ret = std::sscanf(token.c_str(), type_to_format(val), &val, &len);
		if (ret != 0 && ret != EOF && static_cast<size_t>(len) == token.length()) {
			list.push_back(val);
			continue;
		}

		warn_narrow_value(L"String-to-typed-array parse error: ", token, L"\n");
	}

	return list;
}

template <typename T>
static void ConstructInitialData(CustomResourceDesc &resource, std::istringstream *tokens, ResourceDataWarning warn_narrow)
{
	std::vector<T> vals;

	vals = string_to_typed_array<T>(tokens);

	// We use malloc() here because the custom resource may realloc() the
	// buffer to the correct size when substantiating:
	resource.initial_data_size = sizeof(T) * vals.size();
	resource.initial_data = malloc(resource.initial_data_size);
	if (!resource.initial_data) {
		warn_narrow("ERROR allocating initial data\n");
		return;
	}

	memcpy(resource.initial_data, vals.data(), resource.initial_data_size);
}


static void ConstructInitialDataNorm(CustomResourceDesc &resource, std::istringstream *tokens, int bytes, bool snorm, ResourceDataWarning warn_narrow)
{
	std::vector<float> vals;
	union {
		void *union_buf;
		unsigned short *unorm16_buf;
		signed short *snorm16_buf;
		unsigned char *unorm8_buf;
		signed char *snorm8_buf;
	};
	size_t i;
	float val;

	vals = string_to_typed_array<float>(tokens);

	// We use malloc() here because the custom resource may realloc() the
	// buffer to the correct size when substantiating:
	resource.initial_data_size = bytes * vals.size();
	resource.initial_data = malloc(resource.initial_data_size);
	if (!resource.initial_data) {
		warn_narrow("ERROR allocating initial data\n");
		return;
	}

	union_buf = resource.initial_data;

	for (i = 0; i < vals.size(); i++) {
		val = vals[i];

		if (std::isnan(val)) {
			warn_float(warn_narrow, "Special value unsupported as normalized integer: %f\n", val);
			val = 0;
		} else if (snorm) {
			if (val < -1.0 || val > 1.0)
				warn_float(warn_narrow, "Value out of [-1, +1] range: %f\n", val);
			val = std::max(std::min(val, 1.0f), -1.0f);
		} else {
			if (val < 0.0 || val > 1.0)
				warn_float(warn_narrow, "Value out of [0, +1] range: %f\n", val);
			val = std::max(std::min(val, 1.0f), 0.0f);
		}

		if (bytes == 2) {
			if (snorm)
				snorm16_buf[i] = (signed short)(val * 0x7fff);
			else
				unorm16_buf[i] = (unsigned short)(val * 0xffff);
		} else {
			if (snorm)
				snorm8_buf[i] = (signed char)(val * 0x7f);
			else
				unorm8_buf[i] = (unsigned char)(val * 0xff);
		}
	}
}

static void ConstructInitialDataString(CustomResourceDesc &resource, std::string *data, DxgiFormatCode &runtime_format, ResourceDataWarning warn_narrow)
{
	// Currently this requires a byte array format, though we could
	// possibly add utf32 (... or the worst-of-all-worlds utf16) in the
	// future to support text shaders with international character support.
	// The format cannot currently be specified inline, though we will
	// allow it to be implied if not specified.
	switch(static_cast<ResourceDataFormat>(resource.override_format)) {
	case ResourceDataFormat::UNSET:
		runtime_format = static_cast<DxgiFormatCode>(ResourceDataFormat::R8_UINT);
		// Fall through
	case ResourceDataFormat::R8_UINT:
	case ResourceDataFormat::R8_SINT:
		resource.initial_data_size = data->length() - 2;
		resource.initial_data = malloc(resource.initial_data_size);
		if (!resource.initial_data) {
			warn_narrow("ERROR allocating initial data\n");
			return;
		}
		memcpy(resource.initial_data, data->c_str() + 1, resource.initial_data_size);
		return;
	default:
		warn_narrow("Unsupported format for specifying initial data as text\n");
		return;
	}
}

}

void ParseResourceInitialData(CustomResourceDesc &resource, const wchar_t *section, DxgiFormatCode &runtime_format, ResourceDataWarning warn_narrow)
{
	std::string setting, token;
	ResourceDataFormat format;

	if (!GetIniStringAndLog(section, L"data", nullptr, &setting))
		return;

	std::istringstream tokens(setting);

	switch (resource.override_type) {
		case CustomResourceType::BUFFER:
		case CustomResourceType::STRUCTURED_BUFFER:
		case CustomResourceType::RAW_BUFFER:
			break;
		default:
			warn(L"Initial data currently only supported on buffers\n - [" + std::wstring(section) + L"]\n");
			// TODO: Support Textures as well (remember to fill out row/depth pitch)
			return;
	}

	if (!resource.filename.empty()) {
		warn(L"Initial data and filename cannot be used together\n - [" + std::wstring(section) + L"]\n");
		return;
	}

	// Check for text data:
	if (setting.length() >= 2 && setting.front() == '"' && setting.back() == '"')
		return ConstructInitialDataString(resource, &setting, runtime_format, warn_narrow);

	// The format can be specified inline as the first entry in the data
	// line, or separately as its own setting. Specifying it inline is
	// mostly intended for structured buffers, where the resource doesn't
	// have one format, but we might still want to specify initial data,
	// and we will need a format for that. Later we might expand this to
	// allow formats to be specified elsewhere in the data line to switch
	// parsing formats on the fly for more complex structured buffers.
	// e.g. data = R32_FLOAT 1 2 3 4
	std::getline(tokens, token, ' ');
	format = static_cast<ResourceDataFormat>(ParseDxgiFormatCode(token.c_str(), false));
	if (format == ResourceDataFormat::UNSET) {
		format = static_cast<ResourceDataFormat>(resource.override_format);
		tokens.seekg(0);
	}

	switch (format) {
	case ResourceDataFormat::R32G32B32A32_FLOAT:
	case ResourceDataFormat::R32G32B32_FLOAT:
	case ResourceDataFormat::R32G32_FLOAT:
	case ResourceDataFormat::D32_FLOAT:
	case ResourceDataFormat::R32_FLOAT:
		ConstructInitialData<float>(resource, &tokens, warn_narrow);
		break;

	case ResourceDataFormat::R32G32B32A32_UINT:
	case ResourceDataFormat::R32G32B32_UINT:
	case ResourceDataFormat::R32G32_UINT:
	case ResourceDataFormat::R32_UINT:
		ConstructInitialData<unsigned int>(resource, &tokens, warn_narrow);
		break;

	case ResourceDataFormat::R32G32B32A32_SINT:
	case ResourceDataFormat::R32G32B32_SINT:
	case ResourceDataFormat::R32G32_SINT:
	case ResourceDataFormat::R32_SINT:
		ConstructInitialData<signed int>(resource, &tokens, warn_narrow);
		break;

	// TODO: 16-bit floats:
	// case ResourceDataFormat::R16G16B16A16_FLOAT:
	// case ResourceDataFormat::R16G16_FLOAT:
	// case ResourceDataFormat::R16_FLOAT:
	// 	break;

	case ResourceDataFormat::R16G16B16A16_UNORM:
	case ResourceDataFormat::R16G16_UNORM:
	case ResourceDataFormat::D16_UNORM:
	case ResourceDataFormat::R16_UNORM:
		ConstructInitialDataNorm(resource, &tokens, 2, false, warn_narrow);
		break;

	case ResourceDataFormat::R16G16B16A16_SNORM:
	case ResourceDataFormat::R16G16_SNORM:
	case ResourceDataFormat::R16_SNORM:
		ConstructInitialDataNorm(resource, &tokens, 2, true, warn_narrow);
		break;

	case ResourceDataFormat::R16G16B16A16_UINT:
	case ResourceDataFormat::R16G16_UINT:
	case ResourceDataFormat::R16_UINT:
		ConstructInitialData<unsigned short>(resource, &tokens, warn_narrow);
		break;

	case ResourceDataFormat::R16G16B16A16_SINT:
	case ResourceDataFormat::R16G16_SINT:
	case ResourceDataFormat::R16_SINT:
		ConstructInitialData<signed short>(resource, &tokens, warn_narrow);
		break;

	case ResourceDataFormat::R8G8B8A8_UNORM:
	case ResourceDataFormat::R8G8B8A8_UNORM_SRGB:
	case ResourceDataFormat::R8G8_UNORM:
	case ResourceDataFormat::R8_UNORM:
	case ResourceDataFormat::A8_UNORM:
	case ResourceDataFormat::R8G8_B8G8_UNORM:
	case ResourceDataFormat::G8R8_G8B8_UNORM:
	case ResourceDataFormat::B8G8R8A8_UNORM:
	case ResourceDataFormat::B8G8R8A8_UNORM_SRGB:
	// TODO: Not positive if I want to auto-expand the unused field to 0,
	// or parse it like the A8 versions. Putting off the decision:
	//	case ResourceDataFormat::B8G8R8X8_UNORM:
	//	case ResourceDataFormat::B8G8R8X8_UNORM_SRGB:
		ConstructInitialDataNorm(resource, &tokens, 1, false, warn_narrow);
		break;

	case ResourceDataFormat::R8G8B8A8_SNORM:
	case ResourceDataFormat::R8G8_SNORM:
	case ResourceDataFormat::R8_SNORM:
		ConstructInitialDataNorm(resource, &tokens, 1, true, warn_narrow);
		break;

	case ResourceDataFormat::R8G8B8A8_UINT:
	case ResourceDataFormat::R8G8_UINT:
	case ResourceDataFormat::R8_UINT:
		ConstructInitialData<unsigned char>(resource, &tokens, warn_narrow);
		break;

	case ResourceDataFormat::R8G8B8A8_SINT:
	case ResourceDataFormat::R8G8_SINT:
	case ResourceDataFormat::R8_SINT:
		ConstructInitialData<signed char>(resource, &tokens, warn_narrow);
		break;

	// TODO: case ResourceDataFormat::R1_UNORM:

	default:
		warn_narrow_value(L"Unsupported format ", token, L" for specifying initial data\n - [" + std::wstring(section) + L"]\n");
		return;
	}
}

}
