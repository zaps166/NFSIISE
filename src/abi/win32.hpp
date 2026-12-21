#pragma once

#include <cstddef>
#include <cstdint>

#ifdef _WIN32
/* This header models the guest's Win32 ABI and deliberately uses the same
 * constant names as the Windows SDK. Include <windows.h> first, then drop
 * its macros so the nfs::abi constants are not replaced by macro expansion. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#undef CREATE_ALWAYS
#undef CREATE_NEW
#undef ERROR_ACCESS_DENIED
#undef ERROR_ALREADY_EXISTS
#undef ERROR_BAD_LENGTH
#undef ERROR_FILE_NOT_FOUND
#undef ERROR_HANDLE_EOF
#undef ERROR_INVALID_HANDLE
#undef ERROR_INVALID_PARAMETER
#undef ERROR_IO_PENDING
#undef ERROR_NOT_ENOUGH_MEMORY
#undef ERROR_NOT_SUPPORTED
#undef ERROR_PATH_NOT_FOUND
#undef ERROR_SUCCESS
#undef FILE_ATTRIBUTE_DIRECTORY
#undef FILE_ATTRIBUTE_NORMAL
#undef FILE_ATTRIBUTE_READONLY
#undef FILE_BEGIN
#undef FILE_CURRENT
#undef FILE_END
#undef FILE_MAP_READ
#undef FILE_MAP_WRITE
#undef FILE_SHARE_READ
#undef FILE_SHARE_WRITE
#undef GENERIC_READ
#undef GENERIC_WRITE
#undef INFINITE
#undef INVALID_FILE_ATTRIBUTES
#undef INVALID_HANDLE_VALUE
#undef MAX_PATH
#undef OPEN_ALWAYS
#undef OPEN_EXISTING
#undef PAGE_READONLY
#undef PAGE_READWRITE
#undef TRUNCATE_EXISTING
#undef WAIT_FAILED
#undef WAIT_OBJECT_0
#undef WAIT_TIMEOUT
#undef WM_CHAR
#undef WM_DESTROY
#undef WM_KEYDOWN
#undef WM_KEYUP
#undef WM_KILLFOCUS
#undef WM_SETFOCUS
#undef WM_USER
/* WM_USER_END is not a Windows SDK macro; no undef needed. */
#endif

namespace nfs::abi {

using Handle = std::uint32_t;

constexpr std::uint32_t MAX_PATH = 260;
constexpr std::uint32_t INVALID_HANDLE_VALUE = 0xFFFFFFFFu;

constexpr std::uint32_t ERROR_SUCCESS = 0;
constexpr std::uint32_t ERROR_FILE_NOT_FOUND = 2;
constexpr std::uint32_t ERROR_PATH_NOT_FOUND = 3;
constexpr std::uint32_t ERROR_ACCESS_DENIED = 5;
constexpr std::uint32_t ERROR_INVALID_HANDLE = 6;
constexpr std::uint32_t ERROR_NOT_ENOUGH_MEMORY = 8;
constexpr std::uint32_t ERROR_BAD_LENGTH = 24;
constexpr std::uint32_t ERROR_HANDLE_EOF = 38;
constexpr std::uint32_t ERROR_NOT_SUPPORTED = 50;
constexpr std::uint32_t ERROR_INVALID_PARAMETER = 87;
constexpr std::uint32_t ERROR_ALREADY_EXISTS = 183;
constexpr std::uint32_t ERROR_IO_PENDING = 997;

constexpr std::uint32_t WAIT_OBJECT_0 = 0;
constexpr std::uint32_t WAIT_TIMEOUT = 258;
constexpr std::uint32_t WAIT_FAILED = 0xFFFFFFFFu;
constexpr std::uint32_t INFINITE = 0xFFFFFFFFu;

constexpr std::uint32_t GENERIC_READ = 0x80000000u;
constexpr std::uint32_t GENERIC_WRITE = 0x40000000u;
constexpr std::uint32_t FILE_SHARE_READ = 0x00000001u;
constexpr std::uint32_t FILE_SHARE_WRITE = 0x00000002u;

constexpr std::uint32_t CREATE_NEW = 1;
constexpr std::uint32_t CREATE_ALWAYS = 2;
constexpr std::uint32_t OPEN_EXISTING = 3;
constexpr std::uint32_t OPEN_ALWAYS = 4;
constexpr std::uint32_t TRUNCATE_EXISTING = 5;

constexpr std::uint32_t FILE_BEGIN = 0;
constexpr std::uint32_t FILE_CURRENT = 1;
constexpr std::uint32_t FILE_END = 2;

constexpr std::uint32_t PAGE_READONLY = 0x02;
constexpr std::uint32_t PAGE_READWRITE = 0x04;
constexpr std::uint32_t FILE_MAP_READ = 0x0004;
constexpr std::uint32_t FILE_MAP_WRITE = 0x0002;

constexpr std::uint32_t FILE_ATTRIBUTE_READONLY = 0x00000001u;
constexpr std::uint32_t FILE_ATTRIBUTE_DIRECTORY = 0x00000010u;
constexpr std::uint32_t FILE_ATTRIBUTE_NORMAL = 0x00000080u;
constexpr std::uint32_t INVALID_FILE_ATTRIBUTES = 0xFFFFFFFFu;

constexpr std::uint32_t WM_DESTROY = 0x0002;
constexpr std::uint32_t WM_SETFOCUS = 0x0007;
constexpr std::uint32_t WM_KILLFOCUS = 0x0008;
constexpr std::uint32_t WM_KEYDOWN = 0x0100;
constexpr std::uint32_t WM_KEYUP = 0x0101;
constexpr std::uint32_t WM_CHAR = 0x0102;
constexpr std::uint32_t WM_USER = 0x0400;
constexpr std::uint32_t WM_USER_END = 0xC000;

struct MemoryStatus
{
    std::uint32_t length;
    std::uint32_t memoryLoad;
    std::uint32_t totalPhys;
    std::uint32_t availPhys;
    std::uint32_t totalPageFile;
    std::uint32_t availPageFile;
    std::uint32_t totalVirtual;
    std::uint32_t availVirtual;
};
static_assert(sizeof(MemoryStatus) == 32);
static_assert(offsetof(MemoryStatus, availVirtual) == 28);

struct SystemInfo
{
    std::uint32_t oemId;
    std::uint32_t pageSize;
    std::uint32_t minimumApplicationAddress;
    std::uint32_t maximumApplicationAddress;
    std::uint32_t activeProcessorMask;
    std::uint32_t numberOfProcessors;
    std::uint32_t processorType;
    std::uint32_t allocationGranularity;
    std::uint16_t processorLevel;
    std::uint16_t processorRevision;
};
static_assert(sizeof(SystemInfo) == 36);
static_assert(offsetof(SystemInfo, pageSize) == 4);
static_assert(offsetof(SystemInfo, processorLevel) == 32);

struct CriticalSection
{
    std::uint32_t reserved1;
    std::uint32_t reserved2;
    std::uint32_t reserved3;
    std::uint32_t mutex;
    std::uint32_t reserved4;
    std::uint32_t reserved5;
};
static_assert(sizeof(CriticalSection) == 24);
static_assert(offsetof(CriticalSection, mutex) == 12);

struct FileTime
{
    std::uint32_t lowDateTime;
    std::uint32_t highDateTime;
};
static_assert(sizeof(FileTime) == 8);

struct Win32FindData
{
    std::uint32_t fileAttributes;
    FileTime creationTime;
    FileTime lastAccessTime;
    FileTime lastWriteTime;
    std::uint32_t fileSizeHigh;
    std::uint32_t fileSizeLow;
    std::uint32_t reserved0;
    std::uint32_t reserved1;
    char fileName[MAX_PATH];
    char alternateFileName[14];
};
static_assert(sizeof(Win32FindData) == 320);
static_assert(offsetof(Win32FindData, fileName) == 44);

struct Msg
{
    std::uint32_t hWnd;
    std::uint32_t message;
    std::uint32_t wParam;
    std::uint32_t lParam;
    std::uint32_t time;
    std::uint32_t pointX;
    std::uint32_t pointY;
};
static_assert(sizeof(Msg) == 28);

struct WinHostent
{
    std::uint32_t name;
    std::uint32_t aliases;
    std::int16_t addressType;
    std::int16_t length;
    std::uint32_t addressList;
};
static_assert(sizeof(WinHostent) == 16);
static_assert(offsetof(WinHostent, addressType) == 8);
static_assert(offsetof(WinHostent, addressList) == 12);

struct WinFdSet
{
    std::uint32_t count;
    std::uint32_t array[64];
};
static_assert(sizeof(WinFdSet) == 260);

struct WinSockAddrIn
{
    std::uint16_t family;
    std::uint16_t port;
    std::uint32_t address;
    char zero[8];
};
static_assert(sizeof(WinSockAddrIn) == 16);
static_assert(offsetof(WinSockAddrIn, port) == 2);
static_assert(offsetof(WinSockAddrIn, address) == 4);

struct TimeCaps
{
    std::uint32_t periodMin;
    std::uint32_t periodMax;
};
static_assert(sizeof(TimeCaps) == 8);

}
