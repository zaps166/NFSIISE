#pragma once

#include <cstdint>

#include "abi/win32.hpp"

namespace nfs::win32 {

inline thread_local std::uint32_t g_lastError = abi::ERROR_SUCCESS;

inline void setLastError(std::uint32_t error)
{
    g_lastError = error;
}

inline std::uint32_t lastError()
{
    return g_lastError;
}

std::uint32_t errorFromErrno(int error);

}
