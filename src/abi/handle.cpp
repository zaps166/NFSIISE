#include "abi/handle.hpp"

#include <cstdlib>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace nfs::abi {

namespace {

struct StoredEntry
{
    HandleType type;
    std::shared_ptr<void> object;
};

std::mutex g_handleMutex;
std::unordered_map<HandleTable::Token, StoredEntry> g_handleEntries;

}

HandleTable::Token HandleTable::publish(HandleType type, std::shared_ptr<void> object)
{
    if (!object)
    {
        return nullptr;
    }

    auto* header = static_cast<TokenHeader*>(std::malloc(sizeof(TokenHeader)));
    if (header == nullptr)
    {
        return nullptr;
    }
    header->type = type;

    {
        const std::lock_guard lock(g_handleMutex);
        g_handleEntries.emplace(header, StoredEntry{type, std::move(object)});
    }

    return header;
}

std::shared_ptr<void> HandleTable::acquire(Token token, HandleType expected)
{
    if (token == nullptr)
    {
        return nullptr;
    }

    const std::lock_guard lock(g_handleMutex);
    const auto it = g_handleEntries.find(token);
    if (it == g_handleEntries.end() || it->second.type != expected)
    {
        return nullptr;
    }

    return it->second.object;
}

bool HandleTable::release(Token token)
{
    if (token == nullptr)
    {
        return false;
    }

    {
        const std::lock_guard lock(g_handleMutex);
        const auto it = g_handleEntries.find(token);
        if (it == g_handleEntries.end())
        {
            return false;
        }
        g_handleEntries.erase(it);
    }

    destroyToken(token);
    return true;
}

void HandleTable::releaseAll()
{
    std::unordered_map<Token, StoredEntry> entries;
    {
        const std::lock_guard lock(g_handleMutex);
        entries.swap(g_handleEntries);
    }

    for (auto& [token, entry] : entries)
    {
        destroyToken(token);
    }
}

bool HandleTable::valid(Token token, HandleType expected)
{
    if (token == nullptr)
    {
        return false;
    }

    const std::lock_guard lock(g_handleMutex);
    const auto it = g_handleEntries.find(token);
    return it != g_handleEntries.end() && it->second.type == expected;
}

void HandleTable::destroyToken(Token token)
{
#if NFS_WRAPPER_GUEST64
    const std::uint32_t address = nfsGuestAddr(token);
    if (address != 0)
    {
        nfsGuestFree(address);
    }
#endif
    std::free(token);
}

}
