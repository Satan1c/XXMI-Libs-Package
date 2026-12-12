#include "../../../Script/Ini/IniConfig.h"

#include <cstdio>
#include <memory>
#include <share.h>

bool IniConfig::ReadFile(const std::filesystem::path& path, std::string& buffer)
{
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;

    File file(_wfsopen(path.c_str(), L"rb", _SH_DENYWR), &std::fclose);

    if (!file)
        return false;

    // Determine file size.
    if (_fseeki64(file.get(), 0, SEEK_END) != 0)
        return false;

    const auto file_size = _ftelli64(file.get());

    if (file_size < 0 ||
        static_cast<unsigned long long>(file_size) > buffer.max_size())
        return false;

    if (_fseeki64(file.get(), 0, SEEK_SET) != 0)
        return false;

    // Read the entire file into a contiguous buffer.
    const auto size = static_cast<std::size_t>(file_size);

    buffer.resize(size);

    if (size != 0) {
        const auto bytes_read = std::fread(buffer.data(), 1, size, file.get());

        if (bytes_read != size || std::ferror(file.get())) {
            buffer.clear();
            return false;
        }
    }

    return true;
}
