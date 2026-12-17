#include "Platform/Windows/Sound/SoundWav.h"

#include "Core/Sound/WavDiagnosis.h"

#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace SoundEngine {

	// The headers are all that is judged, so the rest of the file is not read:
	constexpr DWORD head_size = 64 * 1024;

	static bool read_head(const std::wstring &path, std::vector<uint8_t> *head, DWORD *error)
	{
		HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
				OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		DWORD read = 0;

		if (file == INVALID_HANDLE_VALUE) {
			*error = GetLastError();
			return false;
		}

		head->resize(head_size);

		if (!ReadFile(file, head->data(), (DWORD)head->size(), &read, nullptr))
			*error = GetLastError();

		CloseHandle(file);
		head->resize(read);

		return !*error;
	}

	std::wstring wav_problem(const std::wstring &path)
	{
		std::vector<uint8_t> head;
		DWORD error = 0;
		wchar_t detail[64];

		if (!read_head(path, &head, &error)) {
			swprintf_s(detail, L"it cannot be read (error %u)", error);
			return detail;
		}

		return xxmi::core::DescribeWavProblem(head);
	}
}
