#include "Graphics/DirectX11/Shaders/ShaderCache.h"
#include <algorithm>
#include <cstring>
#include <windows.h>
#include "Core/Logging/log.h"
#include <string>
#include <vector>
#include "Graphics/DirectX11/globals.h"
#include "Core/ShaderText.h"

using xxmi::core::BLOB_STORE_METADATA_MAX;
using xxmi::core::blob_store_range_valid;

BlobStore::~BlobStore()
{
	close();
}

bool BlobStore::set_path(const wchar_t *new_path)
{
	const wchar_t *next = new_path ? new_path : L"";
	if (path == next)
		return false;

	// A device reset or cache wipe closes the handle and will re-open the new path lazily:
	close();
	path = next;
	return true;
}

bool BlobStore::is_open() const
{
	return f != INVALID_HANDLE_VALUE;
}

void BlobStore::close()
{
	if (f != INVALID_HANDLE_VALUE) {
		CloseHandle(f);
		f = INVALID_HANDLE_VALUE;
	}
	window.clear();
	window_valid = false;
	blob_logical_end = 0;
}

bool BlobStore::ensure_open(const bool create)
{
	if (f != INVALID_HANDLE_VALUE)
		return true;
	if (path.empty())
		return false;

	f = CreateFile(path.c_str(),
			GENERIC_READ | GENERIC_WRITE,
			FILE_SHARE_READ | FILE_SHARE_WRITE, 0,
			create ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) {
		LogWarning("BlobStore: ensure_open(%S, create=%d) FAILED (last error %u)\n",
				path.c_str(), static_cast<int>(create), static_cast<unsigned>(GetLastError()));
		return false;
	}
	return true;
}

bool BlobStore::validate(const uint64_t expected_size) const
{
	if (expected_size > INT64_MAX || expected_size % block_alignment())
		return false;
	if (!expected_size)
		return true;

	HANDLE h = CreateFile(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE)
		return false;

	LARGE_INTEGER size;
	const bool ok = !!GetFileSizeEx(h, &size)
		&& static_cast<uint64_t>(size.QuadPart) >= expected_size;
	CloseHandle(h);

	return ok;
}

void BlobStore::set_logical_end(const uint64_t end)
{
	if (end != blob_logical_end)
		window_valid = false;
	blob_logical_end = end;
}

uint64_t BlobStore::logical_end() const
{
	return blob_logical_end;
}

bool BlobStore::append(const uint8_t *data, const size_t size, uint64_t *out_offset)
{
	static const uint8_t zeros[block_alignment()] = { 0 };

	if (!size || size > UINT32_MAX || blob_logical_end > INT64_MAX - static_cast<uint64_t>(size) - block_alignment()
	 || blob_logical_end % block_alignment())
		return false;

	if (!ensure_open(true))
		return false;

	// Blocks are padded up to a 4KiB boundary so every block always starts at a 4KiB aligned offset:
	const uint64_t block_size = (size + block_alignment() - 1)
			& ~static_cast<uint64_t>(block_alignment() - 1);
	const uint64_t offset = blob_logical_end;
	size_t pad = static_cast<size_t>(block_size - size);

	LARGE_INTEGER li;
	li.QuadPart = static_cast<LONGLONG>(offset);
	if (!SetFilePointerEx(f, li, nullptr, FILE_BEGIN)) {
		LogWarning("BlobStore: append SetFilePointerEx(%Iu) FAILED (last error %u)\n",
				static_cast<uint64_t>(offset), static_cast<unsigned>(GetLastError()));
		return false;
	}

	DWORD wrote;
	if (size && (!WriteFile(f, data, static_cast<DWORD>(size), &wrote, nullptr) || wrote != size)) {
		LogWarning("BlobStore: append WriteFile(%Iu) FAILED (last error %u)\n",
				static_cast<uint64_t>(size), static_cast<unsigned>(GetLastError()));
		return false;
	}

	while (pad) {
		const size_t chunk = (std::min)(pad, sizeof(zeros));
		if (!WriteFile(f, zeros, static_cast<DWORD>(chunk), &wrote, nullptr) || wrote != chunk) {
			LogWarning("BlobStore: append pad WriteFile FAILED (last error %u)\n",
					static_cast<unsigned>(GetLastError()));
			return false;
		}
		pad -= chunk;
	}

	blob_logical_end = offset + block_size;
	window_start = offset;
	window_valid = false;
	*out_offset = offset;
	return true;
}

bool BlobStore::read_exact(const uint64_t offset, const uint32_t size, uint8_t *dst)
{
	if (!ensure_open(false)) {
		LogWarning("BlobStore: read open FAILED (offset %Iu size %u)\n",
				static_cast<uint64_t>(offset), size);

		return false;
	}

	LARGE_INTEGER li;

	li.QuadPart = static_cast<LONGLONG>(offset);

	if (!SetFilePointerEx(f, li, nullptr, FILE_BEGIN)) {
		LogWarning("BlobStore: read SetFilePointerEx(%Iu) FAILED (last error %u)\n",
				static_cast<uint64_t>(offset), static_cast<unsigned>(GetLastError()));

		return false;
	}

	uint32_t done = 0;

	while (done < size) {
		const DWORD chunk = (std::min<DWORD>)(size - done, exact_read_chunk_size());
		DWORD got = 0;
		const BOOL ok = ReadFile(f, dst + done, chunk, &got, nullptr);

		if (!ok || !got) {
			const DWORD error = ok ? ERROR_HANDLE_EOF : GetLastError();

			LogWarning("BlobStore: exact read failed (%u bytes at %Iu, last error %u)\n",
					chunk, offset + done, static_cast<unsigned>(error));

			return false;
		}

		done += got;
	}

	return true;
}

bool BlobStore::read(const uint64_t offset, const uint32_t size, uint8_t *dst)
{
	if (!size)
		return true;
	if (!dst || !blob_store_range_valid(offset, size, blob_logical_end) || offset > INT64_MAX)
		return false;

	if (read_policy == ReadPolicy::Exact)
		return read_exact(offset, size, dst);

	// The most recently read blocks stay in the window,
	// so re-reads of a block during the same session (e.g.
	// after a config reload re-linked the command lists) are served straight from memory:
	if (window_valid && offset >= window_start
	 && blob_store_range_valid(offset - window_start, size, window.size())) {
		memcpy(dst, window.data() + static_cast<size_t>(offset - window_start), size);
		return true;
	}

	if (!ensure_open(false)) {
		LogWarning("BlobStore: read open FAILED (offset %Iu size %u)\n",
				static_cast<uint64_t>(offset), size);
		return false;
	}

	LARGE_INTEGER li;
	li.QuadPart = static_cast<LONGLONG>(offset);
	if (!SetFilePointerEx(f, li, nullptr, FILE_BEGIN)) {
		LogWarning("BlobStore: read SetFilePointerEx(%Iu) FAILED (last error %u)\n",
				static_cast<uint64_t>(offset), static_cast<unsigned>(GetLastError()));
		return false;
	}

	DWORD got;

	// Exact reads avoid copying on-disk padding on isolated requests:
	const uint64_t want = size;
	const uint64_t ahead = read_ahead;

	// Nearby forward misses get speculative read-ahead.
	// Random traffic can also satisfy this heuristic; the configured target bounds that extra I/O.
	// The boundary itself is included so contiguous requests continue reading ahead:
	const bool forward = window_valid && offset >= window_start
			&& (offset - window_start) <= (std::max)(static_cast<uint64_t>(window.size()), ahead);

	// The range check proves the remaining bytes are >= size,
	// so neither the read-ahead target nor EOF can truncate the request, including when ahead is zero:
	const size_t to_read = static_cast<size_t>((std::min)(forward ? (std::max)(want, ahead) : want,
			blob_logical_end - offset));
	window.resize(to_read);
	if (!ReadFile(f, window.data(), static_cast<DWORD>(to_read), &got, nullptr) || got != to_read) {
		LogWarning("BlobStore: read ReadFile(%Iu@%Iu) FAILED (last error %u)\n",
				static_cast<uint64_t>(to_read), static_cast<uint64_t>(offset), static_cast<unsigned>(GetLastError()));
		window_valid = false;
		return false;
	}

	window_start = offset;
	window_valid = true;

	memcpy(dst, window.data(), size);
	return true;
}

bool blob_store_metadata_write(const wchar_t *path, const void *data, const size_t size)
{
	if (size > BLOB_STORE_METADATA_MAX)
		return false;

	std::wstring tmp(path);
	tmp += L".tmp";

	HANDLE f = CreateFile(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) {
		LogWarning("BlobStore: metadata write create %S FAILED (last error %u)\n",
				tmp.c_str(), static_cast<unsigned>(GetLastError()));
		return false;
	}

	DWORD written = 0;
	bool ok = !size || (WriteFile(f, data, static_cast<DWORD>(size), &written, nullptr) && written == size);
	if (ok)
		ok = !!FlushFileBuffers(f);
	CloseHandle(f);

	if (!ok) {
		LogWarning("BlobStore: metadata write to %S FAILED (size=%Iu, last error %u)\n",
				tmp.c_str(), size, static_cast<unsigned>(GetLastError()));
		DeleteFile(tmp.c_str());
		return false;
	}

	if (!MoveFileEx(tmp.c_str(), path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
		LogWarning("BlobStore: metadata rename %S -> %S FAILED (last error %u)\n",
				tmp.c_str(), path, static_cast<unsigned>(GetLastError()));
		return false;
	}
	return true;
}

bool blob_store_metadata_read(const wchar_t *path, std::vector<uint8_t> *out)
{
	out->clear();

	HANDLE f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE)
		return false;

	LARGE_INTEGER size;
	DWORD read_bytes = 0;
	bool ok = false;

	if (GetFileSizeEx(f, &size) && size.QuadPart >= 0 && static_cast<uint64_t>(size.QuadPart) <= BLOB_STORE_METADATA_MAX) {
		out->resize(static_cast<size_t>(size.QuadPart));
		ok = out->empty() || (ReadFile(f, out->data(), static_cast<DWORD>(out->size()), &read_bytes, nullptr)
				&& read_bytes == out->size());
	}

	CloseHandle(f);

	if (!ok)
		LogWarning("BlobStore: metadata read %S FAILED (last error %u)\n", path, static_cast<unsigned>(GetLastError()));

	return ok;
}

void blob_store_delete(const wchar_t *path)
{
	if (DeleteFile(path))
		return;

	const DWORD err = GetLastError();
	if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND)
		LogWarning("BlobStore: delete %S FAILED (last error %u) - stale file will remain\n",
				path, static_cast<unsigned>(err));
}

static xxmi::core::ShaderFixesIndex shader_fixes_index;

static bool scan_shader_fixes(std::vector<std::wstring> &file_names)
{
	wchar_t pattern[MAX_PATH];
	WIN32_FIND_DATA find_data;

	swprintf_s(pattern, MAX_PATH, L"%ls\\*", G->shaders.SHADER_PATH);
	HANDLE find = FindFirstFile(pattern, &find_data);
	if (find == INVALID_HANDLE_VALUE) {
		LogInfo("ShaderFixes index: unable to list %ls, error %u\n", G->shaders.SHADER_PATH, GetLastError());
		return false;
	}

	do {
		file_names.push_back(find_data.cFileName);
	} while (FindNextFile(find, &find_data));
	FindClose(find);

	return true;
}

void RebuildShaderFixesIndex()
{
	std::vector<std::wstring> file_names;

	shader_fixes_index.BeginRebuild();
	if (G->shaders.SHADER_PATH[0] && scan_shader_fixes(file_names)) {
		shader_fixes_index.Rebuild(file_names);
		LogInfo("ShaderFixes index: %Iu entries\n", shader_fixes_index.Size());
		return;
	}

	shader_fixes_index.Invalidate();
	LogInfo("ShaderFixes index unavailable, probing the file system for each shader\n");
}

bool ShaderFixesMayContain(const wchar_t *path)
{
	return shader_fixes_index.MayContain(path);
}

void ShaderFixesIndexAdd(const wchar_t *path)
{
	shader_fixes_index.Add(path);
}
