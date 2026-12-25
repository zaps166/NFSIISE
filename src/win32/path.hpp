#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace nfs::win32 {

void initializePaths();
const std::filesystem::path& settingsDirectory();
/* Android game data root; empty on other platforms. */
const std::filesystem::path& gameDirectory();

/* Maps emulated Windows/storage paths to the host path layout. The case of
 * the source path is preserved; call resolvePath() before touching the
 * filesystem. */
std::filesystem::path convertPath(std::string_view source);

/* Resolves existing path components ASCII-case-insensitively on every
 * platform. Exact matches win; otherwise a single matching entry is used,
 * missing suffixes are preserved, and multiple matches abort with a dialog. */
std::filesystem::path resolvePath(const std::filesystem::path& path);

std::string pathToUtf8(const std::filesystem::path& path);

namespace detail {

std::vector<std::string> findCaseInsensitiveMatches(const std::filesystem::path& directory, std::string_view name);

}

}
