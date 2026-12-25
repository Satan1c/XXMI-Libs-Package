#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace xxmi::core {

// The bytes of a sound file, as a sound stream reads them.
class ByteSource {
public:
	virtual ~ByteSource() = default;

	[[nodiscard]] virtual uint64_t Size() const = 0;

	// Returns fewer bytes than asked only where the file ends, and throws a std::exception if the read fails.
	virtual size_t ReadAt(uint64_t offset, void *buffer, size_t bytes) = 0;
};

// Throws a std::exception whose text says why the file does not open.
std::unique_ptr<ByteSource> OpenFileBytes(const std::wstring &path);

}
