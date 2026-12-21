#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>

namespace nfs::platform {

enum class FileMode
{
    Read,
    Write,
    ReadWrite
};

enum class FileCreate
{
    OpenExisting,
    CreateNew,
    CreateOrTruncate
};

enum class SeekOrigin
{
    Begin,
    Current,
    End
};

class File
{
public:
    File() = default;
    ~File();

    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File(File&& other) noexcept;
    File& operator=(File&& other) noexcept;

    static std::optional<File> open(const std::filesystem::path& path, FileMode mode, FileCreate create, std::string& error);

    std::int64_t read(std::span<std::byte> buffer, std::string& error);
    std::int64_t write(std::span<const std::byte> buffer, std::string& error);
    std::int64_t seek(std::int64_t offset, SeekOrigin origin, std::string& error);
    std::int64_t tell(std::string& error) const;
    std::uint64_t size(std::string& error) const;
    bool truncate(std::uint64_t newSize, std::string& error);
    void close();

    bool valid() const;
    int nativeHandle() const;

private:
    explicit File(int fd);

    int m_fd = -1;
};

}
