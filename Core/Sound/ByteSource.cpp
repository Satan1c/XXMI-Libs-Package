#include "Core/Sound/ByteSource.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace xxmi::core {

namespace {

const char *describe_open_failure(const std::filesystem::path &path)
{
	std::error_code error;
	const bool exists = std::filesystem::exists(path, error);

	return exists || error ? "it could not be opened" : "it does not exist";
}

class FileBytes final : public ByteSource {
public:
	explicit FileBytes(const std::filesystem::path &path) :
		file(path, std::ios::binary)
	{
		if (!file)
			throw std::runtime_error(describe_open_failure(path));

		const std::streamoff end = file.seekg(0, std::ios::end).tellg();

		if (end < 0)
			throw std::runtime_error("its size could not be read");

		size = static_cast<uint64_t>(end);
	}

	[[nodiscard]] uint64_t Size() const override
	{
		return size;
	}

	size_t ReadAt(const uint64_t offset, void *buffer, const size_t bytes) override
	{
		if (offset >= size)
			return 0;

		const auto wanted = static_cast<std::streamsize>(std::min<uint64_t>(bytes, size - offset));

		file.clear();
		file.seekg(static_cast<std::streamoff>(offset));
		file.read(static_cast<char *>(buffer), wanted);

		// The size taken at the open promised these bytes.
		if (file.gcount() != wanted)
			throw std::runtime_error("it could not be read");

		return static_cast<size_t>(wanted);
	}

private:
	std::ifstream file;
	uint64_t size = 0;
};

}

std::unique_ptr<ByteSource> OpenFileBytes(const std::wstring &path)
{
	return std::make_unique<FileBytes>(std::filesystem::path(path));
}

}
