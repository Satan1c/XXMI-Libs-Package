#include "../../../Platform/Windows/Os/lock.h"

#include "../Commands/CommandList.h"
#include "../Commands/SectionLoadGate.h"
#include "../globals.h"
#include "../BackgroundJobLog.h"
#include "../../../Core/Threading/BackgroundWorker.h"

#include <algorithm>
#include <vector>

CustomResource::CustomResource() :
	resource(nullptr),
	device(nullptr),
	view(nullptr),
	is_null(true),
	substantiated(false),
	bind_flags((D3D11_BIND_FLAG)0),
	misc_flags((D3D11_RESOURCE_MISC_FLAG)0),
	stride(0),
	offset(0),
	buf_size(0),
	format(DXGI_FORMAT_UNKNOWN),
	uav_counter(xxmi::UAV_COUNT_KEEP),
	source_stride(0),
	max_copies_per_frame(0),
	frame_no(0),
	copies_this_frame(0),
	pool(nullptr),
	pool_index(-2),
	override_type(CustomResourceType::INVALID),
	override_bind_flags(CustomResourceBindFlags::INVALID),
	override_misc_flags(ResourceMiscFlags::INVALID),
	override_format((DXGI_FORMAT)-1),
	override_width(-1),
	override_height(-1),
	override_depth(-1),
	override_mips(-1),
	override_array(-1),
	override_msaa(-1),
	override_msaa_quality(-1),
	override_byte_width(-1),
	override_stride(-1),
	width_multiply(1.0f),
	height_multiply(1.0f),
	initial_data(nullptr),
	initial_data_size(0)
{}

CustomResource::~CustomResource()
{
	if (resource)
		resource->Release();
	if (view)
		view->Release();
	if (pool_index < 0)
		free(initial_data);
}

bool CustomResource::AddFlags(D3D11_BIND_FLAG extra_bind_flags, D3D11_RESOURCE_MISC_FLAG extra_misc_flags, bool recursive)
{
	if (pool && recursive)
		return pool->PropagateFlags(extra_bind_flags, extra_misc_flags);

	misc_flags = (D3D11_RESOURCE_MISC_FLAG)(misc_flags | extra_misc_flags);

	// Enforce uniqueness of D3D11_BIND_CONSTANT_BUFFER flag (it's incompatible with other flags).
	if (extra_bind_flags & D3D11_BIND_CONSTANT_BUFFER) {

		// CBs are incompatible with every other bind flags.
		if (bind_flags && bind_flags != D3D11_BIND_CONSTANT_BUFFER) {
			LogOverlayW(LOG_WARNING, L"Cannot add bind flag 'constant_buffer' to resource because it has incompatible bind flags '%ls'\n - [%ls]",
				name.c_str(), lookup_enum_bit_names(CustomResourceBindFlagNames, (CustomResourceBindFlags)bind_flags).c_str());
			return false;
		}
		bind_flags = D3D11_BIND_CONSTANT_BUFFER;

		// Structured/raw buffer flags are meaningless for CBs.
		misc_flags = (D3D11_RESOURCE_MISC_FLAG)(misc_flags & ~(D3D11_RESOURCE_MISC_BUFFER_STRUCTURED | D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS));

		return true;
	}

	// Don't add non-CB flags to an existing CB resource.
	if (bind_flags & D3D11_BIND_CONSTANT_BUFFER) {
		LogOverlayW(LOG_WARNING, L"Cannot add bind flags '%ls' to resource '%ls' because it has incompatible bind flag 'constant_buffer'",
			lookup_enum_bit_names(CustomResourceBindFlagNames, (CustomResourceBindFlags)extra_bind_flags).c_str(), name.c_str());
		return false;
	}

	bind_flags = (D3D11_BIND_FLAG)(bind_flags | extra_bind_flags);

	return true;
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

// Creates a view into cached CPU-side data of another resource.
// Shares ownership of the underlying buffer (no copying), only offset/size metadata changes.
// Enables GetRegionHash() on subregions of GPU-copy-like resources with minimal overhead.
void CustomResource::SetHandleInfo(ID3D11Resource* source, size_t offset, size_t data_size)
{
	if (!source)
		return;

	{
		CriticalSectionGuard(&G->locks.mCriticalSection);

		ResourceHandleInfo* src_handle_info = GetResourceHandleInfo(source);

		if (!src_handle_info || !src_handle_info->cached_data || !src_handle_info->cached_data_size)
			return;

		if (!handle_info)
			handle_info = std::make_unique<ResourceHandleInfo>();

		// Initialize cache view using the requested size and an offset relative to the shared source cache.
		handle_info->InitializeDataCache(data_size ? data_size : src_handle_info->cached_data_size, src_handle_info->cached_data_offset + offset);

		// Share ownership of the cached buffer to ensure it remains alive independently of the source. No data is copied.
		handle_info->cached_data = src_handle_info->cached_data;
	}
}

ResourceHandleInfo* CustomResource::GetHandleInfo()
{
	if (!handle_info || !handle_info->cached_data || !handle_info->cached_data_size) {
		return nullptr;
	}

	return handle_info.get();
}

void CustomResource::Substantiate(ID3D11Device *mOrigDevice1,
		D3D11_BIND_FLAG bind_flags, D3D11_RESOURCE_MISC_FLAG misc_flags)
{
	bool restore_create_mode = false;

	// We only allow a custom resource to be substantiated once. Otherwise
	// we could end up reloading it again if it is later set to null. Also
	// prevents us from endlessly retrying to load a custom resource from a
	// file that doesn't exist:
	if (substantiated)
		return;

	// A background read is in flight: the resource stays unbound until its whole group has landed.
	if (file_requested) {
		FinishFileRead(mOrigDevice1);
		return;
	}

	// An asynchronous load is only substantiated once its read is consumed,
	// so file_requested, not this flag, tells that the read is already posted:
	const bool background_load = G->resources.async_resource_load && !filename.empty() && !resource && !view;
	if (!background_load)
		substantiated = true;

	// If this custom resource has already been set through other means we
	// won't overwrite it:
	if (resource || view)
		return;

	Profiling::resources_created++;

	// Add any extra bind flags necessary for the current assignment. This
	// covers many (but not all) of the cases 3DMigoto cannot deduce
	// earlier during parsing - it will cover custom resources copied by
	// reference to other custom resources when the "this" resource target
	// is assigned. There are some complicated cases that could still need
	// bind_flags to be manually specified - where multiple bind flags are
	// required and cannot be deduced at parse time.
	this->bind_flags = (D3D11_BIND_FLAG)(this->bind_flags | bind_flags);
	this->misc_flags = (D3D11_RESOURCE_MISC_FLAG)(this->misc_flags | misc_flags);

	// If the resource section has enough information to create a resource
	// we do so the first time it is loaded from. The reason we do it this
	// late is to make sure we know which device is actually being used to
	// render the game - FC4 creates about a dozen devices with different
	// parameters while probing the hardware before it settles on the one
	// it will actually use.

	// File loads take the lock themselves, around resource creation only:
	// file I/O must never run while it is held.
	if (!filename.empty()) {
		if (background_load) {
			StartFileRead();
			return;
		}

		LoadFromFile(mOrigDevice1);
		return;
	}

	LockResourceCreationMode();

	switch (override_type) {
		case CustomResourceType::BUFFER:
		case CustomResourceType::STRUCTURED_BUFFER:
		case CustomResourceType::RAW_BUFFER:
			SubstantiateBuffer(mOrigDevice1, nullptr, 0);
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

// The creation tail of both buffer loaders: the lock, the buffer and the size it was created with.
void CustomResource::SubstantiateLoadedBuffer(ID3D11Device *mOrigDevice1, void **buf, DWORD size)
{
	LockResourceCreationMode();
	SubstantiateBuffer(mOrigDevice1, buf, size);
	UnlockResourceCreationMode();

	buf_size = (UINT)size;
}

void CustomResource::LoadBufferFromFile(ID3D11Device *mOrigDevice1)
{
	DWORD size, read_size;
	void *buf = nullptr;
	HANDLE f;

	f = CreateFile(filename.c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) {
		LogOverlayW(LOG_WARNING, L"Failed to load custom buffer resource %ls: %d\n", filename.c_str(), GetLastError());
		return;
	}

	size = GetFileSize(f, 0);
	buf = malloc(size); // malloc to allow realloc to resize it if the user overrode the size
	if (!buf) {
		LogOverlayW(LOG_DIRE, L"Out of memory loading %ls\n", filename.c_str());
		goto out_close;
	}

	if (!ReadFile(f, buf, size, &read_size, 0) || size != read_size) {
		LogOverlayW(LOG_WARNING, L"Error reading custom buffer from file %ls\n", filename.c_str());
		goto out_delete;
	}

	SubstantiateLoadedBuffer(mOrigDevice1, &buf, size);

	// TODO: Research for possible usefulness of RAM caching of loaded files.
	//if(G->resources.track_region_hashes)
	//	InitializeHandleInfo(buf, buf_size);

out_delete:
	//if (!G->resources.track_region_hashes)
	free(buf);
out_close:
	CloseHandle(f);
}

bool CustomResource::HasPNGsRGBChunk(std::span<const uint8_t> data)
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
		uint32_t chunk_size_int = ((uint32_t)chunk_size[0] << 24) |
								  ((uint32_t)chunk_size[1] << 16) |
								  ((uint32_t)chunk_size[2] << 8)  |
								  chunk_size[3];
		if (memcmp(chunk_type, "sRGB", 4) == 0) // sRGB found
			return true;
		if (memcmp(chunk_type, "IDAT", 4) == 0) // IDAT found
			break;
		pos += CHUNK_HEADER_SIZE;
		if (data.size() - pos < (uint64_t)chunk_size_int + CHUNK_CRC_SIZE)
			break;
		pos += chunk_size_int + CHUNK_CRC_SIZE;
	}
	return false;
}

DirectX::WIC_LOADER_FLAGS CustomResource::GetWICFlags(std::span<const uint8_t> data)
{
	switch (override_color_space) {
		case CustomColorSpace::LINEAR:
		case CustomColorSpace::SRGB:
			return (DirectX::WIC_LOADER_FLAGS) override_color_space;
		default:
			if (G->runtime.gForceDetectColorSpace && HasPNGsRGBChunk(data))
				return DirectX::WIC_LOADER_FLAGS::WIC_LOADER_FORCE_SRGB;
	}
	return DirectX::WIC_LOADER_FLAGS::WIC_LOADER_DEFAULT;
}

DirectX::DDS_LOADER_FLAGS CustomResource::GetDDSFlags()
{
	switch (override_color_space) {
	case CustomColorSpace::LINEAR:
	case CustomColorSpace::SRGB:
		return (DirectX::DDS_LOADER_FLAGS)override_color_space;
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

	if (SUCCEEDED(hr)) {
		data.resize((size_t)size.QuadPart);
		if (!ReadFile(f, data.data(), (DWORD)size.QuadPart, &read_size, 0))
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
static HRESULT CreateFromFileData(const wstring &filename, std::vector<uint8_t> *preread, CreateFn create)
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

	switch (override_type) {
		case CustomResourceType::BUFFER:
		case CustomResourceType::STRUCTURED_BUFFER:
		case CustomResourceType::RAW_BUFFER:
			return LoadBufferFromFile(mOrigDevice1);
	}

	// This code path doesn't get a chance to override the resource
	// description, since DirectXTK takes care of that, but we can pass in
	// bind flags at least, which is sometimes necessary in complex
	// situations where 3DMigoto cannot automatically determine these or
	// when manipulating driver heuristics:
	if (override_bind_flags != CustomResourceBindFlags::INVALID)
		bind_flags = (D3D11_BIND_FLAG)override_bind_flags;
	if (override_misc_flags != ResourceMiscFlags::INVALID)
		misc_flags = (D3D11_RESOURCE_MISC_FLAG)override_misc_flags;

	// XXX: We are not creating a view with DirecXTK because
	// 1) it assumes we want a shader resource view, which is an
	//    assumption that doesn't fit with the goal of this code to
	//    allow for arbitrary resource copying, and
	// 2) we currently won't use the view in a source custom
	//    resource, even if we are referencing it into a compatible
	//    slot. We might improve this, and if we do, I don't want
	//    any surprises caused by a view of the wrong type we
	//    happen to have created here and forgotten about.
	// If we do start using the source custom resource's view, we
	// could do something smart here, like only using it if the
	// bind_flags indicate it will be used as a shader resource.

	// Needs to be called at some point before CreateXXXTextureFromFile:
	EnsureCOM();

	// All file I/O happens before the lock.
	ext = filename.substr(filename.rfind(L"."));
	if (!_wcsicmp(ext.c_str(), L".dds")) {
		LogInfoW(L"Loading custom resource %s as DDS, bind_flags=0x%03x\n", filename.c_str(), bind_flags);
		hr = CreateFromFileData(filename, preread, [&](std::vector<uint8_t> &data) {
			return DirectX::CreateDDSTextureFromMemoryEx(mOrigDevice1,
					data.data(), data.size(), 0,
					D3D11_USAGE_DEFAULT, bind_flags, 0, misc_flags,
					GetDDSFlags(), &resource, nullptr, nullptr);
		});
	} else {
		LogInfoW(L"Loading custom resource %s as WIC, bind_flags=0x%03x\n", filename.c_str(), bind_flags);
		hr = CreateFromFileData(filename, preread, [&](std::vector<uint8_t> &data) {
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
		LogOverlayW(LOG_WARNING, L"Failed to load custom texture resource %ls: 0x%x\n", filename.c_str(), hr);
}

// Any epoch will do: a reload drops the group instead of invalidating it.
static const uint64_t FILE_READ_EPOCH = 0;

// Captures the group, never a resource, which a reload may free first.
static void read_group_member(const std::shared_ptr<CustomResourceFileGroup> &group, size_t member)
{
	CustomResourceFileData file;

	// An escaped exception still completes the member, as a failed read, or its whole group would stay pending for good.
	// It then goes on to the worker's error logger:
	try {
		file.hr = ReadFileToMemory(group->filenames[member], file.data, &file.open_failed);
	} catch (...) {
		group->reads.Complete(member, FILE_READ_EPOCH, CustomResourceFileData());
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
		names.push_back(member->filename);

	auto group = std::make_shared<CustomResourceFileGroup>(std::move(names));
	for (size_t i = 0; i < members.size(); i++) {
		members[i]->file_group = group;
		members[i]->file_group_index = i;
	}
}

// Starts the file's read and applies it within the frame budget, as a first use would.
// A finished read counts, whether or not it produced a resource: a missing file must not hold anything back.
bool CustomResource::AdvanceFileLoad(ID3D11Device *mOrigDevice1, D3D11_BIND_FLAG bind_flags, D3D11_RESOURCE_MISC_FLAG misc_flags)
{
	if (filename.empty())
		return true;

	Substantiate(mOrigDevice1, bind_flags, misc_flags);
	return substantiated;
}

void CustomResource::StartFileRead()
{
	LogInfoW(L"Reading custom resource %s in the background\n", filename.c_str());

	// Not part of a mod's group (a pool element, or reset since): reads alone.
	if (!file_group)
		group_custom_resource_reads({this});

	file_requested = true;

	// The first member to ask reads for all of them, so the group lands in one go:
	if (file_group->reads.TryStart())
		post_group_reads(file_group);
}

static bool is_buffer_type(CustomResourceType type)
{
	return type == CustomResourceType::BUFFER
		|| type == CustomResourceType::STRUCTURED_BUFFER
		|| type == CustomResourceType::RAW_BUFFER;
}

bool CustomResource::IsBuffer() const
{
	return is_buffer_type(override_type);
}

// Same warnings as the synchronous loaders give for a file that could not be read.
static void report_file_read_failure(CustomResourceType type, const wstring &filename, const CustomResourceFileData &file)
{
	if (!is_buffer_type(type))
		LogOverlayW(LOG_WARNING, L"Failed to load custom texture resource %ls: 0x%x\n", filename.c_str(), file.hr);
	else if (file.open_failed)
		LogOverlayW(LOG_WARNING, L"Failed to load custom buffer resource %ls: %d\n", filename.c_str(), HRESULT_CODE(file.hr));
	else
		LogOverlayW(LOG_WARNING, L"Error reading custom buffer from file %ls\n", filename.c_str());
}

void CustomResource::CreateBufferFromData(ID3D11Device *mOrigDevice1, const std::vector<uint8_t> &data)
{
	DWORD size = (DWORD)data.size();

	// malloc, because SubstantiateBuffer may realloc it to the overridden size:
	void *buf = malloc(size);
	if (!buf) {
		LogOverlayW(LOG_DIRE, L"Out of memory loading %ls\n", filename.c_str());
		return;
	}
	memcpy(buf, data.data(), size);

	SubstantiateLoadedBuffer(mOrigDevice1, &buf, size);

	free(buf);
}

// Creates the resource from the bytes once the worker has read them.
// The creation is the synchronous path's, on this thread and under its lock.
void CustomResource::FinishFileRead(ID3D11Device *mOrigDevice1)
{
	CustomResourceFileData file;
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
		report_file_read_failure(override_type, filename, file);
		return;
	}

	if (is_buffer_type(override_type))
		CreateBufferFromData(mOrigDevice1, file.data);
	else
		LoadFromFile(mOrigDevice1, &file.data);
}

void CustomResource::SubstantiateBuffer(ID3D11Device *mOrigDevice1, void **buf, DWORD size)
{
	D3D11_SUBRESOURCE_DATA data = {0}, *pInitialData = nullptr;
	ID3D11Buffer *buffer;
	D3D11_BUFFER_DESC desc;
	HRESULT hr;

	if (!buf) {
		// If no file is passed in, we use the optional initial data to
		// initialise the buffer. We do this even if no initial data
		// has been specified, so that the buffer will be initialised
		// with zeroes for safety.
		buf = &initial_data;
		size = (DWORD)initial_data_size;
	}

	memset(&desc, 0, sizeof(desc));
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = bind_flags;
	desc.MiscFlags = misc_flags;

	// Allow the buffer size to be set from the file / initial data size,
	// but it can be overridden if specified explicitly. If it's a
	// structured buffer, we assume just a single structure by default, but
	// again this can be overridden. The reason for doing this here, and
	// not in OverrideBufferDesc, is that this only applies if we are
	// substantiating the resource from scratch, not when copying a resource.
	if (size) {
		desc.ByteWidth = size;
		if (override_type == CustomResourceType::STRUCTURED_BUFFER)
			desc.StructureByteStride = size;
	}

	OverrideBufferDesc(&desc);

	if (desc.ByteWidth > 0) {
		// Fill in size from the file/initial data, allowing for an
		// override to make it larger or smaller, which may involve
		// reallocating the buffer from the caller.
		if (desc.ByteWidth > size) {
			void *new_buf = realloc(*buf, desc.ByteWidth);
			if (!new_buf) {
				LogInfo("Out of memory enlarging buffer: [%S]\n", name.c_str());
				return;
			}
			memset((char*)new_buf + size, 0, desc.ByteWidth - size);
			*buf = new_buf;
		}

		data.pSysMem = *buf;
		pInitialData = &data;
	}

	hr = mOrigDevice1->CreateBuffer(&desc, pInitialData, &buffer);
	if (SUCCEEDED(hr)) {
		LogInfo("Substantiated custom %S [%S], bind_flags=0x%03x\n",
				lookup_enum_name(CustomResourceTypeNames, override_type), name.c_str(), desc.BindFlags);
		LogDebugResourceDesc(&desc);
		resource = (ID3D11Resource*)buffer;
		device = mOrigDevice1;
		is_null = false;
		OverrideOutOfBandInfo(&format, &stride);
	} else {
		LogOverlayW(LOG_NOTICE, L"Failed to substantiate custom %ls [%ls]: 0x%x\n",
				lookup_enum_name(CustomResourceTypeNames, override_type), name.c_str(), hr);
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
	OverrideTexDesc(&desc);

	hr = mOrigDevice1->CreateTexture1D(&desc, nullptr, &tex1d);
	if (SUCCEEDED(hr)) {
		LogInfo("Substantiated custom %S [%S], bind_flags=0x%03x\n",
				lookup_enum_name(CustomResourceTypeNames, override_type), name.c_str(), desc.BindFlags);
		LogDebugResourceDesc(&desc);
		resource = (ID3D11Resource*)tex1d;
		device = mOrigDevice1;
		is_null = false;
	} else {
		LogOverlayW(LOG_NOTICE, L"Failed to substantiate custom %ls [%ls]: 0x%x\n",
				lookup_enum_name(CustomResourceTypeNames, override_type), name.c_str(), hr);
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
	OverrideTexDesc(&desc);

	hr = mOrigDevice1->CreateTexture2D(&desc, nullptr, &tex2d);
	if (SUCCEEDED(hr)) {
		LogInfo("Substantiated custom %S [%S], bind_flags=0x%03x\n",
				lookup_enum_name(CustomResourceTypeNames, override_type), name.c_str(), desc.BindFlags);
		LogDebugResourceDesc(&desc);
		resource = (ID3D11Resource*)tex2d;
		device = mOrigDevice1;
		is_null = false;
	} else {
		LogOverlayW(LOG_NOTICE, L"Failed to substantiate custom %ls [%ls]: 0x%x\n",
				lookup_enum_name(CustomResourceTypeNames, override_type), name.c_str(), hr);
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
				lookup_enum_name(CustomResourceTypeNames, override_type), name.c_str(), desc.BindFlags);
		LogDebugResourceDesc(&desc);
		resource = (ID3D11Resource*)tex3d;
		device = mOrigDevice1;
		is_null = false;
	} else {
		LogOverlayW(LOG_NOTICE, L"Failed to substantiate custom %ls [%ls]: 0x%x\n",
				lookup_enum_name(CustomResourceTypeNames, override_type), name.c_str(), hr);
		LogResourceDesc(&desc);
	}
}

void CustomResource::OverrideBufferDesc(D3D11_BUFFER_DESC *desc)
{
	switch (override_type) {
		case CustomResourceType::STRUCTURED_BUFFER:
			desc->MiscFlags |= D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			break;
		case CustomResourceType::RAW_BUFFER:
			desc->MiscFlags |= D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
			break;
	}

	if (override_stride != -1)
		desc->StructureByteStride = override_stride;
	else if (override_format != (DXGI_FORMAT)-1 && override_format != DXGI_FORMAT_UNKNOWN)
		desc->StructureByteStride = dxgi_format_size(override_format);

	if (override_byte_width != -1)
		desc->ByteWidth = override_byte_width;
	else if (override_array != -1)
		desc->ByteWidth = desc->StructureByteStride * override_array;

	if (override_bind_flags != CustomResourceBindFlags::INVALID)
		desc->BindFlags = (D3D11_BIND_FLAG)override_bind_flags;
	if (override_misc_flags != ResourceMiscFlags::INVALID)
		desc->MiscFlags = (D3D11_RESOURCE_MISC_FLAG)override_misc_flags;
}

void CustomResource::OverrideTexDesc(D3D11_TEXTURE1D_DESC *desc)
{
	if (override_width != -1)
		desc->Width = override_width;
	if (override_mips != -1)
		desc->MipLevels = override_mips;
	if (override_array != -1)
		desc->ArraySize = override_array;
	if (override_format != (DXGI_FORMAT)-1)
		desc->Format = override_format;

	desc->Width = (UINT)(desc->Width * width_multiply);

	if (override_bind_flags != CustomResourceBindFlags::INVALID)
		desc->BindFlags = (D3D11_BIND_FLAG)override_bind_flags;
	if (override_misc_flags != ResourceMiscFlags::INVALID)
		desc->MiscFlags = (D3D11_RESOURCE_MISC_FLAG)override_misc_flags;
}

void CustomResource::OverrideTexDesc(D3D11_TEXTURE2D_DESC *desc)
{
	if (override_width != -1)
		desc->Width = override_width;
	if (override_height != -1)
		desc->Height = override_height;
	if (override_mips != -1)
		desc->MipLevels = override_mips;
	if (override_format != (DXGI_FORMAT)-1)
		desc->Format = override_format;
	if (override_array != -1)
		desc->ArraySize = override_array;
	if (override_msaa != -1)
		desc->SampleDesc.Count = override_msaa;
	if (override_msaa_quality != -1)
		desc->SampleDesc.Quality = override_msaa_quality;

	if (override_type == CustomResourceType::CUBE) {
		desc->MiscFlags |= D3D11_RESOURCE_MISC_TEXTURECUBE;
		if (override_array != -1)
			desc->ArraySize = override_array * 6;
	}

	desc->Width = (UINT)(desc->Width * width_multiply);
	desc->Height = (UINT)(desc->Height * height_multiply);

	if (override_bind_flags != CustomResourceBindFlags::INVALID)
		desc->BindFlags = (D3D11_BIND_FLAG)override_bind_flags;
	if (override_misc_flags != ResourceMiscFlags::INVALID)
		desc->MiscFlags = (D3D11_RESOURCE_MISC_FLAG)override_misc_flags;
}

void CustomResource::OverrideTexDesc(D3D11_TEXTURE3D_DESC *desc)
{
	if (override_width != -1)
		desc->Width = override_width;
	if (override_height != -1)
		desc->Height = override_height;
	if (override_depth != -1)
		desc->Height = override_depth;
	if (override_mips != -1)
		desc->MipLevels = override_mips;
	if (override_format != (DXGI_FORMAT)-1)
		desc->Format = override_format;

	desc->Width = (UINT)(desc->Width * width_multiply);
	desc->Height = (UINT)(desc->Height * height_multiply);

	if (override_bind_flags != CustomResourceBindFlags::INVALID)
		desc->BindFlags = (D3D11_BIND_FLAG)override_bind_flags;
	if (override_misc_flags != ResourceMiscFlags::INVALID)
		desc->MiscFlags = (D3D11_RESOURCE_MISC_FLAG)override_misc_flags;
}

void CustomResource::OverrideOutOfBandInfo(DXGI_FORMAT *format, UINT *stride)
{
	if (override_format != (DXGI_FORMAT)-1)
		*format = override_format;
	if (override_stride != -1)
		*stride = override_stride;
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
	max_copies_per_frame = src.max_copies_per_frame;

	filename = src.filename;

	override_type = src.override_type;
	override_format = src.override_format;
	override_color_space = src.override_color_space;
	override_byte_width = src.override_byte_width;
	override_stride = src.override_stride;
	override_array = src.override_array;

	override_width = src.override_width;
	override_height = src.override_height;
	override_depth = src.override_depth;
	override_mips = src.override_mips;
	override_msaa = src.override_msaa;
	override_msaa_quality = src.override_msaa_quality;

	width_multiply = src.width_multiply;
	height_multiply = src.height_multiply;

	override_bind_flags = src.override_bind_flags;
	override_misc_flags = src.override_misc_flags;

	bind_flags = src.bind_flags;
	misc_flags = src.misc_flags;
	uav_counter = src.uav_counter;

	initial_data = src.initial_data;
	initial_data_size = src.initial_data_size;
}

// Returns 1 for definite dsv formats
// Returns 2 for typeless variants of dsv formats (have a stencil buffer)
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

// Transfer a resource from one device to another. First came across this
// possibility in DOAXVV where showing the news creates a new temporary device
// & context, and due to another bug [Constants] would be re-run, which allowed
// certain mods to copy one resource to another crashing the game. For that
// game we want to disallow re-running [Constants], but the possibility of
// running into more of these issues remains, particularly given that many
// games tend to create & destroy devices on startup where we would actually
// prefer the final device to own resources (in contrast to DOAXVV where we
// want the first device to remain the owner). This attempts to transfer
// resources between devices on demand so that whichever device is currently in
// use will own the resources, however this is very slow and if it ever crops
// up in a fast path we'd need to look for ways to avoid this.
//
// This does not handle all edge cases (depth buffers, dynamic destinations and
// MSAA are not supported by UpdateSubresource), and knowing DirectX there will
// probably be more undocumented surprise combinations that don't work either.
//
// TODO: Refactor this - the four cases are very similar with some differences
//
static ID3D11Resource * inter_device_resource_transfer(ID3D11Device *dst_dev, ID3D11DeviceContext *dst_ctx, ID3D11Resource *src_res, wstring *name)
{
	ID3D11Device *src_dev = nullptr;
	ID3D11DeviceContext *src_ctx = nullptr;
	ID3D11Resource *stg_res = nullptr;
	ID3D11Resource *dtg_res = nullptr;
	ID3D11Resource *dst_res = nullptr;
	D3D11_RESOURCE_DIMENSION dimension;
	D3D11_MAPPED_SUBRESOURCE src_map;
	UINT item, level, index;
	const char *reason = "";

	Profiling::inter_device_copies++;

	// Not really anything sensible we can do with the resource creation
	// mode in the general case here as yet - if we copy via the CPU we
	// will lose the 2nd perspective, but we have no way to even know if
	// one even exists. Tbh we might be
	// better off just trying to avoid getting down this code path - maybe
	// just discarding resources for re-substantiation and re-running
	// Contants will be sufficient in most cases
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
			ID3D11Buffer *buf = (ID3D11Buffer*)src_res;
			D3D11_BUFFER_DESC buf_desc;
			buf->GetDesc(&buf_desc);

			reason = "Dynamic Buffers unsupported\n";
			if (buf_desc.Usage == D3D11_USAGE_DYNAMIC)
				goto err;
			if (buf_desc.Usage == D3D11_USAGE_IMMUTABLE)
				buf_desc.Usage = D3D11_USAGE_DEFAULT;

			dst_dev->CreateBuffer(&buf_desc, nullptr, (ID3D11Buffer**)&dst_res);
			if (!dst_res) {
				reason = "Error creating final destination Buffer\n";
				LogResourceDesc(&buf_desc);
				goto err;
			}

			buf_desc.Usage = D3D11_USAGE_STAGING;
			buf_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			buf_desc.BindFlags = 0;
			src_dev->CreateBuffer(&buf_desc, nullptr, (ID3D11Buffer**)&stg_res);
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
			ID3D11Texture1D *tex1d = (ID3D11Texture1D*)src_res;
			D3D11_TEXTURE1D_DESC tex1d_desc;
			tex1d->GetDesc(&tex1d_desc);

			reason = "Dynamic Texture1Ds unsupported\n";
			if (tex1d_desc.Usage == D3D11_USAGE_DYNAMIC)
				goto err;
			if (tex1d_desc.Usage == D3D11_USAGE_IMMUTABLE)
				tex1d_desc.Usage = D3D11_USAGE_DEFAULT;

			// It's not clear to me from the UpdateSubresource documentation if the
			// reason depth/stencil buffers aren't supported is down to the bind flags,
			// or the format... For now, erring on the side of throwing an error either
			// way, but trying to continue if it is just the format
			if ((tex1d_desc.BindFlags & D3D11_BIND_DEPTH_STENCIL)) {
				reason = "depth/stencil buffers unsupported";
				goto err;
			}
			if (is_dsv_format(tex1d_desc.Format) > 0) {
				LogOverlayW(LOG_NOTICE, L"Inter-device transfer of [%ls] with depth/stencil format %S may or may not work. Please report success/failure.\n",
						name->c_str(), TexFormatStr(tex1d_desc.Format));
			}

			dst_dev->CreateTexture1D(&tex1d_desc, nullptr, (ID3D11Texture1D**)&dst_res);
			if (!dst_res) {
				reason = "Error creating final destination Texture1D\n";
				LogResourceDesc(&tex1d_desc);
				goto err;
			}

			tex1d_desc.Usage = D3D11_USAGE_STAGING;
			tex1d_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			tex1d_desc.BindFlags = 0;
			tex1d_desc.MiscFlags &= ~D3D11_RESOURCE_MISC_GENERATE_MIPS;
			src_dev->CreateTexture1D(&tex1d_desc, nullptr, (ID3D11Texture1D**)&stg_res);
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
			ID3D11Texture2D *tex2d = (ID3D11Texture2D*)src_res;
			D3D11_TEXTURE2D_DESC tex2d_desc;
			tex2d->GetDesc(&tex2d_desc);

			reason = "Dynamic Texture2Ds unsupported\n";
			if (tex2d_desc.Usage == D3D11_USAGE_DYNAMIC)
				goto err;
			if (tex2d_desc.Usage == D3D11_USAGE_IMMUTABLE)
				tex2d_desc.Usage = D3D11_USAGE_DEFAULT;

			if (tex2d_desc.SampleDesc.Count > 1) {
				// Not sure how to handle this one - I'd be surprised if it works for map/unmap
				// and while we can resolve MSAA (for supported formats) on the source device,
				// what do we do to restore the lost samples on the destination?
				reason = "MSAA resources unsupported";
				goto err;
			}

			// It's not clear to me from the UpdateSubresource documentation if the
			// reason depth/stencil buffers aren't supported is down to the bind flags,
			// or the format... For now, erring on the side of throwing an error either
			// way, but trying to continue if it is just the format
			if ((tex2d_desc.BindFlags & D3D11_BIND_DEPTH_STENCIL)) {
				reason = "depth/stencil buffers unsupported";
				goto err;
			}
			if (is_dsv_format(tex2d_desc.Format) > 0) {
				LogOverlayW(LOG_NOTICE, L"Inter-device transfer of [%ls] with depth/stencil format %S may or may not work. Please report success/failure.\n",
						name->c_str(), TexFormatStr(tex2d_desc.Format));
			}

			dst_dev->CreateTexture2D(&tex2d_desc, nullptr, (ID3D11Texture2D**)&dst_res);
			if (!dst_res) {
				reason = "Error creating final destination Texture2D\n";
				LogResourceDesc(&tex2d_desc);
				goto err;
			}

			tex2d_desc.Usage = D3D11_USAGE_STAGING;
			tex2d_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			tex2d_desc.BindFlags = 0;
			tex2d_desc.MiscFlags &= ~D3D11_RESOURCE_MISC_GENERATE_MIPS;
			src_dev->CreateTexture2D(&tex2d_desc, nullptr, (ID3D11Texture2D**)&stg_res);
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
			ID3D11Texture3D *tex3d = (ID3D11Texture3D*)src_res;
			D3D11_TEXTURE3D_DESC tex3d_desc;
			tex3d->GetDesc(&tex3d_desc);

			reason = "Dynamic Texture3Ds unsupported\n";
			if (tex3d_desc.Usage == D3D11_USAGE_DYNAMIC)
				goto err;
			if (tex3d_desc.Usage == D3D11_USAGE_IMMUTABLE)
				tex3d_desc.Usage = D3D11_USAGE_DEFAULT;

			dst_dev->CreateTexture3D(&tex3d_desc, nullptr, (ID3D11Texture3D**)&dst_res);
			if (!dst_res) {
				reason = "Error creating final destination Texture3D\n";
				LogResourceDesc(&tex3d_desc);
				goto err;
			}

			tex3d_desc.Usage = D3D11_USAGE_STAGING;
			tex3d_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			tex3d_desc.BindFlags = 0;
			tex3d_desc.MiscFlags &= ~D3D11_RESOURCE_MISC_GENERATE_MIPS;
			src_dev->CreateTexture3D(&tex3d_desc, nullptr, (ID3D11Texture3D**)&stg_res);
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

	// Check for device mismatches and handle via expiring cached
	// resources, flagging for re-substantiation and/or performing
	// inter-device transfers if necessary. We cache the device rather than
	// querying it from the resource via GetDevice(), because if ReShade is
	// in use GetDevice() will return the real device, but we will compare
	// it with the ReShade device and think there has been a device swap
	// when there has not been.
	if (device == mOrigDevice1)
		return;

	// Attempt to transfer resource to new device by staging to the CPU and
	// back. Rather slow, but ensures the contents are up to date.
	// TODO: Search other custom resources for references to this resource
	//       and update those. Not urgent as yet, but will be important if
	//       we allow the === and !== operators to check if one custom
	//       resource matches another.
	// TODO: Track if resource is dirty (used as render/depth target/UAV,
	//       ever assigned or copied to) and re-substantiate if clean.
	// TODO: Use sharable resources to skip copy back to CPU (limited to 2D
	//       non-mip-mapped resources)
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
		// Inter-device copy failed / skipped. Flag resource for
		// re-substantiation (if possible for this resource):
		is_null = true;
	}
}
