#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace nfs::platform {

class File;

class MappedFile
{
public:
    enum class Access
    {
        ReadOnly,
        ReadWrite
    };

    MappedFile() = default;
    ~MappedFile();

    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;
    MappedFile(MappedFile&& other) noexcept;
    MappedFile& operator=(MappedFile&& other) noexcept;

    static std::optional<MappedFile> map(const File& file, Access access, std::string& error);

    std::span<std::byte> bytes();
    std::span<const std::byte> bytes() const;
    std::size_t size() const;
    bool valid() const;
    void close();

private:
    MappedFile(void* address, std::size_t size);

    void* m_address = nullptr;
    std::size_t m_size = 0;
};

}
