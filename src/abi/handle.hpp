#pragma once

#include <cstdint>
#include <memory>

#include "abi/guest.hpp"

namespace nfs::abi {

enum class HandleType : std::uint8_t
{
    Thread,
    File,
    Mapping,
    Event,
    Find,
    Other
};

class HandleTable
{
public:
    using Token = void*;

    static Token publish(HandleType type, std::shared_ptr<void> object);
    static std::shared_ptr<void> acquire(Token token, HandleType expected);
    static bool release(Token token);
    static void releaseAll();
    static bool valid(Token token, HandleType expected);

    template <typename T>
    static std::shared_ptr<T> acquireAs(Token token, HandleType expected)
    {
        return std::static_pointer_cast<T>(acquire(token, expected));
    }

private:
    struct TokenHeader
    {
        HandleType type;
    };

    static void destroyToken(Token token);
};

}
