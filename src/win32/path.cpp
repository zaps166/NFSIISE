#include "win32/path.hpp"

#include "app/wrapper.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef __ANDROID__
#include <SDL3/SDL.h>
#endif

namespace nfs::win32 {

namespace {

std::once_flag g_pathsOnce;
std::filesystem::path g_settingsDirectory;
std::filesystem::path g_gameDirectory;

char asciiLowerChar(char character)
{
    if (character >= 'A' && character <= 'Z')
    {
        return static_cast<char>(character - 'A' + 'a');
    }
    return character;
}

bool asciiEqualsIgnoreCase(std::string_view left, std::string_view right)
{
    if (left.size() != right.size())
    {
        return false;
    }

    for (std::size_t index = 0; index < left.size(); ++index)
    {
        if (asciiLowerChar(left[index]) != asciiLowerChar(right[index]))
        {
            return false;
        }
    }
    return true;
}

bool startsWithIgnoreCase(std::string_view text, std::string_view prefix)
{
    if (text.size() < prefix.size())
    {
        return false;
    }
    return asciiEqualsIgnoreCase(text.substr(0, prefix.size()), prefix);
}

std::string normalizeSeparators(std::string_view text)
{
    std::string result(text);
    for (char& character : result)
    {
        if (character == '\\')
        {
            character = '/';
        }
    }
    return result;
}

bool pathEntryExists(const std::filesystem::path& path)
{
    std::error_code error;
    const std::filesystem::file_status status = std::filesystem::symlink_status(path, error);
    if (error)
    {
        return false;
    }
    return status.type() != std::filesystem::file_type::not_found;
}

void createSettingsDirectories(const std::filesystem::path& root)
{
    std::error_code error;
    std::filesystem::create_directories(root, error);
    for (const char* name : {"config", "save", "stats", "stats/prh", "tmptrk"})
    {
        std::filesystem::create_directories(resolvePath(root / name), error);
    }
}

std::filesystem::path defaultSettingsRoot()
{
#ifdef __ANDROID__
    if (char* prefPath = SDL_GetPrefPath("zaps166", "NFSIISE"); prefPath != nullptr)
    {
        std::filesystem::path result(prefPath);
        SDL_free(prefPath);
        return result;
    }
    if (const char* internal = SDL_GetAndroidInternalStoragePath(); internal != nullptr && *internal != '\0')
    {
        return std::filesystem::path(internal);
    }
    return std::filesystem::current_path();
#elif defined(_WIN32)
    if (const char* appData = std::getenv("APPDATA"); appData != nullptr && *appData != '\0')
    {
        return std::filesystem::path(appData) / "nfs2se";
    }
    return std::filesystem::path("nfs2se");
#else
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0')
    {
        return std::filesystem::path(home) / ".nfs2se";
    }
    return std::filesystem::current_path() / ".nfs2se";
#endif
}

std::filesystem::path androidGameRoot()
{
#ifdef __ANDROID__
    if (const char* external = SDL_GetAndroidExternalStoragePath(); external != nullptr && *external != '\0')
    {
        return std::filesystem::path(external);
    }
    if (const char* internal = SDL_GetAndroidInternalStoragePath(); internal != nullptr && *internal != '\0')
    {
        return std::filesystem::path(internal);
    }
#endif
    return {};
}

void initializePathsOnce()
{
    g_gameDirectory = androidGameRoot();
    g_settingsDirectory = resolvePath(defaultSettingsRoot());
    createSettingsDirectories(g_settingsDirectory);
}

}

namespace detail {

std::vector<std::string> findCaseInsensitiveMatches(const std::filesystem::path& directory, std::string_view name)
{
    std::vector<std::string> matches;
    std::error_code error;
    std::filesystem::directory_iterator iterator(directory, error);
    if (error)
    {
        return matches;
    }

    const std::filesystem::directory_iterator end;
    while (iterator != end)
    {
        const std::string entryName = iterator->path().filename().string();
        if (asciiEqualsIgnoreCase(entryName, name))
        {
            matches.push_back(entryName);
        }
        iterator.increment(error);
        if (error)
        {
            break;
        }
    }

    std::sort(matches.begin(), matches.end());
    return matches;
}

}

void initializePaths()
{
    std::call_once(g_pathsOnce, initializePathsOnce);
}

const std::filesystem::path& settingsDirectory()
{
    initializePaths();
    return g_settingsDirectory;
}

const std::filesystem::path& gameDirectory()
{
    initializePaths();
    return g_gameDirectory;
}

std::filesystem::path convertPath(std::string_view source)
{
    initializePaths();

    const std::string normalized = normalizeSeparators(source);

    auto mapped = [&](std::string_view targetSubdir, std::string_view rest) {
        std::filesystem::path result = settingsDirectory() / std::string(targetSubdir);
        if (!rest.empty())
        {
            result /= normalizeSeparators(rest);
        }
        return result;
    };

    constexpr std::string_view configPrefix = "./fedata/pc/config/";
    constexpr std::string_view savePrefix = "./fedata/pc/save/";
    constexpr std::string_view trackPrefix = "./gamedata/tmptrk/";
    constexpr std::string_view statsPrefix = "./fedata/pc/stats/";
    constexpr std::string_view statsPrhPrefix = "./fedata/pc/stats/prh/";

    if (startsWithIgnoreCase(normalized, configPrefix))
    {
        return mapped("config", normalized.substr(configPrefix.size()));
    }
    if (startsWithIgnoreCase(normalized, savePrefix))
    {
        return mapped("save", normalized.substr(savePrefix.size()));
    }
    if (startsWithIgnoreCase(normalized, trackPrefix))
    {
        return mapped("tmptrk", normalized.substr(trackPrefix.size()));
    }
    if (asciiEqualsIgnoreCase(normalized, "replay.rpy"))
    {
        return settingsDirectory() / "tmptrk" / "replay.rpy";
    }
    if (startsWithIgnoreCase(normalized, statsPrefix))
    {
        if (normalized.size() >= 4 && asciiEqualsIgnoreCase(std::string_view(normalized).substr(normalized.size() - 4), ".stf"))
        {
            if (startsWithIgnoreCase(normalized, statsPrhPrefix))
            {
                return mapped("stats/prh", normalized.substr(statsPrhPrefix.size()));
            }
            return mapped("stats", normalized.substr(statsPrefix.size()));
        }
    }

    return std::filesystem::path(normalized);
}

std::filesystem::path resolvePath(const std::filesystem::path& path)
{
    const std::filesystem::path rootedPath = path.is_relative() && !g_gameDirectory.empty() ?
        g_gameDirectory / path : path;
    const std::filesystem::path rootName = rootedPath.root_name();
    const std::filesystem::path rootDirectory = rootedPath.root_directory();
    std::filesystem::path result;
    bool missingTail = false;

    for (const std::filesystem::path& component : rootedPath)
    {
        if (component == rootName || component == rootDirectory)
        {
            result /= component;
            continue;
        }

        const std::string name = component.string();
        if (missingTail || name == "." || name == ".." || name.empty())
        {
            result /= component;
            continue;
        }

        const std::filesystem::path candidate = result.empty() ? component : result / component;
        if (pathEntryExists(candidate))
        {
            result = candidate;
            continue;
        }

        const std::filesystem::path parent = result.empty() ? std::filesystem::path(".") : result;
        const std::vector<std::string> matches = detail::findCaseInsensitiveMatches(parent, name);
        if (matches.size() == 1)
        {
            result = result.empty() ? std::filesystem::path(matches.front()) : result / matches.front();
            continue;
        }
        if (matches.size() > 1)
        {
            std::string message = "Ambiguous path \"" + pathToUtf8(rootedPath) + "\": \"" + pathToUtf8(parent) + "\" has multiple case-insensitive matches for \"" + name + "\":";
            for (const std::string& match : matches)
            {
                message += " \"";
                message += match;
                message += '"';
            }
            message += ".\nRename or remove all but one.";
            nfs::app::fatalError(message);
        }

        result = candidate;
        missingTail = true;
    }

    return result;
}

std::string pathToUtf8(const std::filesystem::path& path)
{
#if defined(__cpp_char8_t)
    const std::u8string text = path.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
#else
    return path.u8string();
#endif
}

}
