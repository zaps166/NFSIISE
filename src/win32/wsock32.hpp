#pragma once

#include <cstdint>

extern "C" {

std::int32_t WSAStartup_wrap(std::int32_t version, void* data);
std::int32_t WSACleanup_wrap();
std::int32_t socket_wrap(std::int32_t family, std::int32_t type, std::int32_t protocol);
std::int32_t closesocket_wrap(std::int32_t handle);
std::int32_t bind_wrap(std::int32_t handle, void* address, std::int32_t addressLength);
std::int32_t connect_wrap(std::int32_t handle, void* address, std::int32_t addressLength);
std::int32_t listen_wrap(std::int32_t handle, std::int32_t backlog);
std::int32_t accept_wrap(std::int32_t handle, void* address, void* addressLength);
std::int32_t getsockname_wrap(std::int32_t handle, void* address, void* addressLength);
std::int32_t send_wrap(std::int32_t handle, void* buffer, std::int32_t length, std::int32_t flags);
std::int32_t recv_wrap(std::int32_t handle, void* buffer, std::int32_t length, std::int32_t flags);
std::int32_t htons_wrap(std::int32_t value);
std::int32_t inet_addr_wrap(void* address);
void* inet_ntoa_wrap(std::int32_t address);
std::int32_t gethostname_wrap(void* name, std::int32_t length);
void* gethostbyname_wrap(void* name);
std::int32_t WSAFDIsSet_wrap(std::int32_t handle, void* set);
std::int32_t select_wrap(std::int32_t descriptorCount, void* readSet, void* writeSet, void* exceptSet, void* timeout);
std::int32_t ioctlsocket_wrap(std::int32_t handle, std::int32_t command, void* argument);
std::int32_t setsockopt_wrap(std::int32_t handle, std::int32_t level, std::int32_t option, void* value, std::int32_t length);
std::int32_t WSAGetLastError_wrap();

}

namespace nfs::win32 {

struct NetworkSettings
{
    std::uint16_t port{1030};
};

NetworkSettings networkSettings();
void setNetworkSettings(const NetworkSettings& settings);

/* Closes all sockets still open through the wrapper and releases WinSock. */
void shutdownNetworking();

}
