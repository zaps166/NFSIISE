#include "platform/file.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace nfs::platform {

namespace {

std::string errnoMessage(const char* operation)
{
    return std::string(operation) + " failed: " + std::string(std::strerror(errno));
}

#ifdef _WIN32
int openFlags(FileMode mode, FileCreate create)
{
    int flags = 0;
    switch (mode)
    {
    case FileMode::Read:
        flags = _O_RDONLY;
        break;
    case FileMode::Write:
        flags = _O_WRONLY;
        break;
    case FileMode::ReadWrite:
        flags = _O_RDWR;
        break;
    }

    flags |= _O_BINARY;

    switch (create)
    {
    case FileCreate::OpenExisting:
        break;
    case FileCreate::CreateNew:
        flags |= _O_CREAT | _O_EXCL;
        break;
    case FileCreate::CreateOrTruncate:
        flags |= _O_CREAT | _O_TRUNC;
        break;
    }

    return flags;
}
#else
int openFlags(FileMode mode, FileCreate create)
{
    int flags = 0;
    switch (mode)
    {
    case FileMode::Read:
        flags = O_RDONLY;
        break;
    case FileMode::Write:
        flags = O_WRONLY;
        break;
    case FileMode::ReadWrite:
        flags = O_RDWR;
        break;
    }

    flags |= O_CLOEXEC;

    switch (create)
    {
    case FileCreate::OpenExisting:
        break;
    case FileCreate::CreateNew:
        flags |= O_CREAT | O_EXCL;
        break;
    case FileCreate::CreateOrTruncate:
        flags |= O_CREAT | O_TRUNC;
        break;
    }

    return flags;
}
#endif

}

File::File(int fd)
    : m_fd(fd)
{
}

File::~File()
{
    close();
}

File::File(File&& other) noexcept
    : m_fd(other.m_fd)
{
    other.m_fd = -1;
}

File& File::operator=(File&& other) noexcept
{
    if (this != &other)
    {
        close();
        m_fd = other.m_fd;
        other.m_fd = -1;
    }
    return *this;
}

std::optional<File> File::open(const std::filesystem::path& path, FileMode mode, FileCreate create, std::string& error)
{
    const int flags = openFlags(mode, create);

#ifdef _WIN32
    const int fd = _wopen(path.wstring().c_str(), flags, _S_IREAD | _S_IWRITE);
#else
    const int fd = ::open(path.c_str(), flags, 0666);
#endif

    if (fd < 0)
    {
        error = errnoMessage("open");
        error += " (";
        error += path.string();
        error += ')';
        return std::nullopt;
    }

    return File(fd);
}

std::int64_t File::read(std::span<std::byte> buffer, std::string& error)
{
    if (m_fd < 0)
    {
        error = "read failed: file is closed";
        return -1;
    }
    if (buffer.empty())
    {
        return 0;
    }

#ifdef _WIN32
    const std::size_t limit = std::numeric_limits<unsigned int>::max();
    const unsigned int size = static_cast<unsigned int>(std::min(buffer.size(), limit));
    const int result = _read(m_fd, buffer.data(), size);
#else
    const std::size_t limit = static_cast<std::size_t>(std::numeric_limits<ssize_t>::max());
    const std::size_t size = std::min(buffer.size(), limit);
    const ssize_t result = ::read(m_fd, buffer.data(), size);
#endif

    if (result < 0)
    {
        error = errnoMessage("read");
        return -1;
    }

    return static_cast<std::int64_t>(result);
}

std::int64_t File::write(std::span<const std::byte> buffer, std::string& error)
{
    if (m_fd < 0)
    {
        error = "write failed: file is closed";
        return -1;
    }
    if (buffer.empty())
    {
        return 0;
    }

#ifdef _WIN32
    const std::size_t limit = std::numeric_limits<unsigned int>::max();
    const unsigned int size = static_cast<unsigned int>(std::min(buffer.size(), limit));
    const int result = _write(m_fd, buffer.data(), size);
#else
    const std::size_t limit = static_cast<std::size_t>(std::numeric_limits<ssize_t>::max());
    const std::size_t size = std::min(buffer.size(), limit);
    const ssize_t result = ::write(m_fd, buffer.data(), size);
#endif

    if (result < 0)
    {
        error = errnoMessage("write");
        return -1;
    }

    return static_cast<std::int64_t>(result);
}

std::int64_t File::seek(std::int64_t offset, SeekOrigin origin, std::string& error)
{
    if (m_fd < 0)
    {
        error = "seek failed: file is closed";
        return -1;
    }

    int whence = SEEK_SET;

    switch (origin)
    {
    case SeekOrigin::Begin:
        whence = SEEK_SET;
        break;
    case SeekOrigin::Current:
        whence = SEEK_CUR;
        break;
    case SeekOrigin::End:
        whence = SEEK_END;
        break;
    }

#ifdef _WIN32
    const __int64 result = _lseeki64(m_fd, offset, whence);
#else
    const off_t result = ::lseek(m_fd, static_cast<off_t>(offset), whence);
#endif

    if (result < 0)
    {
        error = errnoMessage("seek");
        return -1;
    }

    return static_cast<std::int64_t>(result);
}

std::int64_t File::tell(std::string& error) const
{
    if (m_fd < 0)
    {
        error = "tell failed: file is closed";
        return -1;
    }

#ifdef _WIN32
    const __int64 result = _lseeki64(m_fd, 0, SEEK_CUR);
#else
    const off_t result = ::lseek(m_fd, 0, SEEK_CUR);
#endif

    if (result < 0)
    {
        error = errnoMessage("tell");
        return -1;
    }

    return static_cast<std::int64_t>(result);
}

std::uint64_t File::size(std::string& error) const
{
    if (m_fd < 0)
    {
        error = "size failed: file is closed";
        return 0;
    }

#ifdef _WIN32
    struct _stat64 info;
    if (_fstat64(m_fd, &info) != 0)
    {
        error = errnoMessage("fstat");
        return 0;
    }
#else
    struct stat info;
    if (::fstat(m_fd, &info) != 0)
    {
        error = errnoMessage("fstat");
        return 0;
    }
#endif

    if (info.st_size < 0)
    {
        error = "size failed: negative file size";
        return 0;
    }

    return static_cast<std::uint64_t>(info.st_size);
}

bool File::truncate(std::uint64_t newSize, std::string& error)
{
    if (m_fd < 0)
    {
        error = "truncate failed: file is closed";
        return false;
    }

#ifdef _WIN32
    if (newSize > static_cast<std::uint64_t>(std::numeric_limits<__int64>::max()))
    {
        error = "truncate failed: size out of range";
        return false;
    }
    if (_chsize_s(m_fd, static_cast<__int64>(newSize)) != 0)
    {
        error = errnoMessage("truncate");
        return false;
    }
#else
    if (newSize > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max()))
    {
        error = "truncate failed: size out of range";
        return false;
    }
    if (::ftruncate(m_fd, static_cast<off_t>(newSize)) != 0)
    {
        error = errnoMessage("truncate");
        return false;
    }
#endif

    return true;
}

void File::close()
{
    if (m_fd >= 0)
    {
#ifdef _WIN32
        _close(m_fd);
#else
        ::close(m_fd);
#endif
        m_fd = -1;
    }
}

bool File::valid() const
{
    return m_fd >= 0;
}

int File::nativeHandle() const
{
    return m_fd;
}

}
