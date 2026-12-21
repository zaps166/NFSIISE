#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#if UINTPTR_MAX > UINT32_MAX
#define NFS_WRAPPER_GUEST64 1
#else
#define NFS_WRAPPER_GUEST64 0
#endif

#if NFS_WRAPPER_GUEST64
extern "C" {
std::uint32_t nfsGuestAddr(void* pointer);
void* nfsGuestPtr(std::uint32_t address);
void* nfsGuestFunc(std::uint32_t handle);
void* nfsGuestAlloc(std::size_t size);
void nfsGuestFree(std::uint32_t address);

}
#else
inline std::uint32_t nfsGuestAddr(void* pointer)
{
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

inline void* nfsGuestPtr(std::uint32_t address)
{
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(address));
}

inline void* nfsGuestFunc(std::uint32_t handle)
{
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(handle));
}

inline void* nfsGuestAlloc(std::size_t size)
{
    return std::calloc(1, size);
}

inline void nfsGuestFree(std::uint32_t address)
{
    std::free(reinterpret_cast<void*>(static_cast<std::uintptr_t>(address)));
}
#endif

namespace nfs::abi {

inline void* guestAlloc(std::size_t size)
{
    return nfsGuestAlloc(size);
}

inline void guestFree(void* pointer)
{
    if (pointer != nullptr)
    {
        nfsGuestFree(nfsGuestAddr(pointer));
    }
}

}
