#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Commands/SectionGates.h"
#include "Graphics/DirectX11/globals.h"
#include "Core/Threading/BackgroundJobLog.h"
#include "Core/Threading/Threading.h"
#include "Platform/Windows/Os/System.h"
#include "Core/ResourceRegions.h"
#include "Core/Text.h"
#include <algorithm>
#include <atomic>
#include <new>
#include <vector>
#include "Core/Variables/Variables.h"
#include "Graphics/DirectX11/IniHandler.h"
#include "Graphics/DirectX11/D3D11Context.h"

CustomResource::CustomResource() :
	resource(nullptr),
	device(nullptr),
	view(nullptr),
	is_null(true),
	substantiated(false),
	bind_flags(static_cast<D3D11_BIND_FLAG>(0)),
	misc_flags(static_cast<D3D11_RESOURCE_MISC_FLAG>(0)),
	stride(0),
	offset(0),
	buf_size(0),
	format(DXGI_FORMAT_UNKNOWN),
	uav_counter(xxmi::UAV_COUNT_KEEP),
	source_stride(0),
	frame_no(0),
	copies_this_frame(0),
	pool(nullptr),
	pool_index(-2)
{}

CustomResource::~CustomResource()
{
	if (resource)
		resource->Release();
	if (view)
		view->Release();
}

bool CustomResource::AddFlags(D3D11_BIND_FLAG extra_bind_flags, D3D11_RESOURCE_MISC_FLAG extra_misc_flags, bool recursive)
{
	if (pool && recursive)
		return pool->PropagateFlags(extra_bind_flags, extra_misc_flags);

	xxmi::ResourceUsageFlags flags = UsageFlags();
	xxmi::ResourceUsageFlags extra;
	extra.bind = static_cast<CustomResourceBindFlags>(extra_bind_flags);
	extra.misc = static_cast<ResourceMiscFlags>(extra_misc_flags);

	const xxmi::UsageFlagsResult result = xxmi::MergeUsageFlags(flags, extra);

	bind_flags = static_cast<D3D11_BIND_FLAG>(flags.bind);
	misc_flags = static_cast<D3D11_RESOURCE_MISC_FLAG>(flags.misc);

	switch (result) {
	case xxmi::UsageFlagsResult::CONSTANT_BUFFER_ADDED_TO_OTHER_FLAGS:
		LogOverlayW(LOG_WARNING, L"Cannot add bind flag 'constant_buffer' to resource '%ls' because it has incompatible bind flags\n - [%ls]",
			name.c_str(), lookup_enum_bit_names(CustomResourceBindFlagNames, static_cast<CustomResourceBindFlags>(bind_flags)).c_str());
		return false;
	case xxmi::UsageFlagsResult::OTHER_FLAGS_ADDED_TO_CONSTANT_BUFFER:
		LogOverlayW(LOG_WARNING, L"Cannot add bind flags '%ls' to resource '%ls' because it has incompatible bind flag 'constant_buffer'",
			lookup_enum_bit_names(CustomResourceBindFlagNames, static_cast<CustomResourceBindFlags>(extra_bind_flags)).c_str(), name.c_str());
		return false;
	}

	return true;
}

xxmi::ResourceUsageFlags CustomResource::UsageFlags() const
{
	xxmi::ResourceUsageFlags flags;
	flags.bind = static_cast<CustomResourceBindFlags>(bind_flags);
	flags.misc = static_cast<ResourceMiscFlags>(misc_flags);

	return flags;
}

bool CustomResource::AddUsageFlags(const xxmi::ResourceUsageFlags &extra)
{
	return AddFlags(static_cast<D3D11_BIND_FLAG>(extra.bind), static_cast<D3D11_RESOURCE_MISC_FLAG>(extra.misc), true);
}

// Takes ownership of data. Must be allocated with malloc() and must not be freed by the caller.
void CustomResource::InitializeHandleInfo(void* data, size_t data_size)
{
	if (!data || !data_size)
		return;

	if (!handle_info)
		handle_info = std::make_unique<ResourceHandleInfo>();

	handle_info->SetDataCache(data, data_size);
}

static void WarnCacheViewOutside()
{
	static std::atomic<bool> warned{false};

	if (warned.exchange(true))
		return;

	LogOverlayW(LOG_WARNING, L"A Region or buffer offset reaches past the cached data of its source, so the hash region is cut to what is cached\n");
}

// Creates a view into cached CPU-side data of another resource.
// Shares ownership of the underlying buffer (no copying), only offset/size metadata changes.
// Enables GetRegionHash() on subregions of GPU-copy-like resources with minimal overhead.
// Without cached data the view is read back from the resource this one resolves to, starting at resolved_offset.
void CustomResource::SetHandleInfo(ID3D11Resource* source, size_t offset, size_t data_size, size_t resolved_offset)
{
	if (!source)
		return;

	{
		CriticalSectionGuard(&G->locks.mCriticalSection);

		const ResourceHandleInfo* src_handle_info = GetResourceHandleInfo(source);

		const bool has_snapshot = src_handle_info && src_handle_info->cached_data && src_handle_info->cached_data_size;
		const size_t source_size = has_snapshot ? src_handle_info->cached_data_size : DataCachedBufferSize(source);

		// A source that cannot be hashed must not leave the view of the previous one:
		if (!source_size) {
			if (handle_info)
				handle_info->ClearDataCache();
			return;
		}

		if (!handle_info)
			handle_info = std::make_unique<ResourceHandleInfo>();

		// The offset and size come from the script, so they are cut to what the source holds:
		xxmi::CacheCopyRange view;
		if (!xxmi::clamp_cache_view(source_size, offset, data_size, &view)) {
			handle_info->ClearDataCache();
			WarnCacheViewOutside();
			return;
		}
		if (data_size && view.size < data_size)
			WarnCacheViewOutside();

		if (!has_snapshot) {
			handle_info->InitializeDataCache(view.size, resolved_offset);
			return;
		}

		// Initialize cache view using the clamped size and an offset relative to the shared source cache.
		handle_info->InitializeDataCache(view.size, src_handle_info->cached_data_offset + view.offset);

		// Share ownership of the cached buffer to ensure it remains alive independently of the source. No data is copied.
		handle_info->cached_data = src_handle_info->cached_data;
	}
}

ResourceHandleInfo* CustomResource::GetHandleInfo() const
{
	// A view with a size and no data is one to read back:
	if (!handle_info || !handle_info->cached_data_size) {
		return nullptr;
	}

	return handle_info.get();
}

void CustomResource::Substantiate(ID3D11Device *mOrigDevice1,
		D3D11_BIND_FLAG bind_flags, D3D11_RESOURCE_MISC_FLAG misc_flags)
{
	const bool restore_create_mode = false;

	// We only allow a custom resource to be substantiated once.
	// Otherwise we could end up reloading it again if it is later set to null.
	// Also prevents us from endlessly retrying to load a custom resource from a file that doesn't exist:
	if (substantiated)
		return;

	// A background read is in flight: the resource stays unbound until its whole group has landed.
	if (file_requested) {
		FinishFileRead(mOrigDevice1);
		return;
	}

	// An asynchronous load is only substantiated once its read is consumed,
	// so file_requested, not this flag, tells that the read is already posted:
	const bool background_load = G->resources.async_resource_load && !ini_desc.filename.empty() && !resource && !view;
	if (!background_load)
		substantiated = true;

	// If this custom resource has already been set through other means we won't overwrite it:
	if (resource || view)
		return;

	Profiling::resources_created++;

	// Add any extra bind flags necessary for the current assignment. This covers many
	// (but not all) of the cases 3DMigoto cannot deduce earlier during parsing - it will cover custom resources copied by reference to other custom resources when the "this" resource target is assigned.
	// There are some complicated cases that could still need bind_flags to be manually specified - where multiple bind flags are required and cannot be deduced at parse time.
	this->bind_flags = static_cast<D3D11_BIND_FLAG>(this->bind_flags | bind_flags);
	this->misc_flags = static_cast<D3D11_RESOURCE_MISC_FLAG>(this->misc_flags | misc_flags);

	// If the resource section has enough information to create a resource we do,
	// so the first time it is loaded from.
	// The reason we do it this late is to make sure we know which device is actually being used to render the game - FC4 creates about a dozen devices with different parameters while probing the hardware before it settles on the one it will actually use.

	// File loads take the lock themselves, around resource creation only:
	// file I/O must never run while it is held.
	if (!ini_desc.filename.empty()) {
		if (background_load) {
			StartFileRead();
			return;
		}

		LoadFromFile(mOrigDevice1);
		return;
	}

	LockResourceCreationMode();

	switch (ini_desc.override_type) {
		case CustomResourceType::BUFFER:
		case CustomResourceType::STRUCTURED_BUFFER:
		case CustomResourceType::RAW_BUFFER:
			SubstantiateIniBuffer(mOrigDevice1);
			break;
		case CustomResourceType::TEXTURE1D:
			SubstantiateTexture1D(mOrigDevice1);
			break;
		case CustomResourceType::TEXTURE2D:
		case CustomResourceType::CUBE:
			SubstantiateTexture2D(mOrigDevice1);
			break;
		case CustomResourceType::TEXTURE3D:
			SubstantiateTexture3D(mOrigDevice1);
			break;
	}

	UnlockResourceCreationMode();
}

bool CustomResource::HasPNGsRGBChunk(const std::span<const uint8_t> data)
{
	static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
	static const size_t CHUNK_HEADER_SIZE = 8; // Length and type
	static const size_t CHUNK_CRC_SIZE = 4;
	size_t pos = sizeof(signature);

	if (data.size() < pos || memcmp(data.data(), signature, sizeof(signature)) != 0)
		return false; // Not a png

	// Chunk headers are checked against the end of the data, since the bytes may be a truncated file
	while (data.size() - pos >= CHUNK_HEADER_SIZE) {
		const uint8_t *chunk_size = &data[pos];
		const uint8_t *chunk_type = chunk_size + 4;
		const uint32_t chunk_size_int = (static_cast<uint32_t>(chunk_size[0]) << 24) |
								  (static_cast<uint32_t>(chunk_size[1]) << 16) |
								  (static_cast<uint32_t>(chunk_size[2]) << 8)  |
								  chunk_size[3];

		if (memcmp(chunk_type, "sRGB", 4) == 0) // sRGB found
			return true;

		if (memcmp(chunk_type, "IDAT", 4) == 0) // IDAT found
			break;
		pos += CHUNK_HEADER_SIZE;

		if (data.size() - pos < static_cast<uint64_t>(chunk_size_int) + CHUNK_CRC_SIZE)
			break;
		pos += chunk_size_int + CHUNK_CRC_SIZE;
	}

	return false;
}

DirectX::WIC_LOADER_FLAGS CustomResource::GetWICFlags(const std::span<const uint8_t> data)
{
	switch (ini_desc.override_color_space) {
		case CustomColorSpace::LINEAR:
		case CustomColorSpace::SRGB:
			return static_cast<DirectX::WIC_LOADER_FLAGS>(ini_desc.override_color_space);
		default:
			if (G->runtime.gForceDetectColorSpace && HasPNGsRGBChunk(data))
				return DirectX::WIC_LOADER_FLAGS::WIC_LOADER_FORCE_SRGB;
	}
	return DirectX::WIC_LOADER_FLAGS::WIC_LOADER_DEFAULT;
}

DirectX::DDS_LOADER_FLAGS CustomResource::GetDDSFlags() const
{
	switch (ini_desc.override_color_space) {
	case CustomColorSpace::LINEAR:
	case CustomColorSpace::SRGB:
		return static_cast<DirectX::DDS_LOADER_FLAGS>(ini_desc.override_color_space);
	default:
		return DirectX::DDS_LOADER_FLAGS::DDS_LOADER_DEFAULT;
	}
}

// open_failed tells a missing file from a failed read, which the buffer loaders word differently.
static HRESULT ReadFileToMemory(const wstring &filename, std::vector<uint8_t> &data, bool *open_failed = nullptr)
{
	LARGE_INTEGER size;
	DWORD read_size;
	HRESULT hr = S_OK;

	HANDLE f = CreateFile(filename.c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) {
		if (open_failed)
			*open_failed = true;
		return HRESULT_FROM_WIN32(GetLastError());
	}

	if (!GetFileSizeEx(f, &size))
		hr = HRESULT_FROM_WIN32(GetLastError());
	else if (size.QuadPart > MAXDWORD)
		hr = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);

	// A file this size can exceed the memory left, which would otherwise unwind through the caller.
	if (SUCCEEDED(hr)) {
		try {
			data.resize(static_cast<size_t>(size.QuadPart));
		} catch (const std::bad_alloc &) {
			hr = E_OUTOFMEMORY;
		}
	}

	if (SUCCEEDED(hr)) {
		if (!ReadFile(f, data.data(), static_cast<DWORD>(size.QuadPart), &read_size, 0))
			hr = HRESULT_FROM_WIN32(GetLastError());
		else if (read_size != size.QuadPart)
			hr = HRESULT_FROM_WIN32(ERROR_HANDLE_EOF);
	}

	CloseHandle(f);
	return hr;
}

// Reads the file first so that only resource creation runs under the lock.
// A caller that already has the bytes passes them as preread.
template <typename CreateFn>
static HRESULT CreateFromFileData(const wstring &filename, std::vector<uint8_t> *preread, const CreateFn create)
{
	std::vector<uint8_t> data;
	HRESULT hr = S_OK;

	if (preread)
		data = std::move(*preread);
	else
		hr = ReadFileToMemory(filename, data);
	if (FAILED(hr))
		return hr;

	LockResourceCreationMode();
	hr = create(data);
	UnlockResourceCreationMode();

	return hr;
}

void CustomResource::LoadFromFile(ID3D11Device *mOrigDevice1, std::vector<uint8_t> *preread)
{
	wstring ext;
	HRESULT hr;

	switch (ini_desc.override_type) {
		case CustomResourceType::BUFFER:
		case CustomResourceType::STRUCTURED_BUFFER:
		case CustomResourceType::RAW_BUFFER:
			return LoadBufferFromFile(mOrigDevice1);
	}

	// This code path doesn't get a chance to override the resource description,
	// since DirectXTK takes care of that, but we can pass in bind flags at least,
	// which is sometimes necessary in complex situations,
	// where 3DMigoto cannot automatically determine these or when manipulating driver heuristics:
	if (ini_desc.override_bind_flags != CustomResourceBindFlags::INVALID)
		bind_flags = static_cast<D3D11_BIND_FLAG>(ini_desc.override_bind_flags);

	if (ini_desc.override_misc_flags != ResourceMiscFlags::INVALID)
		misc_flags = static_cast<D3D11_RESOURCE_MISC_FLAG>(ini_desc.override_misc_flags);

	// XXX: We are not creating a view with DirecXTK because
	// 1) it assumes we want a shader resource view,
	//    which is an assumption that doesn't fit with the goal of this code to allow for arbitrary resource copying, and
	//
	// 2) we currently won't use the view in a source custom resource,
	//    even if we are referencing it into a compatible slot. We might improve this, and if we do,
	//    I don't want any surprises caused by a view of the wrong type we happen to have created here and forgotten about.
	// If we do start using the source custom resource's view, we could do something smart here,
	// like only using it if the bind_flags indicate it will be used as a shader resource.

	// Needs to be called at some point before CreateXXXTextureFromFile:
	EnsureCOM();

	// All file I/O happens before the lock.
	ext = wstring(xxmi::file_extension(ini_desc.filename));

	if (!_wcsicmp(ext.c_str(), L".dds")) {
		LogInfoW(L"Loading custom resource %s as DDS, bind_flags=0x%03x\n", ini_desc.filename.c_str(), bind_flags);
		hr = CreateFromFileData(ini_desc.filename, preread, [&](std::vector<uint8_t> &data) {
			return DirectX::CreateDDSTextureFromMemoryEx(mOrigDevice1,
					data.data(), data.size(), 0,
					D3D11_USAGE_DEFAULT, bind_flags, 0, misc_flags,
					GetDDSFlags(), &resource, nullptr, nullptr);
		});
	} else {
		LogInfoW(L"Loading custom resource %s as WIC, bind_flags=0x%03x\n", ini_desc.filename.c_str(), bind_flags);
		hr = CreateFromFileData(ini_desc.filename, preread, [&](std::vector<uint8_t> &data) {
			return DirectX::CreateWICTextureFromMemoryEx(mOrigDevice1,
					data.data(), data.size(), 0,
					D3D11_USAGE_DEFAULT, bind_flags, 0, misc_flags,
					GetWICFlags(data), &resource, nullptr);
		});
	}

	if (SUCCEEDED(hr)) {
		device = mOrigDevice1;
		is_null = false;
		// TODO:
		// format = ...
	} else
		LogOverlayW(LOG_WARNING, L"Failed to load custom texture resource %ls: %ls\n - [%ls]\n",
				ini_desc.filename.c_str(), DescribeHresult(hr).c_str(), name.c_str());
}

// Any epoch will do: a reload drops the group instead of invalidating it.
static const uint64_t FILE_READ_EPOCH = 0;

// Captures the group, never a resource, which a reload may free first.
static void read_group_member(const std::shared_ptr<CustomResourceFileGroup> &group, const size_t member)
{
	LoadedResourceFile file;

	// An escaped exception still completes the member, as a failed read, or its whole group would stay pending for good.
	// It then goes on to the worker's error logger:
	try {
		file.hr = ReadFileToMemory(group->filenames[member], file.data, &file.open_failed);
	} catch (...) {
		group->reads.Complete(member, FILE_READ_EPOCH, LoadedResourceFile());
		throw;
	}

	group->reads.Complete(member, FILE_READ_EPOCH, std::move(file));
}

static void post_group_reads(const std::shared_ptr<CustomResourceFileGroup> &group)
{
	install_background_job_error_logger();

	for (size_t member = 0; member < group->filenames.size(); member++)
		xxmi::core::background_worker().Post([group, member] { read_group_member(group, member); });
}

void group_custom_resource_reads(const std::vector<CustomResource*> &members)
{
	std::vector<wstring> names;

	for (const CustomResource *member : members)
		names.push_back(member->ini_desc.filename);

	const auto group = std::make_shared<CustomResourceFileGroup>(std::move(names));
	for (size_t i = 0; i < members.size(); i++) {
		members[i]->file_group = group;
		members[i]->file_group_index = i;
	}
}

// Starts the file's read and applies it within the frame budget, as a first use would.
// A finished read counts, whether or not it produced a resource: a missing file must not hold anything back.
bool CustomResource::AdvanceFileLoad(ID3D11Device *mOrigDevice1, const D3D11_BIND_FLAG bind_flags, const D3D11_RESOURCE_MISC_FLAG misc_flags)
{
	if (ini_desc.filename.empty())
		return true;

	Substantiate(mOrigDevice1, bind_flags, misc_flags);
	return substantiated;
}

void CustomResource::StartFileRead()
{
	LogInfoW(L"Reading custom resource %s in the background\n", ini_desc.filename.c_str());

	// Not part of a mod's group (a pool element, or reset since): reads alone.
	if (!file_group)
		group_custom_resource_reads({this});

	file_requested = true;

	// The first member to ask reads for all of them, so the group lands in one go:
	if (file_group->reads.TryStart())
		post_group_reads(file_group);
}

static bool is_buffer_type(const CustomResourceType type)
{
	return type == CustomResourceType::BUFFER
		|| type == CustomResourceType::STRUCTURED_BUFFER
		|| type == CustomResourceType::RAW_BUFFER;
}

bool CustomResource::IsBuffer() const
{
	return is_buffer_type(ini_desc.override_type);
}

// Same warnings as the synchronous loaders give for a file that could not be read.
static void report_file_read_failure(const CustomResourceType type, const wstring &filename, const wstring &name, const LoadedResourceFile &file)
{
	if (!is_buffer_type(type))
		LogOverlayW(LOG_WARNING, L"Failed to load custom texture resource %ls: %ls\n - [%ls]\n",
				filename.c_str(), DescribeHresult(file.hr).c_str(), name.c_str());
	else if (file.open_failed)
		LogOverlayW(LOG_WARNING, L"Failed to load custom buffer resource %ls: %ls\n - [%ls]\n",
				filename.c_str(), DescribeHresult(file.hr).c_str(), name.c_str());
	else
		LogOverlayW(LOG_WARNING, L"Error reading custom buffer from file %ls\n", filename.c_str());
}

// The creation tail of both buffer loaders: the lock, the buffer and the size it was created with.
void CustomResource::SubstantiateLoadedBuffer(ID3D11Device *mOrigDevice1, const void *buf, const DWORD size)
{
	LockResourceCreationMode();
	SubstantiateBuffer(mOrigDevice1, buf, size);
	UnlockResourceCreationMode();

	buf_size = static_cast<UINT>(size);
}

void CustomResource::CreateBufferFromData(ID3D11Device *mOrigDevice1, const std::vector<uint8_t> &data)
{
	SubstantiateLoadedBuffer(mOrigDevice1, data.data(), static_cast<DWORD>(data.size()));
}

void CustomResource::LoadBufferFromFile(ID3D11Device *mOrigDevice1)
{
	LoadedResourceFile file;

	file.hr = ReadFileToMemory(ini_desc.filename, file.data, &file.open_failed);
	if (FAILED(file.hr)) {
		report_file_read_failure(ini_desc.override_type, ini_desc.filename, name, file);
		return;
	}

	CreateBufferFromData(mOrigDevice1, file.data);

	// TODO: Research for possible usefulness of RAM caching of loaded files.
	//if(G->resources.track_region_hashes)
	//	InitializeHandleInfo(buf, buf_size);
}

// Creates the resource from the bytes once the worker has read them.
// The creation is the synchronous path's, on this thread and under its lock.
void CustomResource::FinishFileRead(ID3D11Device *mOrigDevice1)
{
	LoadedResourceFile file;
	auto &reads = file_group->reads;

	// A finished group over the frame budget stays unloaded like one still reading.
	// Once its first member is let through the rest follow, so the group still appears together.
	if (!reads.AllComplete() || !G->async_apply_budget.begin(reads.Admission()))
		return;

	if (reads.Take(file_group_index, FILE_READ_EPOCH, &file) == CustomResourceFileReads::TakeStatus::PENDING)
		return;
	file_group.reset();
	file_requested = false;

	substantiated = true;

	// Set through other means while the read was running:
	if (resource || view)
		return;

	if (FAILED(file.hr)) {
		report_file_read_failure(ini_desc.override_type, ini_desc.filename, name, file);
		return;
	}

	if (is_buffer_type(ini_desc.override_type))
		CreateBufferFromData(mOrigDevice1, file.data);
	else
		LoadFromFile(mOrigDevice1, &file.data);
}

static const wchar_t *const buffer_keys = L"type, format, stride, byte_width, array, bind_flags, misc_flags";
static const wchar_t *const texture1d_keys = L"format, width, width_multiply, mips, array, bind_flags, misc_flags";
static const wchar_t *const texture2d_keys = L"format, width, height, width_multiply, height_multiply, mips, array, msaa, msaa_quality, bind_flags, misc_flags";
static const wchar_t *const texture3d_keys = L"format, width, height, depth, width_multiply, height_multiply, mips, bind_flags, misc_flags";

// E_INVALIDARG says nothing about which setting the GPU rejected,
// so point the mod author at the keys that shape this resource type.
static void log_substantiate_failure(const wchar_t *type, const wchar_t *name, const HRESULT hr, const wchar_t *keys)
{
	std::wstring text = DescribeHresult(hr);

	if (hr == E_INVALIDARG)
		text += std::wstring(L"\n - check these keys in the section: ") + keys;

	LogOverlayW(LOG_NOTICE, L"Failed to substantiate custom %ls [%ls]: %ls\n", type, name, text.c_str());
}

// The optional initial data fills the buffer.
// It is used even when none was specified, so that the buffer is initialised with zeroes for safety.
void CustomResource::SubstantiateIniBuffer(ID3D11Device *mOrigDevice1)
{
	const auto &initial_data = ini_desc.initial_data;

	if (!initial_data)
		return SubstantiateBuffer(mOrigDevice1, nullptr, 0);

	SubstantiateBuffer(mOrigDevice1, initial_data->data(), static_cast<DWORD>(initial_data->size()));
}

void CustomResource::SubstantiateBuffer(ID3D11Device *mOrigDevice1, const void *buf, DWORD size)
{
	D3D11_SUBRESOURCE_DATA data = {0}, *pInitialData = nullptr;
	ID3D11Buffer *buffer;
	D3D11_BUFFER_DESC desc;
	std::vector<unsigned char> padded;
	HRESULT hr;

	memset(&desc, 0, sizeof(desc));
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = bind_flags;
	desc.MiscFlags = misc_flags;

	// Allow the buffer size to be set from the file / initial data size,
	// but it can be overridden if specified explicitly. If it's a structured buffer,
	// we assume just a single structure by default, but again this can be overridden.
	// The reason for doing this here, and not in OverrideBufferDesc,
	// is that this only applies if we are substantiating the resource from scratch, not when copying a resource.
	if (size) {
		desc.ByteWidth = size;

		if (ini_desc.override_type == CustomResourceType::STRUCTURED_BUFFER)
			desc.StructureByteStride = size;
	}

	OverrideBufferDesc(&desc);

	if (desc.ByteWidth > 0) {
		// Fill in size from the file/initial data, allowing for an override to make it larger or smaller,
		// which pads a private copy: buf may be shared with other resources.
		if (desc.ByteWidth > size) {
			padded = xxmi::pad_buffer_data(buf, size, desc.ByteWidth);
			buf = padded.data();
		}

		data.pSysMem = buf;
		pInitialData = &data;
	}

	hr = mOrigDevice1->CreateBuffer(&desc, pInitialData, &buffer);

	if (SUCCEEDED(hr)) {
		LogInfo("Substantiated custom %S [%S], bind_flags=0x%03x\n",
				lookup_enum_name(CustomResourceTypeNames, ini_desc.override_type), name.c_str(), desc.BindFlags);
		LogDebugResourceDesc(&desc);
		resource = static_cast<ID3D11Resource*>(buffer);
		device = mOrigDevice1;
		is_null = false;
		OverrideOutOfBandInfo(&format, &stride);
	} else {
		log_substantiate_failure(lookup_enum_name(CustomResourceTypeNames, ini_desc.override_type), name.c_str(), hr, buffer_keys);
		LogResourceDesc(&desc);
	}
}

void CustomResource::SubstantiateTexture1D(ID3D11Device *mOrigDevice1)
{
	ID3D11Texture1D *tex1d;
	D3D11_TEXTURE1D_DESC desc;
	HRESULT hr;

	memset(&desc, 0, sizeof(desc));
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = bind_flags;
	desc.MiscFlags = misc_flags;
	desc.ArraySize = 1;
	OverrideTexDesc(&desc);

	hr = mOrigDevice1->CreateTexture1D(&desc, nullptr, &tex1d);

	if (SUCCEEDED(hr)) {
		LogInfo("Substantiated custom %S [%S], bind_flags=0x%03x\n",
				lookup_enum_name(CustomResourceTypeNames, ini_desc.override_type), name.c_str(), desc.BindFlags);
		LogDebugResourceDesc(&desc);
		resource = static_cast<ID3D11Resource*>(tex1d);
		device = mOrigDevice1;
		is_null = false;
	} else {
		log_substantiate_failure(lookup_enum_name(CustomResourceTypeNames, ini_desc.override_type), name.c_str(), hr, texture1d_keys);
		LogResourceDesc(&desc);
	}
}

void CustomResource::SubstantiateTexture2D(ID3D11Device *mOrigDevice1)
{
	ID3D11Texture2D *tex2d;
	D3D11_TEXTURE2D_DESC desc;
	HRESULT hr;

	memset(&desc, 0, sizeof(desc));
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = bind_flags;
	desc.MiscFlags = misc_flags;
	desc.ArraySize = ini_desc.override_type == CustomResourceType::CUBE ? 6 : 1;
	desc.SampleDesc.Count = 1;
	OverrideTexDesc(&desc);

	hr = mOrigDevice1->CreateTexture2D(&desc, nullptr, &tex2d);

	if (SUCCEEDED(hr)) {
		LogInfo("Substantiated custom %S [%S], bind_flags=0x%03x\n",
				lookup_enum_name(CustomResourceTypeNames, ini_desc.override_type), name.c_str(), desc.BindFlags);
		LogDebugResourceDesc(&desc);
		resource = static_cast<ID3D11Resource*>(tex2d);
		device = mOrigDevice1;
		is_null = false;
	} else {
		log_substantiate_failure(lookup_enum_name(CustomResourceTypeNames, ini_desc.override_type), name.c_str(), hr, texture2d_keys);
		LogResourceDesc(&desc);
	}
}

void CustomResource::SubstantiateTexture3D(ID3D11Device *mOrigDevice1)
{
	ID3D11Texture3D *tex3d;
	D3D11_TEXTURE3D_DESC desc;
	HRESULT hr;

	memset(&desc, 0, sizeof(desc));
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = bind_flags;
	desc.MiscFlags = misc_flags;
	OverrideTexDesc(&desc);

	hr = mOrigDevice1->CreateTexture3D(&desc, nullptr, &tex3d);

	if (SUCCEEDED(hr)) {
		LogInfo("Substantiated custom %S [%S], bind_flags=0x%03x\n",
				lookup_enum_name(CustomResourceTypeNames, ini_desc.override_type), name.c_str(), desc.BindFlags);
		LogDebugResourceDesc(&desc);
		resource = static_cast<ID3D11Resource*>(tex3d);
		device = mOrigDevice1;
		is_null = false;
	} else {
		log_substantiate_failure(lookup_enum_name(CustomResourceTypeNames, ini_desc.override_type), name.c_str(), hr, texture3d_keys);
		LogResourceDesc(&desc);
	}
}

void CustomResource::OverrideBufferDesc(D3D11_BUFFER_DESC *desc) const
{
	if (ini_desc.override_stride != -1)
		desc->StructureByteStride = ini_desc.override_stride;
	else if (OverrideFormat() != static_cast<DXGI_FORMAT>(-1) && OverrideFormat() != DXGI_FORMAT_UNKNOWN)
		desc->StructureByteStride = dxgi_format_size(OverrideFormat());

	if (ini_desc.override_byte_width != -1)
		desc->ByteWidth = ini_desc.override_byte_width;
	else if (ini_desc.override_array != -1)
		desc->ByteWidth = desc->StructureByteStride * ini_desc.override_array;

	if (ini_desc.override_bind_flags != CustomResourceBindFlags::INVALID)
		desc->BindFlags = static_cast<D3D11_BIND_FLAG>(ini_desc.override_bind_flags);
	const bool explicit_misc_flags = ini_desc.override_misc_flags != ResourceMiscFlags::INVALID;
	if (explicit_misc_flags)
		desc->MiscFlags = static_cast<D3D11_RESOURCE_MISC_FLAG>(ini_desc.override_misc_flags);

	// The type adds its flag, but an explicit misc_flags wins where D3D11 refuses the two together:
	switch (ini_desc.override_type) {
		case CustomResourceType::STRUCTURED_BUFFER:
			if (!explicit_misc_flags || xxmi::CanBeStructuredBuffer(desc->MiscFlags, desc->BindFlags, desc->ByteWidth, desc->StructureByteStride))
				desc->MiscFlags |= D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			break;
		case CustomResourceType::RAW_BUFFER:
			if (!explicit_misc_flags || xxmi::CanAllowRawViews(desc->MiscFlags, desc->BindFlags))
				desc->MiscFlags |= D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
			break;
	}
}

void CustomResource::OverrideTexDesc(D3D11_TEXTURE1D_DESC *desc) const
{
	if (ini_desc.override_width != -1)
		desc->Width = ini_desc.override_width;
	if (ini_desc.override_mips != -1)
		desc->MipLevels = ini_desc.override_mips;
	if (ini_desc.override_array != -1)
		desc->ArraySize = ini_desc.override_array;
	if (OverrideFormat() != static_cast<DXGI_FORMAT>(-1))
		desc->Format = OverrideFormat();

	desc->Width = static_cast<UINT>(desc->Width * ini_desc.width_multiply);

	if (ini_desc.override_bind_flags != CustomResourceBindFlags::INVALID)
		desc->BindFlags = static_cast<D3D11_BIND_FLAG>(ini_desc.override_bind_flags);
	if (ini_desc.override_misc_flags != ResourceMiscFlags::INVALID)
		desc->MiscFlags = static_cast<D3D11_RESOURCE_MISC_FLAG>(ini_desc.override_misc_flags);
}

void CustomResource::OverrideTexDesc(D3D11_TEXTURE2D_DESC *desc) const
{
	if (ini_desc.override_width != -1)
		desc->Width = ini_desc.override_width;
	if (ini_desc.override_height != -1)
		desc->Height = ini_desc.override_height;
	if (ini_desc.override_mips != -1)
		desc->MipLevels = ini_desc.override_mips;
	if (OverrideFormat() != static_cast<DXGI_FORMAT>(-1))
		desc->Format = OverrideFormat();
	if (ini_desc.override_array != -1)
		desc->ArraySize = ini_desc.override_array;
	if (ini_desc.override_msaa != -1)
		desc->SampleDesc.Count = ini_desc.override_msaa;
	if (ini_desc.override_msaa_quality != -1)
		desc->SampleDesc.Quality = ini_desc.override_msaa_quality;

	if (ini_desc.override_type == CustomResourceType::CUBE && ini_desc.override_array != -1)
		desc->ArraySize = ini_desc.override_array * 6;

	desc->Width = static_cast<UINT>(desc->Width * ini_desc.width_multiply);
	desc->Height = static_cast<UINT>(desc->Height * ini_desc.height_multiply);

	if (ini_desc.override_bind_flags != CustomResourceBindFlags::INVALID)
		desc->BindFlags = static_cast<D3D11_BIND_FLAG>(ini_desc.override_bind_flags);
	const bool explicit_misc_flags = ini_desc.override_misc_flags != ResourceMiscFlags::INVALID;
	if (explicit_misc_flags)
		desc->MiscFlags = static_cast<D3D11_RESOURCE_MISC_FLAG>(ini_desc.override_misc_flags);

	// As for buffers, an explicit misc_flags wins where the texture cannot be a cube:
	if (ini_desc.override_type == CustomResourceType::CUBE
		&& (!explicit_misc_flags || xxmi::CanBeCube(desc->Width, desc->Height, desc->ArraySize, desc->SampleDesc.Count)))
		desc->MiscFlags |= D3D11_RESOURCE_MISC_TEXTURECUBE;
}

void CustomResource::OverrideTexDesc(D3D11_TEXTURE3D_DESC *desc) const
{
	if (ini_desc.override_width != -1)
		desc->Width = ini_desc.override_width;
	if (ini_desc.override_height != -1)
		desc->Height = ini_desc.override_height;
	if (ini_desc.override_depth != -1)
		desc->Depth = ini_desc.override_depth;
	if (ini_desc.override_mips != -1)
		desc->MipLevels = ini_desc.override_mips;
	if (OverrideFormat() != static_cast<DXGI_FORMAT>(-1))
		desc->Format = OverrideFormat();

	desc->Width = static_cast<UINT>(desc->Width * ini_desc.width_multiply);
	desc->Height = static_cast<UINT>(desc->Height * ini_desc.height_multiply);

	if (ini_desc.override_bind_flags != CustomResourceBindFlags::INVALID)
		desc->BindFlags = static_cast<D3D11_BIND_FLAG>(ini_desc.override_bind_flags);
	if (ini_desc.override_misc_flags != ResourceMiscFlags::INVALID)
		desc->MiscFlags = static_cast<D3D11_RESOURCE_MISC_FLAG>(ini_desc.override_misc_flags);
}

void CustomResource::OverrideOutOfBandInfo(DXGI_FORMAT *format, UINT *stride) const
{
	if (OverrideFormat() != static_cast<DXGI_FORMAT>(-1))
		*format = OverrideFormat();
	if (ini_desc.override_stride != -1)
		*stride = ini_desc.override_stride;
}

void CustomResource::ResetRuntimeState()
{
	if (resource) {
		resource->Release();
		resource = nullptr;
	}

	if (view) {
		view->Release();
		view = nullptr;
	}

	device = nullptr;

	// An unfinished read must not land in the reset resource:
	file_group.reset();
	file_requested = false;

	is_null = false;
	substantiated = false;

	BumpLoadGateGeneration();

	copies_this_frame = 0;
	frame_no = 0;
}

void CustomResource::CopyMetadataFrom(const CustomResource& src)
{
	ini_desc = src.ini_desc;

	bind_flags = src.bind_flags;
	misc_flags = src.misc_flags;
	uav_counter = src.uav_counter;
}

// Returns 1 for definite dsv formats
//
// Returns 2 for typeless variants of dsv formats (have a stencil buffer)
//
// Returns -1 for possible typecast depth formats, but with no stencil buffer they may not be
static int is_dsv_format(DXGI_FORMAT fmt)
{
	switch(fmt)
	{
		case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
		case DXGI_FORMAT_D32_FLOAT:
		case DXGI_FORMAT_D24_UNORM_S8_UINT:
		case DXGI_FORMAT_D16_UNORM:
			return 1;
		case DXGI_FORMAT_R32G8X24_TYPELESS:
		case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
		case DXGI_FORMAT_X32_TYPELESS_G8X24_UINT:
		case DXGI_FORMAT_R24G8_TYPELESS:
		case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
		case DXGI_FORMAT_X24_TYPELESS_G8_UINT:
			return 2;
		case DXGI_FORMAT_R32_TYPELESS:
		case DXGI_FORMAT_R32_FLOAT:
		case DXGI_FORMAT_R16_TYPELESS:
		case DXGI_FORMAT_R16_UNORM:
			return -1;
		default:
			return 0;
	}
}

// Transfer a resource from one device to another.
// First came across this possibility in DOAXVV,
// where showing the news creates a new temporary device & context,
// and due to another bug [Constants] would be re-run,
// which allowed certain mods to copy one resource to another crashing the game.
// For that game we want to disallow re-running [Constants],
// but the possibility of running into more of these issues remains,
// particularly given that many games tend to create & destroy devices on startup,
// where we would actually prefer the final device to own resources
// (in contrast to DOAXVV where we want the first device to remain the owner).
// This attempts to transfer resources between devices on demand,
// so that whichever device is currently in use will own the resources,
// however this is very slow and if it ever crops up in a fast path we'd need to look for ways to avoid this.
//
// This does not handle all edge cases (depth buffers,
// dynamic destinations and MSAA are not supported by UpdateSubresource),
// and knowing DirectX there will probably be more undocumented surprise combinations that don't work either.
//
// TODO: Refactor this - the four cases are very similar with some differences
//
static ID3D11Resource * inter_device_resource_transfer(ID3D11Device *dst_dev, ID3D11DeviceContext *dst_ctx, ID3D11Resource *src_res, const wstring *name)
{
	ID3D11Device *src_dev = nullptr;
	ID3D11DeviceContext *src_ctx = nullptr;
	ID3D11Resource *stg_res = nullptr;
	const ID3D11Resource *dtg_res = nullptr;
	ID3D11Resource *dst_res = nullptr;
	D3D11_RESOURCE_DIMENSION dimension;
	D3D11_MAPPED_SUBRESOURCE src_map;
	UINT item, level, index;
	const char *reason = "";

	Profiling::inter_device_copies++;

	// Not really anything sensible we can do with the resource creation mode in the general case here as yet - if we copy via the CPU we will lose the 2nd perspective,
	// but we have no way to even know if one even exists.
	// Tbh we might be better off just trying to avoid getting down this code path - maybe just discarding resources for re-substantiation and re-running Contants will be sufficient in most cases
	LockResourceCreationMode();

	src_res->GetDevice(&src_dev);
	reason = "Source device unavailable\n";
	if (!src_dev)
		goto err;

	src_dev->GetImmediateContext(&src_ctx);
	reason = "Source context unavailable\n";
	if (!src_ctx)
		goto err;

	src_res->GetType(&dimension);
	switch (dimension) {
		case D3D11_RESOURCE_DIMENSION_BUFFER:
		{
			ID3D11Buffer *buf = static_cast<ID3D11Buffer*>(src_res);
			D3D11_BUFFER_DESC buf_desc;
			buf->GetDesc(&buf_desc);

			reason = "Dynamic Buffers unsupported\n";
			if (buf_desc.Usage == D3D11_USAGE_DYNAMIC)
				goto err;
			if (buf_desc.Usage == D3D11_USAGE_IMMUTABLE)
				buf_desc.Usage = D3D11_USAGE_DEFAULT;

			dst_dev->CreateBuffer(&buf_desc, nullptr, reinterpret_cast<ID3D11Buffer**>(&dst_res));
			if (!dst_res) {
				reason = "Error creating final destination Buffer\n";
				LogResourceDesc(&buf_desc);
				goto err;
			}

			buf_desc.Usage = D3D11_USAGE_STAGING;
			buf_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			buf_desc.BindFlags = 0;
			src_dev->CreateBuffer(&buf_desc, nullptr, reinterpret_cast<ID3D11Buffer**>(&stg_res));
			if (!stg_res) {
				reason = "Error creating source staging Buffer\n";
				LogResourceDesc(&buf_desc);
				goto err;
			}
			src_ctx->CopyResource(stg_res, src_res);

			// Buffers only have a single subresource:
			index = 0;
			reason = "Error mapping source staging Buffer\n";
			if (FAILED(src_ctx->Map(stg_res, index, D3D11_MAP_READ, 0, &src_map)))
				goto err;
			dst_ctx->UpdateSubresource(dst_res, index, nullptr, src_map.pData, src_map.RowPitch, src_map.DepthPitch);
			src_ctx->Unmap(stg_res, index);
			break;
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
		{
			ID3D11Texture1D *tex1d = static_cast<ID3D11Texture1D*>(src_res);
			D3D11_TEXTURE1D_DESC tex1d_desc;
			tex1d->GetDesc(&tex1d_desc);

			reason = "Dynamic Texture1Ds unsupported\n";
			if (tex1d_desc.Usage == D3D11_USAGE_DYNAMIC)
				goto err;
			if (tex1d_desc.Usage == D3D11_USAGE_IMMUTABLE)
				tex1d_desc.Usage = D3D11_USAGE_DEFAULT;

			// It's not clear to me from the UpdateSubresource documentation if the reason depth/stencil buffers aren't supported is down to the bind flags,
			// or the format... For now, erring on the side of throwing an error either way,
			// but trying to continue if it is just the format
			if ((tex1d_desc.BindFlags & D3D11_BIND_DEPTH_STENCIL)) {
				reason = "depth/stencil buffers unsupported";
				goto err;
			}
			if (is_dsv_format(tex1d_desc.Format) > 0) {
				LogOverlayW(LOG_NOTICE, L"Inter-device transfer of [%ls] with depth/stencil format %S may or may not work. Please report success/failure.\n",
						name->c_str(), TexFormatStr(tex1d_desc.Format));
			}

			dst_dev->CreateTexture1D(&tex1d_desc, nullptr, reinterpret_cast<ID3D11Texture1D**>(&dst_res));
			if (!dst_res) {
				reason = "Error creating final destination Texture1D\n";
				LogResourceDesc(&tex1d_desc);
				goto err;
			}

			tex1d_desc.Usage = D3D11_USAGE_STAGING;
			tex1d_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			tex1d_desc.BindFlags = 0;
			tex1d_desc.MiscFlags &= ~D3D11_RESOURCE_MISC_GENERATE_MIPS;
			src_dev->CreateTexture1D(&tex1d_desc, nullptr, reinterpret_cast<ID3D11Texture1D**>(&stg_res));
			if (!stg_res) {
				reason = "Error creating staging Texture1D\n";
				LogResourceDesc(&tex1d_desc);
				goto err;
			}
			src_ctx->CopyResource(stg_res, src_res);

			for (item = 0; item < tex1d_desc.ArraySize; item++) {
				for (level = 0; level < tex1d_desc.MipLevels; level++) {
					index = D3D11CalcSubresource(level, item, std::max(tex1d_desc.MipLevels, 1u));
					reason = "Error mapping source staging Texture1D\n";
					if (FAILED(src_ctx->Map(stg_res, index, D3D11_MAP_READ, 0, &src_map)))
						goto err;
					dst_ctx->UpdateSubresource(dst_res, index, nullptr, src_map.pData, src_map.RowPitch, src_map.DepthPitch);
					src_ctx->Unmap(stg_res, index);
				}
			}
			break;
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
		{
			ID3D11Texture2D *tex2d = static_cast<ID3D11Texture2D*>(src_res);
			D3D11_TEXTURE2D_DESC tex2d_desc;
			tex2d->GetDesc(&tex2d_desc);

			reason = "Dynamic Texture2Ds unsupported\n";
			if (tex2d_desc.Usage == D3D11_USAGE_DYNAMIC)
				goto err;
			if (tex2d_desc.Usage == D3D11_USAGE_IMMUTABLE)
				tex2d_desc.Usage = D3D11_USAGE_DEFAULT;

			if (tex2d_desc.SampleDesc.Count > 1) {
				// Not sure how to handle this one - I'd be surprised if it works for map/unmap and while we can resolve MSAA
				// (for supported formats) on the source device,
				// what do we do to restore the lost samples on the destination?
				reason = "MSAA resources unsupported";
				goto err;
			}

			// It's not clear to me from the UpdateSubresource documentation if the reason depth/stencil buffers aren't supported is down to the bind flags,
			// or the format... For now, erring on the side of throwing an error either way,
			// but trying to continue if it is just the format
			if ((tex2d_desc.BindFlags & D3D11_BIND_DEPTH_STENCIL)) {
				reason = "depth/stencil buffers unsupported";
				goto err;
			}
			if (is_dsv_format(tex2d_desc.Format) > 0) {
				LogOverlayW(LOG_NOTICE, L"Inter-device transfer of [%ls] with depth/stencil format %S may or may not work. Please report success/failure.\n",
						name->c_str(), TexFormatStr(tex2d_desc.Format));
			}

			dst_dev->CreateTexture2D(&tex2d_desc, nullptr, reinterpret_cast<ID3D11Texture2D**>(&dst_res));
			if (!dst_res) {
				reason = "Error creating final destination Texture2D\n";
				LogResourceDesc(&tex2d_desc);
				goto err;
			}

			tex2d_desc.Usage = D3D11_USAGE_STAGING;
			tex2d_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			tex2d_desc.BindFlags = 0;
			tex2d_desc.MiscFlags &= ~D3D11_RESOURCE_MISC_GENERATE_MIPS;
			src_dev->CreateTexture2D(&tex2d_desc, nullptr, reinterpret_cast<ID3D11Texture2D**>(&stg_res));
			if (!stg_res) {
				reason = "Error creating staging Texture2D\n";
				LogResourceDesc(&tex2d_desc);
				goto err;
			}
			src_ctx->CopyResource(stg_res, src_res);

			for (item = 0; item < tex2d_desc.ArraySize; item++) {
				for (level = 0; level < tex2d_desc.MipLevels; level++) {
					index = D3D11CalcSubresource(level, item, std::max(tex2d_desc.MipLevels, 1u));
					reason = "Error mapping source staging Texture2D\n";
					if (FAILED(src_ctx->Map(stg_res, index, D3D11_MAP_READ, 0, &src_map)))
						goto err;
					dst_ctx->UpdateSubresource(dst_res, index, nullptr, src_map.pData, src_map.RowPitch, src_map.DepthPitch);
					src_ctx->Unmap(stg_res, index);
				}
			}
			break;
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
		{
			ID3D11Texture3D *tex3d = static_cast<ID3D11Texture3D*>(src_res);
			D3D11_TEXTURE3D_DESC tex3d_desc;
			tex3d->GetDesc(&tex3d_desc);

			reason = "Dynamic Texture3Ds unsupported\n";
			if (tex3d_desc.Usage == D3D11_USAGE_DYNAMIC)
				goto err;
			if (tex3d_desc.Usage == D3D11_USAGE_IMMUTABLE)
				tex3d_desc.Usage = D3D11_USAGE_DEFAULT;

			dst_dev->CreateTexture3D(&tex3d_desc, nullptr, reinterpret_cast<ID3D11Texture3D**>(&dst_res));
			if (!dst_res) {
				reason = "Error creating final destination Texture3D\n";
				LogResourceDesc(&tex3d_desc);
				goto err;
			}

			tex3d_desc.Usage = D3D11_USAGE_STAGING;
			tex3d_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			tex3d_desc.BindFlags = 0;
			tex3d_desc.MiscFlags &= ~D3D11_RESOURCE_MISC_GENERATE_MIPS;
			src_dev->CreateTexture3D(&tex3d_desc, nullptr, reinterpret_cast<ID3D11Texture3D**>(&stg_res));
			if (!stg_res) {
				reason = "Error creating staging Texture3D\n";
				LogResourceDesc(&tex3d_desc);
				goto err;
			}
			src_ctx->CopyResource(stg_res, src_res);

			for (level = 0; level < tex3d_desc.MipLevels; level++) {
				// 3D Textures cannot be arrays, so only mip-map level counts for subresource index:
				index = level;
				reason = "Error mapping source staging Texture3D\n";
				if (FAILED(src_ctx->Map(stg_res, index, D3D11_MAP_READ, 0, &src_map)))
					goto err;
				dst_ctx->UpdateSubresource(dst_res, index, nullptr, src_map.pData, src_map.RowPitch, src_map.DepthPitch);
				src_ctx->Unmap(stg_res, index);
			}
			break;
		}
		default:
			reason = "Unknown dimension\n";
			goto err;
	}

out:
	if (stg_res)
		stg_res->Release();
	if (src_ctx)
		src_ctx->Release();
	if (src_dev)
		src_dev->Release();
	UnlockResourceCreationMode();
	return dst_res;

err:
	LogOverlay(LOG_DIRE, "Inter-device transfer of [%S] failed: %s\n", name->c_str(), reason);
	if (dst_res)
		dst_res->Release();
	dst_res = nullptr;
	goto out;
}

void CustomResource::expire(ID3D11Device *mOrigDevice1, ID3D11DeviceContext *mOrigContext1)
{
	ID3D11Resource *new_resource = nullptr;

	if (!resource || is_null)
		return;

	// Check for device mismatches and handle via expiring cached resources,
	// flagging for re-substantiation and/or performing inter-device transfers if necessary.
	// We cache the device rather than querying it from the resource via GetDevice(),
	// because if ReShade is in use GetDevice() will return the real device,
	// but we will compare it with the ReShade device and think there has been a device swap when there has not been.
	if (device == mOrigDevice1)
		return;

	// Attempt to transfer resource to new device by staging to the CPU and back.
	// Rather slow, but ensures the contents are up to date.
	// TODO: Search other custom resources for references to this resource
	//       and update those. Not urgent as yet,
	//       but will be important if we allow the === and !== operators to check if one custom resource matches another.
	// TODO: Track if resource is dirty (used as render/depth target/UAV,
	//       ever assigned or copied to) and re-substantiate if clean.
	// TODO: Use sharable resources to skip copy back to CPU (limited to 2D non-mip-mapped resources)
	// TODO: Option to skip inter-device copies instead of transfer
	// TODO: Option to discard individual resources instead of transfer
	// TODO: Option to discard all custom resources and re-run [Constants]
	//       on new device (for convoluted startup sequences)
	LogInfo("Device mismatch, transferring [%S] to new device\n", name.c_str());
	new_resource = inter_device_resource_transfer(
			mOrigDevice1, mOrigContext1, resource, &name);

	// Old resource is no longer usable, regardless of transfer result.
	ResetRuntimeState();

	if (new_resource) {
		// Inter-device copy succeeded, switch to the new resource:
		resource = new_resource;
		device = mOrigDevice1;
		substantiated = true;
	}
	else {
		// Inter-device copy failed / skipped.
		// Flag resource for re-substantiation (if possible for this resource):
		is_null = true;
	}
}

static xxmi::core::PoolIndexEnv CurrentIndexEnv()
{
	xxmi::core::PoolIndexEnv env;
	env.frame_no = G->timing.frame_no;
	env.frame_scale = G->timing.gFrameTime * 120.0f;
	return env;
}

static xxmi::core::FilterRulesPtr filter_rules_of(void* key)
{
	const ResourceFilter* filter = static_cast<ResourceFilter*>(key)->ResolveFilter();
	xxmi::core::FilterRulesPtr rules = filter->RulesSnapshot();

	// A key whose filter lost its hashes since it was stored would match every resource.
	if (filter->is_empty || (rules->hashes.empty() && rules->dhashes.empty()))
		return nullptr;

	return rules;
}

void CustomResourcePool::Initialize(size_t pool_size)
{
	if (CustomResourcePool* source = source_pool)
		return source->Initialize(pool_size);

	slots.Rebuild(pool_size, [this](auto& tables) { MirrorSettings(tables); });

	InitializeElements(pool_size);
}

// The parse code sets the backend fields; mirror them into Core's copy.
// Runs under the pool lock.
void CustomResourcePool::MirrorSettings(xxmi::core::PoolSlots<PoolElement>::Tables& tables)
{
	xxmi::core::PoolIndex& index = tables.index;
	index.index_type = static_cast<xxmi::core::PoolIndexType>(index_type);
	index.lazy_initialization = lazy_initialization;
	index.element_type_switch_reset = element_type_switch_reset;
	index.allocate_slot_on_missing = allocate_slot_on_missing;
	index.expiration_timeout_frames = expiration_timeout_frames;
	index.reset_expired_elements = reset_expired_elements;
	index.read_refreshes_expiration = read_refreshes_expiration;
	index.spatial_radius = spatial_radius;
	index.reset_element = [this, &tables](const size_t slot) { ResetElement(tables.elements[slot]); };
}

void CustomResourcePool::InitializeElements(const size_t pool_size)
{
	if (index_type == PoolIndexType::FILTER)
		filter_entries.Configure({ filter_rules_of, FilterRulesRevision }, variable_template->fval, element_type_switch_reset);

	if (lazy_initialization)
		return;

	for (size_t i = 0; i < pool_size; ++i) {
		InitializeVariable(i);
		InitializeResource(i);
	}
}

bool CustomResourcePool::PropagateFlags(D3D11_BIND_FLAG bind_flags, D3D11_RESOURCE_MISC_FLAG misc_flags)
{
	if (CustomResourcePool* source = source_pool)
		return source->PropagateFlags(bind_flags, misc_flags);

	bool ret = resource_template->AddFlags(bind_flags, misc_flags, false);

	// AddFlags can warn on the overlay, so it runs after the pool lock is released:
	const std::vector<CustomResource*> resources = slots.Locked([](auto& tables) {
		std::vector<CustomResource*> initialized;

		for (const PoolElement& element : tables.elements) {
			if (element.resource)
				initialized.push_back(element.resource);
		}

		return initialized;
	});

	for (CustomResource* resource : resources) {
		if (!resource->AddFlags(bind_flags, misc_flags, false))
			ret = false;
	}

	return ret;
}

size_t CustomResourcePool::RingIndex(float id) const
{
	return slots.Locked([id](auto& tables) { return tables.index.RingIndex(id); });
}

CustomResourcePool::ElementLookup CustomResourcePool::LookupElement(float id, bool use_ring_index,
		bool is_assignment, PoolElement::Type assigned_type)
{
	const xxmi::core::PoolIndexEnv env = CurrentIndexEnv();

	return slots.Locked([&](auto& tables) {
		const size_t pool_index = tables.index.GetElementIndex(id, use_ring_index, is_assignment, env);

		return CopyElement(tables, pool_index, is_assignment, assigned_type);
	});
}

CustomResourcePool::ElementLookup CustomResourcePool::LookupStaticElement(float id, bool is_assignment, PoolElement::Type assigned_type)
{
	return slots.Locked([&](auto& tables) {
		return CopyElement(tables, tables.index.RingIndex(id), is_assignment, assigned_type);
	});
}

// Runs under the pool lock.
CustomResourcePool::ElementLookup CustomResourcePool::CopyElement(xxmi::core::PoolSlots<PoolElement>::Tables& tables,
		size_t pool_index, bool is_assignment, PoolElement::Type assigned_type)
{
	ElementLookup found;
	found.pool_index = pool_index;

	if (pool_index == SIZE_MAX)
		return found;

	PoolElement& element = tables.elements[pool_index];

	if (is_assignment)
		AssignElementType(element, assigned_type);

	found.element = element;
	found.lazy = lazy_initialization;

	return found;
}

PoolElement CustomResourcePool::ElementAt(size_t pool_index) const
{
	return slots.Locked([pool_index](auto& tables) { return tables.elements[pool_index]; });
}

size_t CustomResourcePool::TableSize() const
{
	return slots.Locked([](auto& tables) { return tables.size; });
}

CustomResource* CustomResourcePool::GetResource(float id, bool template_lookup, bool use_ring_index, bool is_assignment)
{
	if (CustomResourcePool* source = source_pool)
		return source->GetResource(id, template_lookup, use_ring_index, is_assignment);

	// During static evaluation (parsing time) we cannot evaluate dynamic indexes.
	// So parsing-time config has to be applied to the entire pool
	if (template_lookup)
		return resource_template;

	const ElementLookup found = LookupElement(id, use_ring_index, is_assignment, PoolElement::Type::Resource);

	if (found.pool_index == SIZE_MAX)
		return resource_template;

	return ResolveResource(found);
}

CommandListVariable* CustomResourcePool::GetVariable(float id, bool template_lookup, bool use_ring_index, bool is_assignment)
{
	if (CustomResourcePool* source = source_pool)
		return source->GetVariable(id, template_lookup, use_ring_index, is_assignment);

	// During static evaluation (parsing time) we cannot evaluate dynamic indexes.
	// So parsing-time config has to be applied to the entire pool
	if (template_lookup)
		return variable_template.get();

	const ElementLookup found = LookupElement(id, use_ring_index, is_assignment, PoolElement::Type::Variable);

	if (found.pool_index == SIZE_MAX)
		return variable_template.get();

	return ResolveVariable(found);
}

CustomResource* CustomResourcePool::GetStaticResource(float id, bool is_assignment)
{
	return ResolveResource(LookupStaticElement(id, is_assignment, PoolElement::Type::Resource));
}

CommandListVariable* CustomResourcePool::GetStaticVariable(float id, bool is_assignment)
{
	return ResolveVariable(LookupStaticElement(id, is_assignment, PoolElement::Type::Variable));
}

void CustomResourcePool::RecordStaticAccess(size_t pool_index, bool is_assignment, PoolElement::Type accessed_type)
{
	const xxmi::core::PoolIndexEnv env = CurrentIndexEnv();

	// No forward to source_pool: a command that follows it looks the element up there instead.
	slots.Locked([&](auto& tables) {
		if (!tables.index.RecordStaticAccess(pool_index, is_assignment, env))
			return;

		// The index was resolved while parsing, so no lookup switches the type.
		// Expiry clears the type too, and only an element with a type is reset when it expires again.
		if (is_assignment)
			AssignElementType(tables.elements[pool_index], accessed_type);
	});
}

unsigned CustomResourcePool::GetLastUpdateFrame(float id, bool use_ring_index)
{
	const xxmi::core::PoolIndexEnv env = CurrentIndexEnv();

	return slots.Locked([&](auto& tables) { return tables.index.GetLastUpdateFrame(id, use_ring_index, env); });
}

bool CustomResourcePool::SnapshotVariableValues(std::vector<float>& values)
{
	CustomResourcePool* pool = ResolvePool();
	const xxmi::core::PoolIndexEnv env = CurrentIndexEnv();

	// Pool lookups can expire elements, so they share the pool's lock with this snapshot.
	return pool->slots.Locked([pool, &env, &values](auto& tables) {
		if (!xxmi::core::IsValidPoolBufferSize(tables.size))
			return false;

		tables.index.ExpireElements(env);

		return xxmi::core::SnapshotPoolValues(tables.size, [pool, &tables](const size_t i) {
			const CommandListVariable* variable = tables.elements[i].variable;
			return variable ? variable->fval : pool->variable_template->fval;
		}, values);
	});
}

xxmi::BackendObject* CustomResourcePool::GetSound(float id, bool use_ring_index)
{
	if (CustomResourcePool* source = source_pool)
		return source->GetSound(id, use_ring_index);

	return LookupElement(id, use_ring_index, false, PoolElement::Type::None).element.sound;
}

// The template and a plain custom resource have a negative index.
xxmi::BackendObject* CustomResourcePool::SoundAt(int pool_index) const
{
	return pool_index < 0 ? nullptr : ElementAt(static_cast<size_t>(pool_index)).sound;
}

void CustomResourcePool::SetSound(float id, bool use_ring_index, xxmi::BackendObject* sound)
{
	if (CustomResourcePool* source = source_pool)
		return source->SetSound(id, use_ring_index, sound);

	const xxmi::core::PoolIndexEnv env = CurrentIndexEnv();

	slots.Locked([&](auto& tables) {
		const size_t pool_index = tables.index.GetElementIndex(id, use_ring_index, true, env);
		if (pool_index == SIZE_MAX)
			return;

		PoolElement& element = tables.elements[pool_index];

		AssignElementType(element, PoolElement::Type::Sound);
		element.sound = sound;
	});
}

size_t CustomResourcePool::GetPoolSize()
{
	const CustomResourcePool* pool = ResolvePool();

	return pool->index_type == PoolIndexType::FILTER ? pool->filter_entries.Size() : pool->TableSize();
}

// An element that does not exist yet starts from the template, so it is pending too.
// An element the bind path's ExpireElements would reset this frame counts too.
// Creates no element, starts no read and expires nothing.
bool CustomResourcePool::MayHavePendingFile(const int first, const unsigned count)
{
	CustomResourcePool* pool = ResolvePool();

	if (pool->resource_template->ini_desc.filename.empty())
		return false;

	const xxmi::core::PoolIndexEnv env = CurrentIndexEnv();

	return pool->slots.Locked([first, count, &env](auto& tables) {
		for (unsigned i = 0; i < count; i++) {
			const size_t pool_index = tables.index.RingIndex(static_cast<float>(first + static_cast<int>(i)));
			const PoolElement& element = tables.elements[pool_index];
			const bool file_done = element.resource ? element.resource->substantiated : element.template_data_dropped;

			if (!file_done || tables.index.WouldExpire(pool_index, env))
				return true;
		}

		return false;
	});
}

bool CustomResourcePool::SetSourcePool(CustomResourcePool* src)
{
	if (src == source_pool)
		return true;

	if (!src)
	{
		source_pool = nullptr;
		return true;
	}

	CustomResourcePool* root = src->ResolvePool();

	// Prevent self-reference.
	if (root == this) {
		LogOverlayW(LOG_NOTICE, L"Ignoring cyclic pool reference `%ls` <=> `%ls`\n",
			name.c_str(), src->name.c_str());
		return false;
	}

	source_pool = root;
	return true;
}

CustomResourcePool* CustomResourcePool::ResolvePool()
{
	CustomResourcePool* source = source_pool;

	return source ? source->ResolvePool() : this;
}

// Runs under the pool lock. An element without a type holds nothing that could time out.
static void RestartElementExpiration(xxmi::core::PoolSlots<PoolElement>::Tables& tables, const xxmi::core::PoolIndexEnv& env)
{
	for (size_t i = 0; i < tables.elements.size(); ++i) {
		if (tables.elements[i].type != PoolElement::Type::None)
			tables.index.RestartExpiration(i, env);
	}
}

void CustomResourcePool::CopyMetadataFrom(const CustomResourcePool& src)
{
	// Disable pool proxy mode.
	SetSourcePool(nullptr);

	// The two pool locks are taken one after the other, never nested:
	const size_t src_size = src.TableSize();
	const xxmi::core::PoolIndexEnv env = CurrentIndexEnv();

	// Import pool resource template settings.
	if (resource_template && src.resource_template) {
		resource_template->CopyMetadataFrom(*src.resource_template);
		resource_template->format = src.resource_template->format;
	}

	// Copy variable template.
	if (variable_template && src.variable_template)
		variable_template->CopyStateFrom(*src.variable_template);

	// Reset index metadata, keep resources in slots until they time out, and resize to the source's size.
	slots.Rebuild(src_size, [this, &src, &env](auto& tables) {
		xxmi::core::reset_pool_keys(tables.index, filter_entries);
		RestartElementExpiration(tables, env);

		index_type = src.index_type;
		lazy_initialization = src.lazy_initialization;
		spatial_radius = src.spatial_radius;
		expiration_timeout_frames = src.expiration_timeout_frames;
		reset_expired_elements = src.reset_expired_elements;
		element_type_switch_reset = src.element_type_switch_reset;
		allocate_slot_on_missing = src.allocate_slot_on_missing;
		read_refreshes_expiration = src.read_refreshes_expiration;

		MirrorSettings(tables);
	});

	InitializeElements(src_size);
}

void CustomResourcePool::ResetElements(PoolElement::ResetType reset_type)
{
	if (CustomResourcePool* source = source_pool)
		return source->ResetElements(reset_type);

	slots.Locked([this, reset_type](auto& tables) {
		for (size_t i = 0; i < tables.size; ++i)
			ResetElement(tables.elements[i], reset_type);
	});
}

void CustomResourcePool::ResetPool(bool reset_elements)
{
	// Disable pool proxy mode.
	if (source_pool) {
		source_pool = nullptr;
		return;
	}

	slots.Locked([this](auto& tables) { xxmi::core::reset_pool_keys(tables.index, filter_entries); });

	// Reset elements to default state.
	if (reset_elements)
		ResetElements();
}

CustomResourcePool* FindCustomResourcePool(const wstring& name, const wstring* ini_namespace)
{
	wstring namespaced_section;
	if (get_namespaced_section_name_lower(&name, ini_namespace, &namespaced_section)) {
		const auto pool = customResourcePools.find(namespaced_section);
		if (pool != customResourcePools.end())
			return &pool->second;
	}

	const auto pool = customResourcePools.find(name);
	return pool != customResourcePools.end() ? &pool->second : nullptr;
}

// Lazy initialization runs while a command list executes, possibly on several threads at once.
// Checking and creating happen in one locked step:
// a thread that lost the race must not initialize the element again and reset what the winner assigned.
CustomResource* CustomResourcePool::InitializeResourceOnce(size_t pool_index)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	if (CustomResource* resource = ElementAt(pool_index).resource)
		return resource;

	return InitializeResource(pool_index);
}

CommandListVariable* CustomResourcePool::InitializeVariableOnce(size_t pool_index)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	if (CommandListVariable* variable = ElementAt(pool_index).variable)
		return variable;

	return InitializeVariable(pool_index);
}

// The registries have no lock of their own, so inserting into them takes the global one.
CustomResource* CustomResourcePool::InitializeResource(size_t pool_index)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	const PoolElement element = ElementAt(pool_index);
	CustomResource* resource = element.resource;

	if (!resource) {
		const wstring resource_id = wstring(name) + L"_" + std::to_wstring(pool_index);

		resource = &customResources[resource_id];

		resource->name = resource_id;
		resource->pool = this;
		resource->pool_index = static_cast<int>(pool_index);

		// Not part of CopyMetadataFrom, which also runs on a resource that is in use:
		resource->format = resource_template->format;

		if (element.template_data_dropped)
			DropResourceData(resource);
	}

	resource->CopyMetadataFrom(*resource_template);
	slots.Locked([pool_index, resource](auto& tables) { tables.elements[pool_index].resource = resource; });

	return resource;
}

CommandListVariable* CustomResourcePool::InitializeVariable(size_t pool_index)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	CommandListVariable* variable = ElementAt(pool_index).variable;

	if (!variable) {
		const wstring variable_id = L"$" + name + L"[" + std::to_wstring(pool_index) + L"]";
		variable = RegisterGlobalVariable(variable_id, variable_template->fval, variable_template->flags);

		slots.Locked([pool_index, variable](auto& tables) { tables.elements[pool_index].variable = variable; });
	}
	else {
		variable->fval = variable_template->fval;
		variable->flags = variable_template->flags;
	}

	return variable;
}

CustomResource* CustomResourcePool::ResolveResource(const ElementLookup& found)
{
	if (found.lazy && !found.element.resource)
		return InitializeResourceOnce(found.pool_index);

	return found.element.resource;
}

CommandListVariable* CustomResourcePool::ResolveVariable(const ElementLookup& found)
{
	if (found.lazy && !found.element.variable)
		return InitializeVariableOnce(found.pool_index);

	return found.element.variable;
}

void CustomResourcePool::AssignElementType(PoolElement& element, PoolElement::Type assigned_type)
{
	SwitchElementType(element, element_type_switch_reset ? assigned_type : PoolElement::Type::Mixed);
}

void CustomResourcePool::SwitchElementType(PoolElement& element, PoolElement::Type new_type)
{
	if (element.type == new_type)
		return;

	switch (element.type)
	{
	case PoolElement::Type::Resource:
		ResetResource(element.resource);
		break;

	case PoolElement::Type::Variable:
		ResetVariable(element.variable);
		break;

	case PoolElement::Type::Sound:
		element.sound = nullptr;
		break;
	}

	element.type = new_type;
}

void CustomResourcePool::ResetResource(CustomResource* custom_resource)
{
	if (!custom_resource)
		return;

	// One that was never read or assigned still loads the template's data, which can need the template's format:
	const bool loads_template_data = !custom_resource->substantiated && !custom_resource->resource && !custom_resource->view;

	custom_resource->stride = 0;
	custom_resource->offset = 0;
	custom_resource->format = loads_template_data ? resource_template->format : DXGI_FORMAT_UNKNOWN;
	custom_resource->buf_size = 0;
	custom_resource->is_null = true;
}

// Unlike a reset resource, one that was never read does not load the template's data later either.
void CustomResourcePool::DropResourceData(CustomResource* custom_resource)
{
	if (!custom_resource)
		return;

	custom_resource->substantiated = true;
	ResetResource(custom_resource);
}

// Whatever the element's type is: one that was never assigned has none, but its resource can hold the template's data.
// A sound is a link like a resource, and goes with it.
void CustomResourcePool::DropElementResource(PoolElement& element)
{
	DropResourceData(element.resource);
	element.template_data_dropped = true;
	element.sound = nullptr;

	if (element.type == PoolElement::Type::Resource || element.type == PoolElement::Type::Sound)
		element.type = PoolElement::Type::None;
}

void CustomResourcePool::ResetVariable(CommandListVariable* variable) const
{
	if (!variable || variable->fval == variable_template->fval)
		return;

	variable->fval = variable_template->fval;

	if (variable->flags & VariableFlags::PERSIST)
		G->config.user_config_dirty = true;
}

void CustomResourcePool::ResetElement(PoolElement& element, PoolElement::ResetType reset_type)
{
	if (reset_type == PoolElement::ResetType::Resource)
		return DropElementResource(element);

	switch (element.type)
	{
	case PoolElement::Type::Resource:
		if (reset_type == PoolElement::ResetType::All)
		{
			ResetResource(element.resource);
			element.type = PoolElement::Type::None;
		}
		return;

	case PoolElement::Type::Variable:
		if (reset_type == PoolElement::ResetType::All || reset_type == PoolElement::ResetType::Variable)
		{
			ResetVariable(element.variable);
			element.type = PoolElement::Type::None;
		}
		return;

	case PoolElement::Type::Sound:
		if (reset_type == PoolElement::ResetType::All)
		{
			element.sound = nullptr;
			element.type = PoolElement::Type::None;
		}
		return;

	case PoolElement::Type::Mixed:
		// For Mixed type we do not reset element type.
		// As of now, it's only used for SwitchElementType, which is effectively disabled for Mixed type pools.
		switch (reset_type) {
		case PoolElement::ResetType::All:
			ResetResource(element.resource);
			ResetVariable(element.variable);
			element.sound = nullptr;
			return;

		case PoolElement::ResetType::Variable:
			ResetVariable(element.variable);
			return;
		}
		return;

	case PoolElement::Type::None:
		return;
	}
}
