#include "win32/file.hpp"

#include "abi/handle.hpp"
#include "platform/file.hpp"
#include "win32/error.hpp"
#include "win32/path.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace {

struct FileHandle
{
    explicit FileHandle(nfs::platform::File&& opened)
        : file(std::move(opened))
    {
    }

    nfs::platform::File file;
    std::mutex mutex;
};

struct MappingHandle
{
    std::shared_ptr<FileHandle> file;
};

struct FindHandle
{
    std::filesystem::directory_iterator iterator;
    std::filesystem::directory_iterator end;
    std::string pattern;
};

void* invalidHandle()
{
    return reinterpret_cast<void*>(static_cast<std::intptr_t>(-1));
}

std::shared_ptr<FileHandle> acquireFile(void* handle)
{
    auto file = nfs::abi::HandleTable::acquireAs<FileHandle>(handle, nfs::abi::HandleType::File);
    if (!file)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
    }
    return file;
}

nfs::platform::FileMode modeFromAccess(std::uint32_t access)
{
    const std::uint32_t readWrite = (nfs::abi::GENERIC_READ | nfs::abi::GENERIC_WRITE);
    switch (access & readWrite)
    {
    case nfs::abi::GENERIC_READ:
        return nfs::platform::FileMode::Read;
    case nfs::abi::GENERIC_WRITE:
        return nfs::platform::FileMode::Write;
    default:
        return nfs::platform::FileMode::ReadWrite;
    }
}

std::optional<nfs::platform::File> openFile(const std::filesystem::path& path, nfs::platform::FileMode mode, std::uint32_t disposition, std::string& error)
{
    using nfs::platform::File;
    using nfs::platform::FileCreate;

    if (disposition == nfs::abi::CREATE_NEW)
    {
        return File::open(path, mode, FileCreate::CreateNew, error);
    }
    if (disposition == nfs::abi::CREATE_ALWAYS)
    {
        std::error_code ignored;
        std::filesystem::create_directories(path.parent_path(), ignored);
        return File::open(path, mode, FileCreate::CreateOrTruncate, error);
    }
    if (disposition == nfs::abi::OPEN_ALWAYS)
    {
        std::error_code existsError;
        if (std::filesystem::exists(path, existsError))
        {
            return File::open(path, mode, FileCreate::OpenExisting, error);
        }
        std::error_code ignored;
        std::filesystem::create_directories(path.parent_path(), ignored);
        return File::open(path, mode, FileCreate::CreateNew, error);
    }

    auto file = File::open(path, mode, FileCreate::OpenExisting, error);
    if (!file)
    {
        return std::nullopt;
    }

    if (disposition == nfs::abi::TRUNCATE_EXISTING)
    {
        if (mode == nfs::platform::FileMode::Read)
        {
            error = "cannot truncate a file opened for reading";
            return std::nullopt;
        }
        if (!file->truncate(0, error))
        {
            return std::nullopt;
        }
        if (file->seek(0, nfs::platform::SeekOrigin::Begin, error) < 0)
        {
            return std::nullopt;
        }
    }

    return file;
}

bool wildcardMatch(std::string_view text, std::string_view pattern)
{
    std::size_t textIndex = 0;
    std::size_t patternIndex = 0;
    std::size_t starIndex = std::string_view::npos;
    std::size_t starTextIndex = 0;

    auto lower = [](char character) {
        return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
    };

    while (textIndex < text.size())
    {
        if (patternIndex < pattern.size() && (pattern[patternIndex] == '?' || lower(pattern[patternIndex]) == lower(text[textIndex])))
        {
            ++textIndex;
            ++patternIndex;
        }
        else if (patternIndex < pattern.size() && pattern[patternIndex] == '*')
        {
            starIndex = patternIndex++;
            starTextIndex = textIndex;
        }
        else if (starIndex != std::string_view::npos)
        {
            patternIndex = starIndex + 1;
            textIndex = ++starTextIndex;
        }
        else
        {
            return false;
        }
    }

    while (patternIndex < pattern.size() && pattern[patternIndex] == '*')
    {
        ++patternIndex;
    }

    return patternIndex == pattern.size();
}

void fillFindData(const std::filesystem::directory_entry& entry, nfs::abi::Win32FindData* data)
{
    std::memset(data, 0, sizeof(*data));

    const std::string name = entry.path().filename().string();
    const std::size_t length = std::min(name.size(), static_cast<std::size_t>(nfs::abi::MAX_PATH - 1));
    std::memcpy(data->fileName, name.data(), length);
    data->fileName[length] = '\0';

    std::error_code error;
    if (entry.is_directory(error))
    {
        data->fileAttributes = nfs::abi::FILE_ATTRIBUTE_DIRECTORY;
        return;
    }

    data->fileAttributes = nfs::abi::FILE_ATTRIBUTE_NORMAL;
    const std::uintmax_t size = entry.file_size(error);
    if (!error)
    {
        data->fileSizeLow = static_cast<std::uint32_t>(size & 0xFFFFFFFFu);
        data->fileSizeHigh = static_cast<std::uint32_t>(size >> 32);
    }
}

bool nextFind(FindHandle& find, nfs::abi::Win32FindData* data)
{
    while (find.iterator != find.end)
    {
        const auto entry = *find.iterator;
        ++find.iterator;

        std::error_code error;
        if (entry.is_directory(error))
        {
            continue;
        }

        const std::string name = entry.path().filename().string();
        if (!wildcardMatch(name, find.pattern))
        {
            continue;
        }

        fillFindData(entry, data);
        return true;
    }

    return false;
}

}

extern "C" {

void* CreateFileA_wrap(void* fileName, std::int32_t desiredAccess, std::int32_t shareMode, void* attributes, std::int32_t creationDisposition, std::int32_t flagsAndAttributes, void* templateFile)
{
    (void)shareMode;
    (void)attributes;
    (void)flagsAndAttributes;
    (void)templateFile;

    if (fileName == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return invalidHandle();
    }

    const std::string_view name(static_cast<const char*>(fileName));
    const std::filesystem::path path = nfs::win32::resolvePath(nfs::win32::convertPath(name));
    std::string error;
    auto file = openFile(path, modeFromAccess(static_cast<std::uint32_t>(desiredAccess)), static_cast<std::uint32_t>(creationDisposition), error);
    if (!file)
    {
        nfs::win32::setLastError(nfs::win32::errorFromErrno(errno));
        return invalidHandle();
    }

    auto handle = std::make_shared<FileHandle>(std::move(*file));

    void* token = nfs::abi::HandleTable::publish(nfs::abi::HandleType::File, handle);
    if (token == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_NOT_ENOUGH_MEMORY);
        return invalidHandle();
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return token;
}

std::int32_t ReadFile_wrap(void* fileHandle, void* buffer, std::int32_t numberOfBytesToRead, void* numberOfBytesRead, void* overlapped)
{
    (void)overlapped;
    auto file = acquireFile(fileHandle);
    if (!file)
    {
        return 0;
    }
    if (numberOfBytesToRead < 0 || (buffer == nullptr && numberOfBytesToRead > 0))
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return 0;
    }

    std::string error;
    const std::lock_guard lock(file->mutex);
    const auto read = file->file.read(std::span(static_cast<std::byte*>(buffer), static_cast<std::size_t>(numberOfBytesToRead)), error);
    if (read < 0)
    {
        nfs::win32::setLastError(nfs::win32::errorFromErrno(errno));
        return 0;
    }

    const auto readBytes = static_cast<std::uint32_t>(read);
    if (numberOfBytesRead != nullptr)
    {
        *static_cast<std::uint32_t*>(numberOfBytesRead) = readBytes;
    }
    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return 1;
}

std::int32_t WriteFile_wrap(void* fileHandle, void* buffer, std::int32_t numberOfBytesToWrite, void* numberOfBytesWritten, void* overlapped)
{
    (void)overlapped;
    auto file = acquireFile(fileHandle);
    if (!file)
    {
        return 0;
    }
    if (numberOfBytesToWrite < 0 || (buffer == nullptr && numberOfBytesToWrite > 0))
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return 0;
    }

    std::string error;
    const std::lock_guard lock(file->mutex);
    const auto written = file->file.write(std::span(static_cast<const std::byte*>(buffer), static_cast<std::size_t>(numberOfBytesToWrite)), error);
    if (written < 0)
    {
        nfs::win32::setLastError(nfs::win32::errorFromErrno(errno));
        return 0;
    }

    const auto writtenBytes = static_cast<std::uint32_t>(written);
    if (numberOfBytesWritten != nullptr)
    {
        *static_cast<std::uint32_t*>(numberOfBytesWritten) = writtenBytes;
    }
    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return writtenBytes == static_cast<std::uint32_t>(numberOfBytesToWrite) ? 1 : 0;
}

std::int32_t SetFilePointer_wrap(void* fileHandle, std::int32_t distanceToMove, void* distanceToMoveHigh, std::int32_t moveMethod)
{
    auto file = acquireFile(fileHandle);
    if (!file)
    {
        return -1;
    }

    std::int64_t offset = 0;
    if (distanceToMoveHigh != nullptr)
    {
        const auto high = *static_cast<const std::uint32_t*>(distanceToMoveHigh);
        offset = static_cast<std::int64_t>((static_cast<std::uint64_t>(high) << 32) | static_cast<std::uint32_t>(distanceToMove));
    }
    else
    {
        offset = static_cast<std::int64_t>(distanceToMove);
    }

    nfs::platform::SeekOrigin origin = nfs::platform::SeekOrigin::Begin;
    if (moveMethod == static_cast<std::int32_t>(nfs::abi::FILE_CURRENT))
    {
        origin = nfs::platform::SeekOrigin::Current;
    }
    else if (moveMethod == static_cast<std::int32_t>(nfs::abi::FILE_END))
    {
        origin = nfs::platform::SeekOrigin::End;
    }

    std::string error;
    const std::lock_guard lock(file->mutex);
    const auto position = file->file.seek(offset, origin, error);
    if (position < 0)
    {
        nfs::win32::setLastError(nfs::win32::errorFromErrno(errno));
        return -1;
    }

    if (distanceToMoveHigh != nullptr)
    {
        *static_cast<std::uint32_t*>(distanceToMoveHigh) = static_cast<std::uint32_t>(static_cast<std::uint64_t>(position) >> 32);
    }
    return static_cast<std::int32_t>(position & 0xFFFFFFFF);
}

std::int32_t GetFileSize_wrap(void* fileHandle, void* sizeHigh)
{
    auto file = acquireFile(fileHandle);
    if (!file)
    {
        return -1;
    }

    std::string error;
    const std::lock_guard lock(file->mutex);
    const std::uint64_t size = file->file.size(error);
    if (!error.empty())
    {
        nfs::win32::setLastError(nfs::win32::errorFromErrno(errno));
        return -1;
    }

    if (sizeHigh != nullptr)
    {
        *static_cast<std::uint32_t*>(sizeHigh) = static_cast<std::uint32_t>(size >> 32);
    }
    return static_cast<std::int32_t>(size & 0xFFFFFFFF);
}

std::int32_t SetEndOfFile_wrap(void* fileHandle)
{
    auto file = acquireFile(fileHandle);
    if (!file)
    {
        return 0;
    }

    std::string error;
    const std::lock_guard lock(file->mutex);
    const auto position = file->file.tell(error);
    if (position < 0 || !file->file.truncate(static_cast<std::uint64_t>(position), error))
    {
        nfs::win32::setLastError(nfs::win32::errorFromErrno(errno));
        return 0;
    }

    return 1;
}

void* CreateFileMappingA_wrap(void* fileHandle, void* attributes, std::int32_t protect, std::int32_t maximumSizeHigh, std::int32_t maximumSizeLow, void* name)
{
    (void)attributes;
    (void)protect;
    (void)maximumSizeHigh;
    (void)maximumSizeLow;
    (void)name;

    auto file = acquireFile(fileHandle);
    if (!file)
    {
        return nullptr;
    }

    auto mapping = std::make_shared<MappingHandle>();
    mapping->file = std::move(file);

    void* token = nfs::abi::HandleTable::publish(nfs::abi::HandleType::Mapping, mapping);
    if (token == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return token;
}

void* MapViewOfFile_wrap(void* mappingHandle, std::int32_t desiredAccess, std::int32_t offsetHigh, std::int32_t offsetLow, std::int32_t numberOfBytesToMap)
{
    (void)desiredAccess;

    auto mapping = nfs::abi::HandleTable::acquireAs<MappingHandle>(mappingHandle, nfs::abi::HandleType::Mapping);
    if (!mapping)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return nullptr;
    }

    const std::uint64_t offset = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(offsetHigh)) << 32) | static_cast<std::uint32_t>(offsetLow);
    std::string error;
    const std::lock_guard lock(mapping->file->mutex);
    const std::uint64_t fileSize = mapping->file->file.size(error);
    if (!error.empty() || offset > fileSize)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return nullptr;
    }

    const std::uint64_t available = fileSize - offset;
    const std::uint64_t requested = numberOfBytesToMap > 0 ? static_cast<std::uint64_t>(numberOfBytesToMap) : available;
    const std::uint64_t length = std::min(available, requested);
    if (length == 0 || length > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max() - 4))
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return nullptr;
    }

    auto* buffer = static_cast<std::byte*>(nfs::abi::guestAlloc(static_cast<std::size_t>(length) + 4));
    if (buffer == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }
    std::memset(buffer, 0, static_cast<std::size_t>(length) + 4);

    const auto previous = mapping->file->file.tell(error);
    bool ok = previous >= 0;
    if (ok)
    {
        ok = mapping->file->file.seek(static_cast<std::int64_t>(offset), nfs::platform::SeekOrigin::Begin, error) >= 0;
    }

    std::size_t total = 0;
    while (ok && total < length)
    {
        const auto got = mapping->file->file.read(std::span(buffer + total, static_cast<std::size_t>(length) - total), error);
        if (got <= 0)
        {
            ok = false;
            break;
        }
        total += static_cast<std::size_t>(got);
    }

    if (previous >= 0)
    {
        std::string ignored;
        mapping->file->file.seek(previous, nfs::platform::SeekOrigin::Begin, ignored);
    }

    if (!ok || total != length)
    {
        nfs::abi::guestFree(buffer);
        nfs::win32::setLastError(nfs::abi::ERROR_FILE_NOT_FOUND);
        return nullptr;
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return buffer;
}

std::int32_t UnmapViewOfFile_wrap(void* baseAddress)
{
    if (baseAddress == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return 0;
    }

    nfs::abi::guestFree(baseAddress);
    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return 1;
}

void* FindFirstFileA_wrap(void* pattern, void* findData)
{
    if (pattern == nullptr || findData == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return invalidHandle();
    }

    const std::filesystem::path path = nfs::win32::convertPath(static_cast<const char*>(pattern));
    auto find = std::make_shared<FindHandle>();
    find->pattern = path.filename().string();

    std::error_code error;
    std::filesystem::path directory = path.parent_path();
    if (directory.empty())
    {
        directory = ".";
    }
    directory = nfs::win32::resolvePath(directory);
    find->iterator = std::filesystem::directory_iterator(directory, error);
    if (error)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_PATH_NOT_FOUND);
        return invalidHandle();
    }

    if (!nextFind(*find, static_cast<nfs::abi::Win32FindData*>(findData)))
    {
        nfs::win32::setLastError(nfs::abi::ERROR_FILE_NOT_FOUND);
        return invalidHandle();
    }

    void* token = nfs::abi::HandleTable::publish(nfs::abi::HandleType::Find, find);
    if (token == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_NOT_ENOUGH_MEMORY);
        return invalidHandle();
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return token;
}

std::int32_t FindNextFileA_wrap(void* findHandle, void* findData)
{
    auto find = nfs::abi::HandleTable::acquireAs<FindHandle>(findHandle, nfs::abi::HandleType::Find);
    if (!find || findData == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return 0;
    }

    if (!nextFind(*find, static_cast<nfs::abi::Win32FindData*>(findData)))
    {
        nfs::win32::setLastError(nfs::abi::ERROR_FILE_NOT_FOUND);
        return 0;
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return 1;
}

std::int32_t FindClose_wrap(void* findHandle)
{
    if (!nfs::abi::HandleTable::release(findHandle))
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return 0;
    }
    return 1;
}

std::int32_t DeleteFileA_wrap(void* fileName)
{
    if (fileName == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return 0;
    }

    std::error_code error;
    const bool removed = std::filesystem::remove(nfs::win32::resolvePath(nfs::win32::convertPath(static_cast<const char*>(fileName))), error);
    if (!removed || error)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_FILE_NOT_FOUND);
        return 0;
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return 1;
}

std::int32_t GetCurrentDirectoryA_wrap(std::int32_t bufferLength, void* buffer)
{
    if (buffer == nullptr || bufferLength <= 0)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return 0;
    }

    std::error_code error;
    const std::string current = std::filesystem::current_path(error).string();
    if (error)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_PATH_NOT_FOUND);
        return 0;
    }

    const std::size_t length = std::min(current.size(), static_cast<std::size_t>(bufferLength - 1));
    std::memcpy(buffer, current.data(), length);
    static_cast<char*>(buffer)[length] = '\0';
    return static_cast<std::int32_t>(length + 1);
}

std::int32_t SetCurrentDirectoryA_wrap(void* pathName)
{
    if (pathName == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return 0;
    }

    std::error_code error;
    std::filesystem::current_path(nfs::win32::resolvePath(nfs::win32::convertPath(static_cast<const char*>(pathName))), error);
    if (error)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_PATH_NOT_FOUND);
        return 0;
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return 1;
}

}
