#include "platform/mapping.hpp"

#include "platform/file.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace nfs::platform {

MappedFile::MappedFile(void* address, std::size_t size)
    : m_address(address), m_size(size)
{
}

MappedFile::~MappedFile()
{
    close();
}

MappedFile::MappedFile(MappedFile&& other) noexcept
    : m_address(other.m_address), m_size(other.m_size)
{
    other.m_address = nullptr;
    other.m_size = 0;
}

MappedFile& MappedFile::operator=(MappedFile&& other) noexcept
{
    if (this != &other)
    {
        close();
        m_address = other.m_address;
        m_size = other.m_size;
        other.m_address = nullptr;
        other.m_size = 0;
    }
    return *this;
}

std::optional<MappedFile> MappedFile::map(const File& file, Access access, std::string& error)
{
    if (!file.valid())
    {
        error = "cannot map a closed file";
        return std::nullopt;
    }

    const std::uint64_t fileSize = file.size(error);
    if (fileSize == 0)
    {
        if (error.empty())
        {
            error = "cannot map an empty file";
        }
        return std::nullopt;
    }

    if (fileSize > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()))
    {
        error = "cannot map a file larger than the address space";
        return std::nullopt;
    }

    const std::size_t size = static_cast<std::size_t>(fileSize);

#ifdef _WIN32
    const intptr_t osHandle = _get_osfhandle(file.nativeHandle());
    if (osHandle == -1)
    {
        error = "cannot map a file without a valid OS handle";
        return std::nullopt;
    }

    const DWORD protect = access == Access::ReadOnly ? PAGE_READONLY : PAGE_READWRITE;
    HANDLE mapping = CreateFileMappingW(reinterpret_cast<HANDLE>(osHandle), nullptr, protect, 0, 0, nullptr);
    if (mapping == nullptr)
    {
        error = "CreateFileMapping failed: " + std::system_category().message(static_cast<int>(GetLastError()));
        return std::nullopt;
    }

    const DWORD desiredAccess = access == Access::ReadOnly ? FILE_MAP_READ : FILE_MAP_WRITE;
    void* address = MapViewOfFile(mapping, desiredAccess, 0, 0, 0);
    const DWORD mapError = GetLastError();
    CloseHandle(mapping);

    if (address == nullptr)
    {
        error = "MapViewOfFile failed: " + std::system_category().message(static_cast<int>(mapError));
        return std::nullopt;
    }

    return MappedFile(address, size);
#else
    const int protection = access == Access::ReadOnly ? PROT_READ : (PROT_READ | PROT_WRITE);
    void* address = ::mmap(nullptr, size, protection, MAP_SHARED, file.nativeHandle(), 0);
    if (address == MAP_FAILED)
    {
        error = "mmap failed: " + std::system_category().message(errno);
        return std::nullopt;
    }

    return MappedFile(address, size);
#endif
}

std::span<std::byte> MappedFile::bytes()
{
    return {static_cast<std::byte*>(m_address), m_size};
}

std::span<const std::byte> MappedFile::bytes() const
{
    return {static_cast<const std::byte*>(m_address), m_size};
}

std::size_t MappedFile::size() const
{
    return m_size;
}

bool MappedFile::valid() const
{
    return m_address != nullptr;
}

void MappedFile::close()
{
    if (m_address == nullptr)
    {
        return;
    }

#ifdef _WIN32
    UnmapViewOfFile(m_address);
#else
    ::munmap(m_address, m_size);
#endif

    m_address = nullptr;
    m_size = 0;
}

}
