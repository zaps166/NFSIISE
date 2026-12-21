#include "abi/guest.hpp"
#include "abi/win32.hpp"
#include "win32/path.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>

struct Game;

extern "C" void sub_41B250(Game& game, std::int32_t argument, void* buffer);

namespace {

constexpr std::size_t RECORD_NAME_LENGTH = 10;

struct TrackRecordEntry
{
    char name[RECORD_NAME_LENGTH];
    std::int16_t car;
    std::int32_t time;
    std::int32_t mode;
};

static_assert(sizeof(TrackRecordEntry) == 20, "STF entry layout");
static_assert(offsetof(TrackRecordEntry, car) == 10, "STF entry car offset");
static_assert(offsetof(TrackRecordEntry, time) == 12, "STF entry time offset");
static_assert(offsetof(TrackRecordEntry, mode) == 16, "STF entry mode offset");

struct TrackRecords
{
    TrackRecordEntry bestLap;
    TrackRecordEntry laps[3][10];
};

static_assert(sizeof(TrackRecords) == 620, "STF file layout");

struct GuestBufferDeleter
{
    void operator()(char* buffer) const
    {
        nfsGuestFree(nfsGuestAddr(buffer));
    }
};

using GuestPathBuffer = std::unique_ptr<char, GuestBufferDeleter>;

GuestPathBuffer allocatePathBuffer()
{
    return GuestPathBuffer(static_cast<char*>(nfsGuestAlloc(nfs::abi::MAX_PATH)));
}

/* sub_41B250 formats the track record path into guest-visible memory, so the
 * buffer has to live in the arena; the string is copied out immediately. */
std::string buildTrackPath(Game& game, std::int32_t index)
{
    GuestPathBuffer buffer = allocatePathBuffer();
    if (!buffer)
    {
        return {};
    }

    std::memset(buffer.get(), 0, nfs::abi::MAX_PATH);
    sub_41B250(game, index, buffer.get());
    return std::string(buffer.get());
}

bool readLine(std::ifstream& input, std::string& line)
{
    if (!std::getline(input, line))
    {
        line.clear();
        return false;
    }

    if (!line.empty() && line.back() == '\r')
    {
        line.pop_back();
    }
    return true;
}

std::int32_t parseNumber(std::string_view text, std::int32_t fallback = 0)
{
    const std::size_t first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos)
    {
        return fallback;
    }

    const std::size_t last = text.find_last_not_of(" \t\r");
    text = text.substr(first, last - first + 1);

    std::int32_t value = fallback;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
    {
        return fallback;
    }
    return value;
}

void readName(std::ifstream& input, char (&name)[RECORD_NAME_LENGTH])
{
    std::string line;
    if (!readLine(input, line))
    {
        return;
    }

    const std::size_t length = std::min(line.size(), RECORD_NAME_LENGTH - 1);
    for (std::size_t index = 0; index < length; ++index)
    {
        const char character = line[index];
        name[index] = character == '\t' ? '\0' : character;
    }
}

void readEntry(std::ifstream& input, TrackRecordEntry& entry)
{
    readName(input, entry.name);

    std::string line;
    if (readLine(input, line))
    {
        entry.car = static_cast<std::int16_t>(parseNumber(line));
    }
    if (readLine(input, line))
    {
        entry.time = parseNumber(line);
    }
    if (readLine(input, line))
    {
        entry.mode = parseNumber(line);
    }
}

void readRecords(std::ifstream& input, TrackRecords& records)
{
    std::string line;
    readLine(input, line); // track name
    readLine(input, line); // track number
    readLine(input, line); // column headers

    readEntry(input, records.bestLap);
    for (auto& lapGroup : records.laps)
    {
        readLine(input, line); // group header
        for (auto& lap : lapGroup)
        {
            readEntry(input, lap);
        }
    }
}

}

extern "C" {

/* Reads the text record file (.ssf) with the user's best laps and rewrites
 * the binary counterpart (.stf). A non-zero clear flag writes an empty binary
 * file without reading text. */
std::int32_t fetchTrackRecords(void* gamePointer, std::int32_t trackNumber, std::int32_t clear)
{
    if (gamePointer == nullptr)
    {
        return 0;
    }

    auto& game = *static_cast<Game*>(gamePointer);
    TrackRecords records{};

    if (clear == 0)
    {
        const std::string path = buildTrackPath(game, trackNumber + 20);
        if (!path.empty())
        {
            std::ifstream input(nfs::win32::pathToUtf8(nfs::win32::resolvePath(nfs::win32::convertPath(path))));
            if (input.is_open())
            {
                readRecords(input, records);
            }
        }
    }

    const std::string path = buildTrackPath(game, trackNumber);
    if (!path.empty())
    {
        const std::string binaryPath = nfs::win32::pathToUtf8(nfs::win32::resolvePath(nfs::win32::convertPath(path)));
        std::ofstream output(binaryPath, std::ios::binary | std::ios::trunc);
        if (output.is_open())
        {
            output.write(reinterpret_cast<const char*>(&records), static_cast<std::streamsize>(sizeof records));
        }
    }

    return 0;
}

}
