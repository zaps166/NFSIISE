#include "win32/crt.hpp"

#include "abi/guest.hpp"
#include "win32/error.hpp"
#include "win32/path.hpp"

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <limits>
#include <string>

extern "C" {

void* malloc_wrap(std::int32_t size)
{
    if (size <= 0)
    {
        return nullptr;
    }
    return nfsGuestAlloc(static_cast<std::size_t>(static_cast<std::uint32_t>(size)));
}

void* calloc_wrap(std::int32_t count, std::int32_t size)
{
    if (count <= 0 || size <= 0)
    {
        return nullptr;
    }

    const std::uint64_t total = static_cast<std::uint64_t>(static_cast<std::uint32_t>(count)) * static_cast<std::uint64_t>(static_cast<std::uint32_t>(size));
    if (total > std::numeric_limits<std::size_t>::max())
    {
        return nullptr;
    }

    void* pointer = nfsGuestAlloc(static_cast<std::size_t>(total));
    if (pointer != nullptr)
    {
        std::memset(pointer, 0, static_cast<std::size_t>(total));
    }
    return pointer;
}

std::int32_t free_wrap(void* pointer)
{
#if NFS_WRAPPER_GUEST64
    /* The generated game calls Guest::freeHandle() directly on 64-bit. */
    (void)pointer;
#else
    std::free(pointer);
#endif
    return 0;
}

void* fopen_wrap(void* fileName, void* mode)
{
    if (fileName == nullptr || mode == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return nullptr;
    }

    const std::filesystem::path path = nfs::win32::resolvePath(nfs::win32::convertPath(static_cast<const char*>(fileName)));
    const std::string pathText = nfs::win32::pathToUtf8(path);
    return std::fopen(pathText.c_str(), static_cast<const char*>(mode));
}

std::int32_t fclose_wrap(void* file)
{
    if (file == nullptr)
    {
        return EOF;
    }

#if NFS_WRAPPER_GUEST64
    const std::uint32_t handle = nfsGuestAddr(file);
#endif
    const int result = std::fclose(static_cast<std::FILE*>(file));
#if NFS_WRAPPER_GUEST64
    if (result == 0 && handle != 0)
    {
        nfsGuestFree(handle);
    }
#endif
    return result;
}

std::int32_t fscanf_wrap(void* file, void* format, ...)
{
    if (file == nullptr || format == nullptr)
    {
        return EOF;
    }

    va_list arguments;
    va_start(arguments, format);
    const int result = std::vfscanf(static_cast<std::FILE*>(file), static_cast<const char*>(format), arguments);
    va_end(arguments);
    return result;
}

std::int32_t time_wrap(void* timer)
{
    const auto now = static_cast<std::int32_t>(std::time(nullptr));
    if (timer != nullptr)
    {
        *static_cast<std::int32_t*>(timer) = now;
    }
    return now;
}

}
