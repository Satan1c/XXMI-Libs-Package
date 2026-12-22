#include "Platform/Windows/Os/System.h"
#include <cwchar>
#include <cwctype>
#include <dxgi.h>
#include <wincodec.h>
#include <windows.h>

struct HresultEntry {
	HRESULT code;
	const wchar_t *name;
	const wchar_t *text;
};

// Codes that custom resource loading and creation can return.
// Win32 codes use the Win32 name.
// E_ACCESSDENIED has the same value as the Win32 one, so it is listed once.
static const HresultEntry hresult_table[] = {
	{ E_INVALIDARG, L"E_INVALIDARG", L"invalid argument" },
	{ E_OUTOFMEMORY, L"E_OUTOFMEMORY", L"out of memory" },
	{ E_FAIL, L"E_FAIL", L"unspecified failure" },
	{ E_NOTIMPL, L"E_NOTIMPL", L"not implemented" },
	{ E_ACCESSDENIED, L"E_ACCESSDENIED", L"access denied" },
	{ HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), L"ERROR_FILE_NOT_FOUND", L"file not found" },
	{ HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND), L"ERROR_PATH_NOT_FOUND", L"folder in the path not found" },
	{ HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION), L"ERROR_SHARING_VIOLATION", L"file is in use by another program" },
	{ HRESULT_FROM_WIN32(ERROR_HANDLE_EOF), L"ERROR_HANDLE_EOF", L"file ended unexpectedly" },
	{ HRESULT_FROM_WIN32(ERROR_INVALID_DATA), L"ERROR_INVALID_DATA", L"file content is invalid or corrupt" },
	{ HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED), L"ERROR_NOT_SUPPORTED", L"not supported" },
	{ HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE), L"ERROR_FILE_TOO_LARGE", L"file is too large" },
	{ HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW), L"ERROR_ARITHMETIC_OVERFLOW", L"size calculation overflowed, the dimensions are too large" },
	{ WINCODEC_ERR_UNKNOWNIMAGEFORMAT, L"WINCODEC_ERR_UNKNOWNIMAGEFORMAT", L"unknown or unsupported image format" },
	{ WINCODEC_ERR_COMPONENTNOTFOUND, L"WINCODEC_ERR_COMPONENTNOTFOUND", L"no decoder found for this file type" },
	{ WINCODEC_ERR_BADIMAGE, L"WINCODEC_ERR_BADIMAGE", L"image data is corrupt" },
	{ WINCODEC_ERR_BADHEADER, L"WINCODEC_ERR_BADHEADER", L"image header is invalid" },
	{ WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT, L"WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT", L"unsupported pixel format" },
	{ DXGI_ERROR_DEVICE_REMOVED, L"DXGI_ERROR_DEVICE_REMOVED", L"the graphics device was removed" },
	{ DXGI_ERROR_DEVICE_HUNG, L"DXGI_ERROR_DEVICE_HUNG", L"the graphics device stopped responding" },
	{ DXGI_ERROR_DEVICE_RESET, L"DXGI_ERROR_DEVICE_RESET", L"the graphics device was reset" },
	{ DXGI_ERROR_INVALID_CALL, L"DXGI_ERROR_INVALID_CALL", L"invalid call to the graphics API" },
	{ DXGI_ERROR_UNSUPPORTED, L"DXGI_ERROR_UNSUPPORTED", L"not supported by the graphics device" },
};

static const HresultEntry *FindEntry(const HRESULT hr)
{
	for (const HresultEntry &entry : hresult_table) {
		if (entry.code == hr)
			return &entry;
	}

	return nullptr;
}

static std::wstring FormatHex(const HRESULT hr)
{
	wchar_t hex[16];

	swprintf_s(hex, L"0x%08X", static_cast<unsigned>(hr));

	return hex;
}

// US English only: localised text could be cut off by the narrow %ls logging.
static std::wstring SystemMessageText(const HRESULT hr)
{
	// Win32 errors wrapped in an HRESULT are looked up by their plain code.
	const DWORD id = (HRESULT_FACILITY(hr) == FACILITY_WIN32) ? HRESULT_CODE(hr) : static_cast<DWORD>(hr);
	wchar_t text[512];

	const DWORD len = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
			nullptr, id, MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), text, ARRAYSIZE(text), nullptr);
	if (!len)
		return L"";

	std::wstring result(text, len);

	while (!result.empty() && (std::iswspace(result.back()) || result.back() == L'.'))
		result.pop_back();

	if (result.size() > 1 && std::iswupper(result[0]) && std::iswlower(result[1]))
		result[0] = std::towlower(result[0]);

	return result;
}

std::wstring DescribeHresult(const HRESULT hr)
{
	const HresultEntry *entry = FindEntry(hr);
	if (entry)
		return std::wstring(entry->text) + L" (" + entry->name + L", " + FormatHex(hr) + L")";

	std::wstring text = SystemMessageText(hr);
	if (text.empty())
		text = L"unknown error";

	return text + L" (" + FormatHex(hr) + L")";
}

HMODULE migoto_handle = nullptr;
