#include "win32/wsock32.hpp"

#include "abi/guest.hpp"
#include "abi/win32.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
using SocketLength = int;
#else
using NativeSocket = int;
using SocketLength = socklen_t;
#endif

constexpr std::uint32_t FD_SET_CAPACITY = 64;

constexpr std::int32_t WSA_SOL_SOCKET = 0xFFFF;
constexpr std::int32_t WSA_SO_DEBUG = 0x0001;
constexpr std::int32_t WSA_SO_KEEPALIVE = 0x0008;
constexpr std::int32_t WSA_SO_BROADCAST = 0x0020;
constexpr std::uint32_t WSA_FIONBIO = 0x8004667Eu;
constexpr std::uint32_t WSA_FIONREAD = 0x4004667Fu;

#ifndef _WIN32
constexpr std::int32_t WSAENOBUFS = 10055;
constexpr std::int32_t WSAEWOULDBLOCK = 10035;
constexpr std::int32_t WSAECONNRESET = 10054;
constexpr std::int32_t WSAECONNREFUSED = 10061;
constexpr std::int32_t WSAENOPROTOOPT = 10042;
#endif

std::uint16_t hostToNetwork16(std::uint16_t value)
{
#if defined(__APPLE__)
    return __builtin_bswap16(value);
#else
    return ::htons(value);
#endif
}

constexpr std::size_t HOSTENT_BUFFER_SIZE = 1024;
constexpr std::size_t INET_ADDRESS_BUFFER_SIZE = 16;

std::mutex g_socketMutex;
std::unordered_map<std::int32_t, NativeSocket> g_socketsByGuest;
std::unordered_map<NativeSocket, std::int32_t> g_guestBySocket;
std::int32_t g_nextGuestSocket = 1;
std::atomic<std::uint32_t> g_wsaStartups{0};

std::int32_t invalidSocketError()
{
#ifdef _WIN32
    ::WSASetLastError(WSAENOTSOCK);
#else
    errno = EBADF;
#endif
    return -1;
}

std::int32_t publishSocket(NativeSocket native)
{
    const std::lock_guard lock(g_socketMutex);
    const auto existing = g_guestBySocket.find(native);
    if (existing != g_guestBySocket.end())
    {
        return existing->second;
    }

    const std::int32_t guest = g_nextGuestSocket;
    ++g_nextGuestSocket;
    g_socketsByGuest.emplace(guest, native);
    g_guestBySocket.emplace(native, guest);
    return guest;
}

bool findSocket(std::int32_t guest, NativeSocket& native)
{
    const std::lock_guard lock(g_socketMutex);
    const auto found = g_socketsByGuest.find(guest);
    if (found == g_socketsByGuest.end())
    {
        return false;
    }

    native = found->second;
    return true;
}

bool releaseSocket(std::int32_t guest)
{
    const std::lock_guard lock(g_socketMutex);
    const auto found = g_socketsByGuest.find(guest);
    if (found == g_socketsByGuest.end())
    {
        return false;
    }

    g_guestBySocket.erase(found->second);
    g_socketsByGuest.erase(found);
    return true;
}

void setSocketOption(NativeSocket native, int level, int option, int value)
{
#ifdef _WIN32
    ::setsockopt(native, level, option, reinterpret_cast<const char*>(&value), static_cast<int>(sizeof value));
#else
    ::setsockopt(native, level, option, &value, static_cast<socklen_t>(sizeof value));
#endif
}

bool fillNativeSet(const nfs::abi::WinFdSet* guestSet, fd_set& nativeSet, std::intptr_t& maxSocket)
{
    FD_ZERO(&nativeSet);
    if (guestSet == nullptr)
    {
        return true;
    }
    if (guestSet->count > FD_SET_CAPACITY)
    {
        return false;
    }

    for (std::uint32_t index = 0; index < guestSet->count; ++index)
    {
        NativeSocket native{};
        if (!findSocket(static_cast<std::int32_t>(guestSet->array[index]), native))
        {
            return false;
        }
#ifndef _WIN32
        if (native < 0 || native >= FD_SETSIZE)
        {
            return false;
        }
#endif
        FD_SET(native, &nativeSet);
        const auto value = static_cast<std::intptr_t>(native);
        if (value > maxSocket)
        {
            maxSocket = value;
        }
    }
    return true;
}

std::uint32_t compactNativeSet(nfs::abi::WinFdSet* guestSet, const fd_set& nativeSet)
{
    if (guestSet == nullptr)
    {
        return 0;
    }

    std::uint32_t writeIndex = 0;
    for (std::uint32_t readIndex = 0; readIndex < guestSet->count; ++readIndex)
    {
        NativeSocket native{};
        if (!findSocket(static_cast<std::int32_t>(guestSet->array[readIndex]), native))
        {
            continue;
        }
        if (FD_ISSET(native, &nativeSet))
        {
            guestSet->array[writeIndex] = guestSet->array[readIndex];
            ++writeIndex;
        }
    }

    guestSet->count = writeIndex;
    return writeIndex;
}

std::uint32_t guestString(std::uint8_t*& cursor, std::uint8_t* end, const char* text)
{
    if (text == nullptr)
    {
        return 0;
    }

    const std::size_t length = std::strlen(text) + 1;
    if (static_cast<std::size_t>(end - cursor) < length)
    {
        return 0;
    }

    std::memcpy(cursor, text, length);
    const std::uint32_t handle = nfsGuestAddr(cursor);
    cursor += length;
    return handle;
}

std::uint32_t guestStrings(std::uint8_t*& cursor, std::uint8_t* end, char** list)
{
    if (list == nullptr)
    {
        return 0;
    }

    std::size_t count = 0;
    while (list[count] != nullptr)
    {
        ++count;
    }

    const auto address = reinterpret_cast<std::uintptr_t>(cursor);
    cursor = reinterpret_cast<std::uint8_t*>((address + 3U) & ~static_cast<std::uintptr_t>(3U));
    if (static_cast<std::size_t>(end - cursor) < (count + 1U) * sizeof(std::uint32_t))
    {
        return 0;
    }

    auto* handles = reinterpret_cast<std::uint32_t*>(cursor);
    cursor += (count + 1U) * sizeof(std::uint32_t);
    for (std::size_t index = 0; index < count; ++index)
    {
        handles[index] = guestString(cursor, end, list[index]);
        if (handles[index] == 0)
        {
            return 0;
        }
    }
    handles[count] = 0;
    return nfsGuestAddr(handles);
}

std::uint32_t guestAddresses(std::uint8_t*& cursor, std::uint8_t* end, char** list, std::int16_t length)
{
    if (list == nullptr || length <= 0)
    {
        return 0;
    }

    std::size_t count = 0;
    while (list[count] != nullptr)
    {
        ++count;
    }

    const auto address = reinterpret_cast<std::uintptr_t>(cursor);
    cursor = reinterpret_cast<std::uint8_t*>((address + 3U) & ~static_cast<std::uintptr_t>(3U));
    if (static_cast<std::size_t>(end - cursor) < (count + 1U) * sizeof(std::uint32_t))
    {
        return 0;
    }

    auto* handles = reinterpret_cast<std::uint32_t*>(cursor);
    cursor += (count + 1U) * sizeof(std::uint32_t);
    for (std::size_t index = 0; index < count; ++index)
    {
        if (static_cast<std::size_t>(end - cursor) < static_cast<std::size_t>(length))
        {
            return 0;
        }
        std::memcpy(cursor, list[index], static_cast<std::size_t>(length));
        handles[index] = nfsGuestAddr(cursor);
        cursor += static_cast<std::size_t>(length);
    }
    handles[count] = 0;
    return nfsGuestAddr(handles);
}

}

namespace nfs::win32 {

namespace {

std::mutex g_settingsMutex;
NetworkSettings g_settings;

}

NetworkSettings networkSettings()
{
    const std::lock_guard lock(g_settingsMutex);
    return g_settings;
}

void setNetworkSettings(const NetworkSettings& settings)
{
    const std::lock_guard lock(g_settingsMutex);
    g_settings = settings;
}

void shutdownNetworking()
{
    /* Called during process teardown, after which the process exits
     * immediately.  Clear the guest handles without closing native sockets
     * from another thread while send/recv/select might still use them; the OS
     * reclaims the descriptors at exit. */
    const std::lock_guard lock(g_socketMutex);
    g_socketsByGuest.clear();
    g_guestBySocket.clear();
    g_nextGuestSocket = 1;
    g_wsaStartups.store(0, std::memory_order_release);
}

}

extern "C" {

std::int32_t WSAStartup_wrap(std::int32_t version, void* dataPointer)
{
    (void)dataPointer;
#ifdef _WIN32
    WSADATA native{};
    const std::int32_t result = ::WSAStartup(static_cast<WORD>(version), &native);
    if (result == 0)
    {
        g_wsaStartups.fetch_add(1, std::memory_order_relaxed);
    }
    return result;
#else
    (void)version;
    g_wsaStartups.fetch_add(1, std::memory_order_relaxed);
    return 0;
#endif
}

std::int32_t WSACleanup_wrap()
{
    std::uint32_t previous = g_wsaStartups.load(std::memory_order_relaxed);
    while (previous != 0)
    {
        if (g_wsaStartups.compare_exchange_weak(previous, previous - 1, std::memory_order_acq_rel))
        {
            break;
        }
    }
#ifdef _WIN32
    return static_cast<std::int32_t>(::WSACleanup());
#else
    return 0;
#endif
}

std::int32_t socket_wrap(std::int32_t family, std::int32_t type, std::int32_t protocol)
{
    const bool tcp = type == SOCK_STREAM;

#ifdef _WIN32
    const SOCKET native = ::socket(family, type, protocol);
    if (native == INVALID_SOCKET)
    {
        return -1;
    }
#else
    const int native = ::socket(family, type, protocol);
    if (native < 0)
    {
        return -1;
    }
#endif

    if (tcp)
    {
        setSocketOption(native, IPPROTO_TCP, TCP_NODELAY, 1);
    }
    setSocketOption(native, SOL_SOCKET, SO_REUSEADDR, 1);
    return publishSocket(native);
}

std::int32_t closesocket_wrap(std::int32_t handle)
{
    NativeSocket native{};
    if (!findSocket(handle, native))
    {
        return invalidSocketError();
    }

#ifdef _WIN32
    const int result = ::closesocket(native);
#else
    const int result = ::close(native);
#endif
    releaseSocket(handle);
    return result;
}

std::int32_t bind_wrap(std::int32_t handle, void* address, std::int32_t addressLength)
{
    NativeSocket native{};
    if (!findSocket(handle, native) || address == nullptr)
    {
        return invalidSocketError();
    }

    (void)addressLength;
    const nfs::win32::NetworkSettings settings = nfs::win32::networkSettings();
    sockaddr_in nativeAddress{};
    nativeAddress.sin_family = AF_INET;
    nativeAddress.sin_addr.s_addr = INADDR_ANY;

    const auto* ipv4 = static_cast<const nfs::abi::WinSockAddrIn*>(address);
    nativeAddress.sin_port = ipv4->port != 0 ? hostToNetwork16(settings.port) : 0;

    return ::bind(native, reinterpret_cast<const sockaddr*>(&nativeAddress), static_cast<SocketLength>(sizeof nativeAddress));
}

std::int32_t connect_wrap(std::int32_t handle, void* address, std::int32_t addressLength)
{
    NativeSocket native{};
    if (!findSocket(handle, native) || address == nullptr || addressLength <= 0)
    {
        return invalidSocketError();
    }

    auto* target = static_cast<nfs::abi::WinSockAddrIn*>(address);
    target->port = hostToNetwork16(nfs::win32::networkSettings().port);
    return ::connect(native, reinterpret_cast<const sockaddr*>(target), static_cast<SocketLength>(addressLength));
}

std::int32_t listen_wrap(std::int32_t handle, std::int32_t backlog)
{
    NativeSocket native{};
    if (!findSocket(handle, native))
    {
        return invalidSocketError();
    }
    return ::listen(native, backlog);
}

std::int32_t accept_wrap(std::int32_t handle, void* address, void* addressLength)
{
    NativeSocket native{};
    if (!findSocket(handle, native))
    {
        return invalidSocketError();
    }

    auto* nativeAddress = static_cast<sockaddr*>(address);
    auto* nativeLength = addressLength != nullptr ? reinterpret_cast<SocketLength*>(addressLength) : nullptr;
#ifdef _WIN32
    const SOCKET accepted = ::accept(native, nativeAddress, nativeLength);
    if (accepted == INVALID_SOCKET)
    {
        return -1;
    }
#else
    const int accepted = ::accept(native, nativeAddress, nativeLength);
    if (accepted < 0)
    {
        return -1;
    }
#endif
    return publishSocket(accepted);
}

std::int32_t getsockname_wrap(std::int32_t handle, void* address, void* addressLength)
{
    NativeSocket native{};
    if (!findSocket(handle, native) || addressLength == nullptr)
    {
        return invalidSocketError();
    }

    return ::getsockname(native, static_cast<sockaddr*>(address), reinterpret_cast<SocketLength*>(addressLength));
}

std::int32_t send_wrap(std::int32_t handle, void* buffer, std::int32_t length, std::int32_t flags)
{
    NativeSocket native{};
    if (!findSocket(handle, native) || length < 0 || (buffer == nullptr && length > 0))
    {
        return invalidSocketError();
    }

#ifdef _WIN32
    return ::send(native, static_cast<const char*>(buffer), length, flags);
#else
    return static_cast<std::int32_t>(::send(native, buffer, static_cast<std::size_t>(length), flags));
#endif
}

std::int32_t recv_wrap(std::int32_t handle, void* buffer, std::int32_t length, std::int32_t flags)
{
    NativeSocket native{};
    if (!findSocket(handle, native) || length < 0 || (buffer == nullptr && length > 0))
    {
        return invalidSocketError();
    }

#ifdef _WIN32
    return ::recv(native, static_cast<char*>(buffer), length, flags);
#else
    return static_cast<std::int32_t>(::recv(native, buffer, static_cast<std::size_t>(length), flags));
#endif
}

std::int32_t htons_wrap(std::int32_t value)
{
    return static_cast<std::int32_t>(hostToNetwork16(static_cast<std::uint16_t>(value)));
}

std::int32_t inet_addr_wrap(void* address)
{
    if (address == nullptr)
    {
        return static_cast<std::int32_t>(INADDR_NONE);
    }
    return static_cast<std::int32_t>(::inet_addr(static_cast<const char*>(address)));
}

void* inet_ntoa_wrap(std::int32_t address)
{
    static char* buffer = nullptr;
    if (buffer == nullptr)
    {
        buffer = static_cast<char*>(nfsGuestAlloc(INET_ADDRESS_BUFFER_SIZE));
    }
    if (buffer == nullptr)
    {
        return nullptr;
    }

    in_addr native{};
    native.s_addr = static_cast<std::uint32_t>(address);
    std::array<char, INET_ADDRESS_BUFFER_SIZE> text{};
#ifdef _WIN32
    const char* converted = ::inet_ntop(AF_INET, &native, text.data(), text.size());
#else
    const char* converted = ::inet_ntop(AF_INET, &native, text.data(), static_cast<socklen_t>(text.size()));
#endif
    if (converted == nullptr)
    {
        return nullptr;
    }

    std::memcpy(buffer, text.data(), text.size());
    return buffer;
}

std::int32_t gethostname_wrap(void* name, std::int32_t length)
{
    if (name == nullptr || length <= 0)
    {
        return -1;
    }
#ifdef _WIN32
    return ::gethostname(static_cast<char*>(name), length);
#else
    return ::gethostname(static_cast<char*>(name), static_cast<std::size_t>(length));
#endif
}

void* gethostbyname_wrap(void* name)
{
    if (name == nullptr)
    {
        return nullptr;
    }

    hostent* host = ::gethostbyname(static_cast<const char*>(name));
    if (host == nullptr)
    {
        return nullptr;
    }

    static std::uint8_t* buffer = nullptr;
    if (buffer == nullptr)
    {
        buffer = static_cast<std::uint8_t*>(nfsGuestAlloc(HOSTENT_BUFFER_SIZE));
    }
    if (buffer == nullptr)
    {
        return nullptr;
    }

    std::memset(buffer, 0, HOSTENT_BUFFER_SIZE);
    auto* result = reinterpret_cast<nfs::abi::WinHostent*>(buffer);
    auto* cursor = buffer + sizeof(nfs::abi::WinHostent);
    auto* end = buffer + HOSTENT_BUFFER_SIZE;
    result->addressType = static_cast<std::int16_t>(host->h_addrtype);
    result->length = static_cast<std::int16_t>(host->h_length);
    result->name = guestString(cursor, end, host->h_name);
    result->aliases = guestStrings(cursor, end, host->h_aliases);
    result->addressList = guestAddresses(cursor, end, host->h_addr_list, result->length);
    if (result->name == 0 || result->addressList == 0)
    {
        return nullptr;
    }
    return result;
}

std::int32_t WSAFDIsSet_wrap(std::int32_t handle, void* setPointer)
{
    if (setPointer == nullptr)
    {
        return 0;
    }

    const auto* set = static_cast<const nfs::abi::WinFdSet*>(setPointer);
    if (set->count > FD_SET_CAPACITY)
    {
        return 0;
    }
    for (std::uint32_t index = 0; index < set->count; ++index)
    {
        if (set->array[index] == static_cast<std::uint32_t>(handle))
        {
            return 1;
        }
    }
    return 0;
}

std::int32_t select_wrap(std::int32_t descriptorCount, void* readPointer, void* writePointer, void* exceptPointer, void* timeoutPointer)
{
    (void)descriptorCount;

    auto* readSet = static_cast<nfs::abi::WinFdSet*>(readPointer);
    auto* writeSet = static_cast<nfs::abi::WinFdSet*>(writePointer);
    auto* exceptSet = static_cast<nfs::abi::WinFdSet*>(exceptPointer);
    fd_set nativeRead{};
    fd_set nativeWrite{};
    fd_set nativeExcept{};
    std::intptr_t maxSocket = -1;

    if (!fillNativeSet(readSet, nativeRead, maxSocket) || !fillNativeSet(writeSet, nativeWrite, maxSocket) || !fillNativeSet(exceptSet, nativeExcept, maxSocket))
    {
        return invalidSocketError();
    }

#ifdef _WIN32
    const int result = ::select(0,
                                readSet != nullptr ? &nativeRead : nullptr,
                                writeSet != nullptr ? &nativeWrite : nullptr,
                                exceptSet != nullptr ? &nativeExcept : nullptr,
                                static_cast<const timeval*>(timeoutPointer));
#else
    (void)timeoutPointer;
    timeval timeout{};
    timeout.tv_usec = 10000; // Never block longer than 10 ms.
    const int result = ::select(static_cast<int>(maxSocket) + 1,
                                readSet != nullptr ? &nativeRead : nullptr,
                                writeSet != nullptr ? &nativeWrite : nullptr,
                                exceptSet != nullptr ? &nativeExcept : nullptr,
                                &timeout);
#endif
    if (result < 0)
    {
        return -1;
    }

    std::int32_t ready = 0;
    ready += static_cast<std::int32_t>(compactNativeSet(readSet, nativeRead));
    ready += static_cast<std::int32_t>(compactNativeSet(writeSet, nativeWrite));
    ready += static_cast<std::int32_t>(compactNativeSet(exceptSet, nativeExcept));
    return ready;
}

std::int32_t ioctlsocket_wrap(std::int32_t handle, std::int32_t command, void* argument)
{
    NativeSocket native{};
    if (!findSocket(handle, native))
    {
        return invalidSocketError();
    }

#ifdef _WIN32
    return ::ioctlsocket(native, static_cast<long>(command), static_cast<u_long*>(argument));
#else
    int nativeCommand = command;
    if (static_cast<std::uint32_t>(command) == WSA_FIONBIO)
    {
        nativeCommand = FIONBIO;
    }
    else if (static_cast<std::uint32_t>(command) == WSA_FIONREAD)
    {
        nativeCommand = FIONREAD;
    }
    return ::ioctl(native, static_cast<unsigned long>(nativeCommand), argument);
#endif
}

std::int32_t setsockopt_wrap(std::int32_t handle, std::int32_t level, std::int32_t option, void* value, std::int32_t length)
{
    NativeSocket native{};
    if (!findSocket(handle, native) || length < 0)
    {
        return invalidSocketError();
    }

    if (level == WSA_SOL_SOCKET)
    {
        if (option == WSA_SO_DEBUG)
        {
            return -1;
        }
#ifndef _WIN32
        if (option == WSA_SO_KEEPALIVE)
        {
            option = SO_KEEPALIVE;
        }
        else if (option == WSA_SO_BROADCAST)
        {
            option = SO_BROADCAST;
        }
        level = SOL_SOCKET;
#endif
    }
#ifdef _WIN32
    return ::setsockopt(native, level, option, static_cast<const char*>(value), length);
#else
    return ::setsockopt(native, level, option, value, static_cast<socklen_t>(length));
#endif
}

std::int32_t WSAGetLastError_wrap()
{
#ifdef _WIN32
    return ::WSAGetLastError();
#else
    switch (errno)
    {
    case ENOBUFS:
        return WSAENOBUFS;
    case ECONNREFUSED:
        return WSAECONNREFUSED;
    case EWOULDBLOCK:
    case EINPROGRESS:
        return WSAEWOULDBLOCK;
    case ECONNRESET:
        return WSAECONNRESET;
    case ENOPROTOOPT:
        return WSAENOPROTOOPT;
    default:
        return 0;
    }
#endif
}

}
