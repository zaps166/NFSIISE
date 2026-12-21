#include "win32/error.hpp"

#include <cerrno>
#include <cstdint>

namespace nfs::win32 {

std::uint32_t errorFromErrno(int error)
{
    switch (error)
    {
    case 0:
        return abi::ERROR_SUCCESS;
    case ENOENT:
        return abi::ERROR_FILE_NOT_FOUND;
    case ENOTDIR:
        return abi::ERROR_PATH_NOT_FOUND;
    case EACCES:
    case EPERM:
        return abi::ERROR_ACCESS_DENIED;
    case EBADF:
        return abi::ERROR_INVALID_HANDLE;
    case ENOMEM:
        return abi::ERROR_NOT_ENOUGH_MEMORY;
    case EEXIST:
        return abi::ERROR_ALREADY_EXISTS;
    case EINVAL:
        return abi::ERROR_INVALID_PARAMETER;
    default:
        return 31; // ERROR_GEN_FAILURE
    }
}

}
