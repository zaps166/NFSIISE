#include "game/cockpit.hpp"

#include "glide/glide.hpp"
#include "platform/file.hpp"
#include "win32/path.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <numbers>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nfs::game {

namespace {

struct Palette
{
    std::array<std::uint8_t, 256> red{};
    std::array<std::uint8_t, 256> green{};
    std::array<std::uint8_t, 256> blue{};
    std::array<std::uint8_t, 256> alpha{};
};

struct Shape
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::vector<std::uint8_t> indices;
    std::uint32_t texture = 0;
    std::uint32_t mirrorMaskTexture = 0;
    std::uint32_t textureGeneration = 0;
    std::int32_t interiorKey = -1;
    std::int32_t interiorX = 0;
    std::int32_t interiorY = 0;
    std::int32_t interiorWidth = 0;
    std::int32_t interiorHeight = 0;
    bool useExtraPalette = false;
};

struct Gauge
{
    bool valid = false;
    float baseX = 0.0F;
    float baseY = 0.0F;
    float radius = 0.0F;
    std::vector<float> angles;
};

struct DigitalPanel
{
    bool enabled = false;
    std::int32_t barLeft = 0;
    std::int32_t barTop = 0;
    std::int32_t barRight = 0;
    std::int32_t barBottom = 0;
    std::int32_t temperatureX = 0;
    std::int32_t temperatureY = 0;
    std::int32_t speedX = 0;
    std::int32_t speedY = 0;
    std::int32_t gearX = 0;
    std::int32_t gearY = 0;
};

struct Asset
{
    std::int32_t carIndex = -1;
    std::int32_t colorIndex = -1;
    Palette palette;
    Palette extraPalette;
    std::unordered_map<std::string, Shape> shapes;
    Gauge tachometer;
    Gauge speedometer;
    DigitalPanel digitalPanel;
};

struct MirrorRect
{
    bool valid = false;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

struct NeedleColors
{
    std::uint8_t coreR;
    std::uint8_t coreG;
    std::uint8_t coreB;
    std::uint8_t edgeR;
    std::uint8_t edgeG;
    std::uint8_t edgeB;
};

constexpr NeedleColors NEEDLE_COLORS[12] = {
    {34, 35, 49, 177, 177, 190},
    {235, 145, 146, 154, 190, 54},
    {56, 62, 0, 2, 2, 56},
    {44, 52, 71, 121, 130, 148},
    {235, 145, 146, 154, 184, 114},
    {99, 81, 0, 0, 0, 0},
    {0, 0, 36, 0, 128, 2},
    {32, 1, 0, 0, 43, 0},
    {128, 2, 56, 1, 0, 0},
    {28, 0, 128, 2, 21, 1},
    {0, 0, 34, 0, 128, 2},
    {59, 1, 0, 0, 31, 0},
};

/* Car color table (H, S, V, threshold) embedded in the game data; color
 * indices stored in the player configuration index this table directly. */
constexpr std::int32_t CAR_COLOR_TABLE[89][4] = {
    {0, 0, 210, 80},
    {0, 0, 60, 110},
    {254, 215, 249, 96},
    {253, 219, 133, 100},
    {249, 179, 101, 81},
    {28, 253, 209, 58},
    {13, 225, 249, 89},
    {42, 151, 89, 92},
    {89, 175, 63, 105},
    {150, 255, 230, 106},
    {169, 165, 177, 117},
    {211, 205, 132, 79},
    {127, 207, 100, 100},
    {25, 196, 200, 73},
    {0, 0, 120, 86},
    {248, 197, 210, 95},
    {120, 163, 211, 102},
    {163, 86, 211, 102},
    {26, 89, 250, 94},
    {43, 211, 239, 102},
    {15, 204, 244, 159},
    {26, 218, 255, 123},
    {53, 167, 176, 145},
    {246, 112, 247, 105},
    {228, 255, 125, 143},
    {88, 223, 101, 231},
    {8, 24, 48, 152},
    {136, 24, 240, 136},
    {249, 240, 135, 128},
    {32, 24, 255, 48},
    {253, 241, 248, 88},
    {26, 254, 255, 58},
    {142, 229, 55, 74},
    {160, 32, 37, 148},
    {20, 16, 255, 52},
    {128, 8, 224, 112},
    {254, 248, 176, 96},
    {163, 240, 129, 97},
    {40, 248, 238, 73},
    {206, 248, 46, 72},
    {70, 8, 255, 73},
    {78, 8, 31, 177},
    {253, 223, 165, 127},
    {170, 194, 70, 80},
    {5, 248, 198, 48},
    {254, 248, 216, 104},
    {31, 245, 255, 49},
    {109, 223, 165, 127},
    {45, 16, 86, 56},
    {162, 224, 55, 97},
    {70, 8, 255, 73},
    {8, 24, 48, 152},
    {254, 255, 224, 104},
    {26, 254, 255, 58},
    {176, 225, 136, 112},
    {70, 8, 255, 73},
    {0, 255, 208, 88},
    {88, 175, 45, 127},
    {163, 208, 97, 97},
    {45, 0, 254, 104},
    {8, 24, 48, 152},
    {26, 254, 255, 58},
    {142, 229, 55, 74},
    {128, 9, 224, 64},
    {0, 0, 200, 128},
    {252, 240, 135, 120},
    {45, 0, 254, 104},
    {254, 248, 216, 104},
    {136, 24, 240, 136},
    {8, 24, 16, 128},
    {26, 254, 255, 58},
    {163, 240, 129, 97},
    {157, 74, 250, 110},
    {78, 8, 31, 177},
    {163, 208, 97, 97},
    {254, 248, 176, 96},
    {131, 230, 27, 56},
    {26, 254, 255, 58},
    {2, 255, 176, 120},
    {206, 248, 54, 104},
    {107, 176, 30, 128},
    {128, 8, 255, 104},
    {254, 248, 216, 104},
    {26, 254, 255, 58},
    {45, 0, 14, 80},
    {163, 208, 97, 97},
    {45, 0, 254, 86},
    {254, 248, 216, 104},
    {0, 0, 0, 0},
};

constexpr std::uint8_t TRANSPARENT_INDEX = 0xFF;
constexpr std::uint8_t MIRROR_INTERIOR_FALLBACK = 0xFF;

struct Record
{
    std::size_t begin = 0;
    std::size_t end = 0;
};

std::uint16_t read16(const std::uint8_t* data)
{
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(data[0]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[1]) << 8));
}

std::uint32_t read32(const std::uint8_t* data)
{
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

bool readFile(const std::filesystem::path& relative, std::vector<std::uint8_t>& bytes)
{
    const std::filesystem::path path = nfs::win32::resolvePath(relative);
    std::string error;
    auto file = nfs::platform::File::open(path, nfs::platform::FileMode::Read, nfs::platform::FileCreate::OpenExisting, error);
    if (!file)
    {
        return false;
    }
    const std::uint64_t size = file->size(error);
    if (size == 0 || size > 64U * 1024U * 1024U)
    {
        return false;
    }
    bytes.resize(static_cast<std::size_t>(size));
    std::span<std::byte> span(reinterpret_cast<std::byte*>(bytes.data()), bytes.size());
    const std::int64_t read = file->read(span, error);
    return read == static_cast<std::int64_t>(bytes.size());
}

/* Decompresses the 0x30-family QFS streams used by two dashboard archives.
 * The stream starts with a Huffman table description followed by RLE and
 * raw-literal commands. */
class Qfs30BitReader
{
public:
    Qfs30BitReader(const std::vector<std::uint8_t>& data, std::size_t byteOffset)
        : m_data(data), m_bitPosition(byteOffset * 8U)
    {
    }

    bool read(unsigned int count, std::uint32_t& value)
    {
        if (count > 32U)
        {
            return false;
        }
        const std::size_t totalBits = m_data.size() * 8U;
        if (m_bitPosition > totalBits || count > totalBits - m_bitPosition)
        {
            return false;
        }
        value = 0;
        for (unsigned int index = 0; index < count; ++index)
        {
            const std::size_t position = m_bitPosition + index;
            value = (value << 1) | ((m_data[position >> 3] >> (7U - (position & 7U))) & 1U);
        }
        m_bitPosition += count;
        return true;
    }

    bool skip(unsigned int count)
    {
        if (count > 32U)
        {
            return false;
        }
        const std::size_t totalBits = m_data.size() * 8U;
        if (m_bitPosition > totalBits || count > totalBits - m_bitPosition)
        {
            return false;
        }
        m_bitPosition += count;
        return true;
    }

    std::uint32_t peek(unsigned int count) const
    {
        const std::size_t totalBits = m_data.size() * 8U;
        std::uint32_t value = 0;
        for (unsigned int index = 0; index < count; ++index)
        {
            const std::size_t position = m_bitPosition + index;
            const std::uint32_t bit = position < totalBits
                ? (m_data[position >> 3] >> (7U - (position & 7U))) & 1U
                : 0U;
            value = (value << 1) | bit;
        }
        return value;
    }

    bool decodeInt(std::uint32_t& value)
    {
        unsigned int zeros = 0;
        for (;;)
        {
            std::uint32_t bit = 0;
            if (!read(1, bit))
            {
                return false;
            }
            if (bit != 0)
            {
                break;
            }
            ++zeros;
            if (zeros > 29U)
            {
                return false;
            }
        }
        const unsigned int bits = zeros + 2U;
        std::uint32_t raw = 0;
        if (!read(bits, raw))
        {
            return false;
        }
        const std::uint64_t result = static_cast<std::uint64_t>(raw) + (1ULL << bits) - 4ULL;
        if (result > 0xFFFFFFFFULL)
        {
            return false;
        }
        value = static_cast<std::uint32_t>(result);
        return true;
    }

private:
    const std::vector<std::uint8_t>& m_data;
    std::size_t m_bitPosition;
};

bool decompressQfs30(const std::vector<std::uint8_t>& input, std::vector<std::uint8_t>& output)
{
    if (input.size() < 8 || input[0] != 0x30U || (input[1] != 0xFBU && input[1] != 0x32U))
    {
        return false;
    }
    const std::uint32_t expectedSize =
        (static_cast<std::uint32_t>(input[2]) << 16) |
        (static_cast<std::uint32_t>(input[3]) << 8) |
        static_cast<std::uint32_t>(input[4]);
    if (expectedSize == 0 || expectedSize > 32U * 1024U * 1024U)
    {
        return false;
    }
    const std::uint8_t special = input[5];
    Qfs30BitReader reader(input, 6);

    std::array<std::uint32_t, 16> counts{};
    std::array<std::uint32_t, 16> codeBase{};
    std::array<std::uint32_t, 16> codeLimit{};
    std::uint32_t cumulative = 0;
    std::uint32_t scaled = 0;
    std::uint32_t shift = 15;
    std::uint32_t maxLength = 0;
    bool terminated = false;
    for (std::uint32_t length = 1; length <= 15; ++length)
    {
        scaled <<= 1;
        codeBase[length] = scaled - cumulative;
        std::uint32_t count = 0;
        if (!reader.decodeInt(count) || count > 256U - cumulative)
        {
            return false;
        }
        counts[length] = count;
        scaled += count;
        cumulative += count;
        std::uint32_t limit = 0;
        if (count != 0)
        {
            limit = (scaled << shift) & 0xFFFFU;
        }
        codeLimit[length] = limit;
        maxLength = length;
        if (count != 0 && limit == 0)
        {
            codeLimit[length] = 0xFFFFFFFFU;
            terminated = true;
            break;
        }
        --shift;
    }
    if (!terminated || cumulative == 0)
    {
        return false;
    }

    std::array<bool, 256> used{};
    std::array<std::uint8_t, 256> symbols{};
    std::int32_t last = -1;
    for (std::uint32_t index = 0; index < cumulative; ++index)
    {
        std::uint32_t rank = 0;
        if (!reader.decodeInt(rank) || rank >= 256U - index)
        {
            return false;
        }
        std::uint32_t remaining = rank + 1U;
        bool found = false;
        for (std::uint32_t attempt = 0; attempt < 256U; ++attempt)
        {
            last = static_cast<std::int32_t>(static_cast<std::uint32_t>(last + 1) & 0xFFU);
            if (!used[static_cast<std::size_t>(last)])
            {
                if (--remaining == 0)
                {
                    found = true;
                    break;
                }
            }
        }
        if (!found)
        {
            return false;
        }
        used[static_cast<std::size_t>(last)] = true;
        symbols[index] = static_cast<std::uint8_t>(last);
    }

    std::array<std::uint8_t, 256> tableSymbols{};
    std::array<std::uint8_t, 256> tableLengths{};
    tableLengths.fill(0x40U);
    std::size_t tablePosition = 0;
    std::size_t symbolPosition = 0;
    std::uint32_t specialLength = 0;
    const std::uint32_t fillLimit = std::min<std::uint32_t>(maxLength, 8U);
    for (std::uint32_t length = 1; length <= fillLimit; ++length)
    {
        const std::uint32_t repetitions = 1U << (8U - length);
        for (std::uint32_t index = 0; index < counts[length]; ++index)
        {
            if (symbolPosition >= cumulative)
            {
                return false;
            }
            const std::uint8_t symbol = symbols[symbolPosition++];
            std::uint8_t tableLength = static_cast<std::uint8_t>(length);
            if (symbol == special)
            {
                specialLength = length;
                tableLength = 0x60U;
            }
            if (tablePosition + repetitions > tableSymbols.size())
            {
                return false;
            }
            for (std::uint32_t repeat = 0; repeat < repetitions; ++repeat)
            {
                tableSymbols[tablePosition] = symbol;
                tableLengths[tablePosition] = tableLength;
                ++tablePosition;
            }
        }
    }

    output.clear();
    output.reserve(expectedSize);
    auto decodeSymbol = [&](std::uint8_t& symbol) -> bool {
        const std::uint32_t top8 = reader.peek(8);
        const std::uint8_t length = tableLengths[top8];
        if (length != 0x40U && length != 0x60U)
        {
            symbol = tableSymbols[top8];
            return reader.skip(length);
        }
        std::uint32_t codeLength = 0;
        if (length == 0x60U)
        {
            codeLength = specialLength;
            if (codeLength == 0)
            {
                return false;
            }
        }
        else
        {
            const std::uint32_t top16 = reader.peek(16);
            codeLength = 9;
            while (codeLength <= 15U && top16 >= codeLimit[codeLength])
            {
                ++codeLength;
            }
            if (codeLength > 15U)
            {
                return false;
            }
        }
        std::uint32_t code = 0;
        if (!reader.read(codeLength, code) || code < codeBase[codeLength])
        {
            return false;
        }
        const std::uint32_t index = code - codeBase[codeLength];
        if (index >= cumulative)
        {
            return false;
        }
        symbol = symbols[index];
        return true;
    };

    while (true)
    {
        std::uint8_t symbol = 0;
        if (!decodeSymbol(symbol))
        {
            return false;
        }
        if (symbol == special)
        {
            std::uint32_t run = 0;
            if (!reader.decodeInt(run))
            {
                return false;
            }
            if (run != 0)
            {
                if (output.empty() || run > expectedSize - static_cast<std::uint32_t>(output.size()))
                {
                    return false;
                }
                const std::uint8_t value = output.back();
                output.insert(output.end(), static_cast<std::size_t>(run), value);
            }
            else
            {
                std::uint32_t flag = 0;
                if (!reader.read(1, flag))
                {
                    return false;
                }
                if (flag != 0)
                {
                    break;
                }
                std::uint32_t literal = 0;
                if (!reader.read(8, literal) || output.size() >= expectedSize)
                {
                    return false;
                }
                output.push_back(static_cast<std::uint8_t>(literal));
            }
        }
        else
        {
            if (output.size() >= expectedSize)
            {
                return false;
            }
            output.push_back(symbol);
        }
    }
    return output.size() == expectedSize;
}

/* Decompresses the QFS streams used by the dashboard archives. */
bool decompressQfs(const std::vector<std::uint8_t>& input, std::vector<std::uint8_t>& output)
{
    if (input.size() < 8)
    {
        return false;
    }
    if (input[0] == 'S' && input[1] == 'H' && input[2] == 'P' && input[3] == 'I')
    {
        output = input;
        return true;
    }
    if (input[0] == 0x30U)
    {
        return decompressQfs30(input, output);
    }

    const std::uint8_t header = input[0];
    if ((header & 0xFEU) != 0x10U)
    {
        return false;
    }
    if (input[1] != 0xFBU && input[1] != 0x32U)
    {
        return false;
    }

    std::size_t ip = 2;
    if ((header & 1U) != 0U)
    {
        ip += 3;
    }
    if (ip + 3 > input.size())
    {
        return false;
    }
    const std::uint32_t expectedSize =
        (static_cast<std::uint32_t>(input[ip]) << 16) |
        (static_cast<std::uint32_t>(input[ip + 1]) << 8) |
        static_cast<std::uint32_t>(input[ip + 2]);
    ip += 3;
    if (expectedSize == 0 || expectedSize > 32U * 1024U * 1024U)
    {
        return false;
    }

    output.clear();
    output.reserve(expectedSize);

    auto appendMatch = [&](std::uint32_t distance, std::uint32_t length) -> bool {
        if (distance == 0 || distance > output.size() || length > expectedSize)
        {
            return false;
        }
        for (std::uint32_t index = 0; index < length; ++index)
        {
            output.push_back(output[output.size() - distance]);
        }
        return true;
    };

    while (true)
    {
        if (ip >= input.size())
        {
            return false;
        }
        const std::uint8_t control = input[ip];
        std::uint32_t word = 0;
        for (std::size_t byteIndex = 0; byteIndex < 4 && ip + byteIndex < input.size(); ++byteIndex)
        {
            word |= static_cast<std::uint32_t>(input[ip + byteIndex]) << (byteIndex * 8);
        }

        if ((control & 0x80U) == 0U)
        {
            const std::uint8_t low = static_cast<std::uint8_t>(word & 0xFFU);
            const std::uint8_t high = static_cast<std::uint8_t>((word >> 8) & 0xFFU);
            if ((control & 3U) != 0U)
            {
                const std::uint32_t literals = control & 3U;
                if (ip + 2 + literals > input.size())
                {
                    return false;
                }
                output.insert(output.end(), input.begin() + static_cast<std::ptrdiff_t>(ip + 2), input.begin() + static_cast<std::ptrdiff_t>(ip + 2 + literals));
                ip += 2 + literals;
            }
            else
            {
                ip += 2;
            }
            const std::uint32_t distance = ((((static_cast<std::uint32_t>(low) >> 5) & 7U) << 8) | high) + 1U;
            const std::uint32_t length = ((word & 0x1CU) >> 2) + 3U;
            if (!appendMatch(distance, length))
            {
                return false;
            }
        }
        else if ((control & 0x40U) == 0U)
        {
            const std::uint8_t high = static_cast<std::uint8_t>((word >> 8) & 0xFFU);
            const std::uint32_t literals = static_cast<std::uint32_t>(high >> 6);
            if (ip + 3 + literals > input.size())
            {
                return false;
            }
            output.insert(output.end(), input.begin() + static_cast<std::ptrdiff_t>(ip + 3), input.begin() + static_cast<std::ptrdiff_t>(ip + 3 + literals));
            ip += 3 + literals;
            const std::uint8_t byte2 = static_cast<std::uint8_t>((word >> 16) & 0xFFU);
            const std::uint32_t distance = ((((static_cast<std::uint32_t>(high) & 0x3FU) << 8) | byte2) + 1U);
            const std::uint32_t length = (control & 0x3FU) + 4U;
            if (!appendMatch(distance, length))
            {
                return false;
            }
        }
        else if ((control & 0x20U) == 0U)
        {
            const std::uint32_t literals = control & 3U;
            if (ip + 4 + literals > input.size())
            {
                return false;
            }
            output.insert(output.end(), input.begin() + static_cast<std::ptrdiff_t>(ip + 4), input.begin() + static_cast<std::ptrdiff_t>(ip + 4 + literals));
            ip += 4 + literals;
            const std::uint32_t offset =
                ((word & 0x10U) << 12) |
                ((((word >> 8) & 0xFFU) << 8) | ((word >> 16) & 0xFFU));
            const std::uint32_t distance = offset + 1U;
            const std::uint32_t rotated = (word << 8) | (word >> 24);
            std::uint32_t lengthBits = (rotated >> 8) & 0xFFU;
            lengthBits >>= 2;
            const std::uint32_t lengthWord = (rotated & 0xFFFF00FFU) | (lengthBits << 8);
            const std::uint32_t length = (lengthWord & 0x3FFU) + 5U;
            if (!appendMatch(distance, length))
            {
                return false;
            }
        }
        else
        {
            if (control >= 0xFCU)
            {
                const std::uint32_t literals = control & 3U;
                if (ip + 1 + literals > input.size())
                {
                    return false;
                }
                output.insert(output.end(), input.begin() + static_cast<std::ptrdiff_t>(ip + 1), input.begin() + static_cast<std::ptrdiff_t>(ip + 1 + literals));
                break;
            }
            const std::uint32_t bytes = ((control & 0x1FU) + 1U) * 4U;
            if (ip + 1 + bytes > input.size())
            {
                return false;
            }
            output.insert(output.end(), input.begin() + static_cast<std::ptrdiff_t>(ip + 1), input.begin() + static_cast<std::ptrdiff_t>(ip + 1 + bytes));
            ip += 1 + bytes;
        }

        if (output.size() > expectedSize + 16U)
        {
            return false;
        }
    }

    return !output.empty();
}

std::string trimName(const std::uint8_t* data, std::size_t length)
{
    std::size_t actual = 0;
    while (actual < length && data[actual] != 0)
    {
        ++actual;
    }
    return std::string(reinterpret_cast<const char*>(data), actual);
}

bool parseArchive(const std::vector<std::uint8_t>& data, std::unordered_map<std::string, Record>& records)
{
    if (data.size() < 12 || data[0] != 'S' || data[1] != 'H' || data[2] != 'P' || data[3] != 'I')
    {
        return false;
    }

    const std::uint32_t totalSize = read32(data.data() + 4);
    const std::uint32_t count = read32(data.data() + 8);
    if (totalSize > data.size() || count == 0 || count > 256)
    {
        return false;
    }

    struct Entry
    {
        std::string name;
        std::uint32_t offset = 0;
    };
    std::vector<Entry> entries;
    entries.reserve(count);
    std::size_t pos = 12;
    for (std::uint32_t index = 0; index < count; ++index)
    {
        if (index == 0)
        {
            if (pos + 12 > data.size())
            {
                return false;
            }
            Entry entry;
            entry.name = trimName(data.data() + pos, 8);
            entry.offset = read32(data.data() + pos + 8);
            entries.push_back(std::move(entry));
            pos += 12;
        }
        else
        {
            if (pos + 8 > data.size())
            {
                return false;
            }
            Entry entry;
            entry.name = trimName(data.data() + pos, 4);
            entry.offset = read32(data.data() + pos + 4);
            entries.push_back(std::move(entry));
            pos += 8;
        }
    }

    std::vector<std::uint32_t> offsets;
    offsets.reserve(entries.size());
    for (const Entry& entry : entries)
    {
        if (entry.offset >= data.size())
        {
            return false;
        }
        offsets.push_back(entry.offset);
    }
    std::sort(offsets.begin(), offsets.end());
    offsets.erase(std::unique(offsets.begin(), offsets.end()), offsets.end());

    for (const Entry& entry : entries)
    {
        auto found = std::lower_bound(offsets.begin(), offsets.end(), entry.offset);
        const std::size_t nextIndex = static_cast<std::size_t>(found - offsets.begin());
        const std::size_t end = (nextIndex + 1 < offsets.size()) ? static_cast<std::size_t>(offsets[nextIndex + 1]) : static_cast<std::size_t>(totalSize);
        if (end <= entry.offset || end > data.size())
        {
            return false;
        }
        const Record record{static_cast<std::size_t>(entry.offset), end};
        records[entry.name] = record;
        if (entry.name.size() > 4 && entry.name.compare(0, 4, "GIMX") == 0)
        {
            records[entry.name.substr(4)] = record;
        }
    }
    return true;
}

const Record* findPaletteRecord(
    const std::unordered_map<std::string, Record>& records,
    const std::vector<std::uint8_t>& data)
{
    const auto palette = records.find("!pal");
    if (palette != records.end())
    {
        return &palette->second;
    }
    for (const auto& entry : records)
    {
        const Record& record = entry.second;
        if (record.end - record.begin >= 16U + 1024U &&
            record.begin < data.size() &&
            data[record.begin] == 0x2AU)
        {
            return &record;
        }
    }
    return nullptr;
}

void loadPalette(const std::vector<std::uint8_t>& data, const Record& record, Palette& palette)
{
    if (record.end - record.begin < 16 + 1024)
    {
        return;
    }
    const std::uint8_t* source = data.data() + record.begin + 16;
    for (std::size_t index = 0; index < 256; ++index)
    {
        const std::uint8_t* entry = source + index * 4;
        palette.blue[index] = entry[0];
        palette.green[index] = entry[1];
        palette.red[index] = entry[2];
        palette.alpha[index] = entry[3];
    }
}

std::array<std::int32_t, 3> hsvToPaletteChannels(std::int32_t hue, std::int32_t saturation, std::int32_t value)
{
    if (value <= 0)
    {
        return {0, 0, 0};
    }
    if (saturation <= 0)
    {
        return {value, value, value};
    }

    const std::int32_t scaledHue = hue * 6;
    std::int32_t sector = scaledHue >> 8;
    sector = std::clamp(sector, 0, 5);
    const std::int32_t fraction = scaledHue - sector * 256;
    const std::int32_t base = ((256 - saturation) * value) >> 8;
    const std::int32_t rise = ((256 - ((saturation * (256 - fraction)) >> 8)) * value) >> 8;
    const std::int32_t fall = ((256 - ((saturation * fraction) >> 8)) * value) >> 8;

    std::array<std::int32_t, 3> result{};
    switch (sector)
    {
    case 0:
        result = {value, rise, base};
        break;
    case 1:
        result = {fall, value, base};
        break;
    case 2:
        result = {base, value, rise};
        break;
    case 3:
        result = {base, fall, value};
        break;
    case 4:
        result = {rise, base, value};
        break;
    default:
        result = {value, base, fall};
        break;
    }
    for (std::int32_t& channel : result)
    {
        channel = std::clamp(channel, 0, 256);
    }
    return result;
}

void recolorCarPalette(std::int32_t colorIndex, Palette& palette)
{
    if (colorIndex < 0 || colorIndex >= static_cast<std::int32_t>(std::size(CAR_COLOR_TABLE)))
    {
        return;
    }
    const std::int32_t hue = CAR_COLOR_TABLE[colorIndex][0];
    const std::int32_t saturation = CAR_COLOR_TABLE[colorIndex][1];
    const std::int32_t value = CAR_COLOR_TABLE[colorIndex][2];
    const std::int32_t threshold = CAR_COLOR_TABLE[colorIndex][3];
    const std::array<std::int32_t, 3> target = hsvToPaletteChannels(hue, saturation, value);

    for (std::size_t index = 0; index < 256; ++index)
    {
        const std::int32_t red = palette.red[index];
        const std::int32_t green = palette.green[index];
        const std::int32_t blue = palette.blue[index];
        if (!(red < 0x56 && green >= 0x80 && blue < 0x56))
        {
            continue;
        }
        std::array<std::int32_t, 3> result{};
        const std::int32_t delta = (green - 0x80) - threshold;
        if (delta <= 0)
        {
            if (threshold <= 0)
            {
                continue;
            }
            for (std::size_t channel = 0; channel < result.size(); ++channel)
            {
                result[channel] = target[channel] * (green - 0x80) / threshold;
            }
        }
        else
        {
            const std::int32_t denominator = 0x7F - threshold;
            const std::array<std::int32_t, 3> highlight = {
                std::min(target[0] * 4, 255),
                std::min(target[1] * 4, 255),
                std::min(target[2] * 4, 255),
            };
            if (denominator <= 0)
            {
                result = highlight;
            }
            else
            {
                for (std::size_t channel = 0; channel < result.size(); ++channel)
                {
                    result[channel] = target[channel] +
                        ((highlight[channel] - target[channel]) * delta) / denominator;
                }
            }
        }

        if (red > 0 && blue > 0)
        {
            result[0] = std::min(result[0] + (red * 3) / 2, 255);
            result[1] = std::min(result[1] + (green - 0x80) / 2, 255);
            result[2] = std::min(result[2] + (blue * 3) / 2, 255);
        }
        palette.red[index] = static_cast<std::uint8_t>(std::clamp(result[0], 0, 255));
        palette.green[index] = static_cast<std::uint8_t>(std::clamp(result[1], 0, 255));
        palette.blue[index] = static_cast<std::uint8_t>(std::clamp(result[2], 0, 255));
    }
}

bool loadShape(const std::vector<std::uint8_t>& data, const Record& record, Shape& shape, bool mirrorFrame)
{
    if (record.end - record.begin < 16)
    {
        return false;
    }
    const std::uint8_t* source = data.data() + record.begin;
    if (source[0] != 0x7BU)
    {
        return false;
    }
    shape.width = read16(source + 4);
    shape.height = read16(source + 6);
    shape.x = static_cast<std::int32_t>(read16(source + 12));
    shape.y = static_cast<std::int32_t>(read16(source + 14));
    if (shape.width == 0 || shape.height == 0 || shape.width > 2048 || shape.height > 2048)
    {
        return false;
    }
    const std::size_t pixelCount = static_cast<std::size_t>(shape.width) * static_cast<std::size_t>(shape.height);
    if (record.end - record.begin < 16 + pixelCount)
    {
        return false;
    }
    shape.indices.assign(source + 16, source + 16 + pixelCount);

    if (mirrorFrame)
    {
        /* Every shipped mirr/mir1 asset uses a single connected, strictly
         * most frequent non-transparent palette index for the mirror. */
        std::array<std::uint32_t, 256> counts{};
        for (std::uint8_t index : shape.indices)
        {
            if (index != TRANSPARENT_INDEX)
            {
                ++counts[index];
            }
        }
        std::uint32_t bestCount = 0;
        std::uint8_t bestIndex = MIRROR_INTERIOR_FALLBACK;
        for (std::size_t index = 0; index < counts.size(); ++index)
        {
            if (counts[index] > bestCount)
            {
                bestCount = counts[index];
                bestIndex = static_cast<std::uint8_t>(index);
            }
        }
        if (bestCount == 0)
        {
            return true;
        }
        shape.interiorKey = bestIndex;
        std::int32_t minX = static_cast<std::int32_t>(shape.width);
        std::int32_t minY = static_cast<std::int32_t>(shape.height);
        std::int32_t maxX = -1;
        std::int32_t maxY = -1;
        for (std::int32_t y = 0; y < static_cast<std::int32_t>(shape.height); ++y)
        {
            for (std::int32_t x = 0; x < static_cast<std::int32_t>(shape.width); ++x)
            {
                if (shape.indices[static_cast<std::size_t>(y) * shape.width + static_cast<std::size_t>(x)] == bestIndex)
                {
                    minX = std::min(minX, x);
                    maxX = std::max(maxX, x);
                    minY = std::min(minY, y);
                    maxY = std::max(maxY, y);
                }
            }
        }
        if (maxX >= minX && maxY >= minY)
        {
            shape.interiorX = minX;
            shape.interiorY = minY;
            shape.interiorWidth = maxX - minX + 1;
            shape.interiorHeight = maxY - minY + 1;
        }
    }
    return true;
}

Gauge buildGauge(const std::vector<std::pair<float, float>>& points, std::size_t start, std::size_t count)
{
    Gauge gauge;
    if (count < 2 || start + count > points.size())
    {
        return gauge;
    }
    const float baseX = points[start].first;
    const float baseY = points[start].second;
    gauge.baseX = baseX;
    gauge.baseY = baseY;
    gauge.angles.reserve(count - 1);

    bool hasAngle = false;
    float lastAngle = 0.0F;
    for (std::size_t index = 1; index < count; ++index)
    {
        const float dx = points[start + index].first - baseX;
        const float dy = points[start + index].second - baseY;
        const float distance = std::hypot(dx, dy);
        if (index == 1)
        {
            gauge.radius = distance;
        }
        float angle = 0.0F;
        if (distance < 0.001F && hasAngle)
        {
            angle = lastAngle;
        }
        else
        {
            angle = std::atan2(dy, dx);
            if (hasAngle)
            {
                while (angle - lastAngle > std::numbers::pi_v<float>)
                {
                    angle -= 2.0F * std::numbers::pi_v<float>;
                }
                while (angle - lastAngle < -std::numbers::pi_v<float>)
                {
                    angle += 2.0F * std::numbers::pi_v<float>;
                }
            }
        }
        gauge.angles.push_back(angle);
        lastAngle = angle;
        hasAngle = true;
    }
    gauge.valid = gauge.radius > 0.0F && !gauge.angles.empty();
    return gauge;
}

void parseGaugeConfig(const std::vector<std::uint8_t>& data, const Record& record, const Shape& dash, Asset& asset)
{
    const std::size_t pixelCount = static_cast<std::size_t>(dash.width) * static_cast<std::size_t>(dash.height);
    const std::size_t configOffset = record.begin + 16 + pixelCount;
    if (configOffset + 8 > record.end)
    {
        return;
    }
    const std::uint8_t* source = data.data() + configOffset;
    const std::uint32_t nodeId = read32(source);
    const std::uint32_t pointCount = read32(source + 4);
    if (nodeId != 0x7CU || pointCount < 6 || configOffset + 8 + static_cast<std::size_t>(pointCount) * 8 > record.end)
    {
        return;
    }
    const std::size_t pairCount = static_cast<std::size_t>(pointCount);
    std::vector<std::pair<float, float>> points;
    points.reserve(pairCount);
    const std::uint8_t* values = source + 8;
    for (std::size_t index = 0; index < pairCount; ++index)
    {
        const std::int32_t x = static_cast<std::int32_t>(read32(values + index * 8));
        const std::int32_t y = static_cast<std::int32_t>(read32(values + index * 8 + 4));
        points.emplace_back(static_cast<float>(x), static_cast<float>(y));
    }

    if (pairCount >= 29)
    {
        asset.tachometer = buildGauge(points, 0, 12);
        asset.speedometer = buildGauge(points, 12, 17);
    }
    else if (pairCount >= 6 &&
             asset.shapes.find("dig0") != asset.shapes.end() &&
             asset.shapes.find("digC") != asset.shapes.end())
    {
        asset.digitalPanel.enabled = true;
        asset.digitalPanel.barLeft = static_cast<std::int32_t>(points[0].first);
        asset.digitalPanel.barTop = static_cast<std::int32_t>(points[0].second);
        asset.digitalPanel.barRight = static_cast<std::int32_t>(points[1].first);
        asset.digitalPanel.barBottom = static_cast<std::int32_t>(points[1].second);
        asset.digitalPanel.temperatureX = static_cast<std::int32_t>(points[2].first);
        asset.digitalPanel.temperatureY = static_cast<std::int32_t>(points[2].second);
        asset.digitalPanel.speedX = static_cast<std::int32_t>(points[3].first);
        asset.digitalPanel.speedY = static_cast<std::int32_t>(points[3].second);
        asset.digitalPanel.gearX = static_cast<std::int32_t>(points[4].first);
        asset.digitalPanel.gearY = static_cast<std::int32_t>(points[4].second);
    }
}

bool usesCarColor(std::int32_t carIndex)
{
    return carIndex == 5 || carIndex == 7;
}

bool loadAsset(std::int32_t carIndex, std::int32_t colorIndex, Asset& asset)
{
    char fileName[32] = {};
    std::snprintf(fileName, sizeof(fileName), "dsh%02d.qfs", static_cast<int>(carIndex));
    std::vector<std::uint8_t> compressed;
    if (!readFile(std::filesystem::path("gamedata") / "dashhud" / "pc" / fileName, compressed))
    {
        std::fprintf(stderr, "cockpit: cannot read %s\n", fileName);
        return false;
    }
    std::vector<std::uint8_t> archive;
    if (!decompressQfs(compressed, archive))
    {
        std::fprintf(stderr, "cockpit: unsupported %s compression\n", fileName);
        return false;
    }
    std::unordered_map<std::string, Record> records;
    if (!parseArchive(archive, records))
    {
        std::fprintf(stderr, "cockpit: invalid %s archive\n", fileName);
        return false;
    }
    const Record* paletteRecord = findPaletteRecord(records, archive);
    if (paletteRecord == nullptr)
    {
        std::fprintf(stderr, "cockpit: missing palette in %s\n", fileName);
        return false;
    }
    loadPalette(archive, *paletteRecord, asset.palette);
    if (carIndex == 5)
    {
        recolorCarPalette(colorIndex, asset.palette);
    }

    static const char* const SHAPE_NAMES[] = {
        "dash", "mirr", "mir1", "bit1", "bit2",
        "00cc", "04cw", "12cw", "18cw", "27cw", "38cw",
        "04cc", "12cc", "18cc", "27cc", "38cc",
        "dig0", "dig1", "dig2", "dig3", "dig4", "dig5", "dig6", "dig7", "dig8", "dig9",
        "digN", "digR", "digC", "tach",
        "r   ", "n   ", "1   ", "2   ", "3   ", "4   ", "5   ", "6   ",
    };
    for (const char* name : SHAPE_NAMES)
    {
        const auto found = records.find(name);
        if (found == records.end())
        {
            continue;
        }
        Shape shape;
        const bool mirrorFrame = (std::strcmp(name, "mirr") == 0 || std::strcmp(name, "mir1") == 0);
        if (loadShape(archive, found->second, shape, mirrorFrame))
        {
            asset.shapes.emplace(name, std::move(shape));
        }
    }
    const auto dashRecord = records.find("dash");
    const auto dashShape = asset.shapes.find("dash");
    if (dashRecord == records.end() || dashShape == asset.shapes.end())
    {
        std::fprintf(stderr, "cockpit: missing dashboard in %s\n", fileName);
        return false;
    }
    parseGaugeConfig(archive, dashRecord->second, dashShape->second, asset);
    if (carIndex == 7)
    {
        const std::filesystem::path extraPath = std::filesystem::path("gamedata") / "dashhud" / "pc" / "dsh07hd.fsh";
        std::vector<std::uint8_t> extraCompressed;
        if (!readFile(extraPath, extraCompressed))
        {
            std::fprintf(stderr, "cockpit: cannot read dsh07hd.fsh\n");
            return false;
        }
        std::vector<std::uint8_t> extraArchive;
        if (!decompressQfs(extraCompressed, extraArchive))
        {
            std::fprintf(stderr, "cockpit: unsupported dsh07hd.fsh compression\n");
            return false;
        }
        std::unordered_map<std::string, Record> extraRecords;
        if (!parseArchive(extraArchive, extraRecords))
        {
            std::fprintf(stderr, "cockpit: invalid dsh07hd.fsh archive\n");
            return false;
        }
        const Record* extraPaletteRecord = findPaletteRecord(extraRecords, extraArchive);
        if (extraPaletteRecord == nullptr)
        {
            std::fprintf(stderr, "cockpit: missing palette in dsh07hd.fsh\n");
            return false;
        }
        loadPalette(extraArchive, *extraPaletteRecord, asset.extraPalette);
        recolorCarPalette(colorIndex, asset.extraPalette);
        for (const char* name : {"ext0", "ext1"})
        {
            const auto found = extraRecords.find(name);
            if (found == extraRecords.end())
            {
                continue;
            }
            Shape shape;
            if (loadShape(extraArchive, found->second, shape, false))
            {
                shape.useExtraPalette = true;
                asset.shapes.emplace(name, std::move(shape));
            }
        }
    }
    asset.carIndex = carIndex;
    asset.colorIndex = colorIndex;
    return true;
}

void destroyAssetTextures(Asset& asset)
{
    const std::uint32_t generation = nfs::glide::device().overlayTextureGeneration();
    for (auto& entry : asset.shapes)
    {
        Shape& shape = entry.second;
        if (shape.texture != 0 && shape.textureGeneration == generation)
        {
            nfs::glide::device().destroyOverlayTexture(shape.texture);
        }
        if (shape.mirrorMaskTexture != 0 && shape.textureGeneration == generation)
        {
            nfs::glide::device().destroyOverlayTexture(shape.mirrorMaskTexture);
        }
        shape.texture = 0;
        shape.mirrorMaskTexture = 0;
        shape.textureGeneration = 0;
    }
}

bool ensureTexture(Asset& asset, Shape& shape)
{
    const std::uint32_t generation = nfs::glide::device().overlayTextureGeneration();
    if (shape.texture != 0 && shape.textureGeneration != generation)
    {
        shape.texture = 0;
        shape.mirrorMaskTexture = 0;
        shape.textureGeneration = 0;
    }
    if (shape.texture != 0)
    {
        return true;
    }
    if (shape.width == 0 || shape.height == 0 || shape.indices.empty())
    {
        return false;
    }
    const std::size_t pixelCount = static_cast<std::size_t>(shape.width) * static_cast<std::size_t>(shape.height);
    std::vector<std::uint8_t> rgba(pixelCount * 4);
    const bool mirrorFrame = shape.interiorKey >= 0;
    const Palette& palette = shape.useExtraPalette ? asset.extraPalette : asset.palette;
    /* Frame pixels in every shipped mirr/mir1 asset use opaque palette
     * entries. The separate mask texture marks the mirror interior so
     * bilinear filtering cannot blend a sentinel alpha into transparent
     * seams at the frame boundary. */
    for (std::size_t index = 0; index < pixelCount; ++index)
    {
        const std::uint8_t pixel = shape.indices[index];
        std::uint8_t alpha = 255;
        if (pixel == TRANSPARENT_INDEX)
        {
            alpha = 0;
        }
        else if (mirrorFrame && pixel == static_cast<std::uint8_t>(shape.interiorKey))
        {
            alpha = 255;
        }
        else if (palette.alpha[pixel] == 0)
        {
            alpha = 0;
        }
        rgba[index * 4] = palette.red[pixel];
        rgba[index * 4 + 1] = palette.green[pixel];
        rgba[index * 4 + 2] = palette.blue[pixel];
        rgba[index * 4 + 3] = alpha;
    }
    shape.texture = nfs::glide::device().createOverlayTexture(shape.width, shape.height, rgba.data());
    if (shape.texture == 0)
    {
        return false;
    }
    if (mirrorFrame)
    {
        std::vector<std::uint8_t> mask(pixelCount * 4, 0);
        for (std::size_t index = 0; index < pixelCount; ++index)
        {
            if (shape.indices[index] == static_cast<std::uint8_t>(shape.interiorKey))
            {
                mask[index * 4] = 255;
                mask[index * 4 + 1] = 255;
                mask[index * 4 + 2] = 255;
                mask[index * 4 + 3] = 255;
            }
        }
        shape.mirrorMaskTexture = nfs::glide::device().createOverlayTexture(shape.width, shape.height, mask.data());
        if (shape.mirrorMaskTexture == 0)
        {
            nfs::glide::device().destroyOverlayTexture(shape.texture);
            shape.texture = 0;
            return false;
        }
    }
    shape.textureGeneration = shape.texture != 0 ? generation : 0;
    return shape.texture != 0;
}

nfs::glide::OverlayVertex makeVertex(float x, float y, float u, float v, std::uint8_t red, std::uint8_t green, std::uint8_t blue, std::uint8_t alpha)
{
    nfs::glide::OverlayVertex vertex;
    vertex.x = x;
    vertex.y = y;
    vertex.u = u;
    vertex.v = v;
    vertex.r = red;
    vertex.g = green;
    vertex.b = blue;
    vertex.a = alpha;
    return vertex;
}

/* Maps the native 640x480 cockpit artwork onto the active overlay content.
 * On wide mode-3 frames the central 4:3 area keeps uniform proportions while
 * the dashboard side panels stretch to fill the window; mirrors stay in the
 * window corners at their natural proportions. On tall frames the cockpit
 * fits the width and hugs the bottom edge. */
struct CockpitLayout
{
    static constexpr float SPLIT_LEFT = 96.0F;
    static constexpr float SPLIT_RIGHT = 548.0F;

    float aspect = 1.0F;
    float margin = 0.0F;
    float leftScale = 1.0F;
    float rightStart = SPLIT_RIGHT;
    float rightScale = 1.0F;
    bool wide = false;
    bool narrow = false;

    void configure(float overlayAspect)
    {
        *this = CockpitLayout{};
        aspect = overlayAspect;
        if (overlayAspect > 1.0001F)
        {
            wide = true;
            const float inverse = 1.0F / aspect;
            margin = 640.0F * (1.0F - inverse) * 0.5F;
            const float leftDest = margin + SPLIT_LEFT * inverse;
            leftScale = leftDest / SPLIT_LEFT;
            const float rightDest = margin + SPLIT_RIGHT * inverse;
            rightStart = rightDest;
            rightScale = (640.0F - rightDest) / (640.0F - SPLIT_RIGHT);
        }
        else if (overlayAspect < 0.9999F)
        {
            narrow = true;
        }
        else
        {
            aspect = 1.0F;
        }
    }

    float mapX(float x) const
    {
        if (!wide)
        {
            return x;
        }
        if (x <= SPLIT_LEFT)
        {
            return x * leftScale;
        }
        if (x >= SPLIT_RIGHT)
        {
            return rightStart + (x - SPLIT_RIGHT) * rightScale;
        }
        return margin + x / aspect;
    }

    float mapY(float y) const
    {
        if (narrow)
        {
            return 480.0F - (480.0F - y) * aspect;
        }
        return y;
    }
};

CockpitLayout g_layout;

using SolidPoint = std::pair<float, float>;

std::size_t clipPolygonToX(
    const std::array<SolidPoint, 16>& input,
    std::size_t count,
    std::array<SolidPoint, 16>& output,
    float boundary,
    bool keepGreater)
{
    if (count == 0)
    {
        return 0;
    }

    const auto inside = [boundary, keepGreater](const SolidPoint& point) {
        return keepGreater ? point.first >= boundary : point.first <= boundary;
    };
    std::size_t outCount = 0;
    auto append = [&](const SolidPoint& point) {
        if (outCount > 0 && output[outCount - 1].first == point.first &&
            output[outCount - 1].second == point.second)
        {
            return;
        }
        output[outCount++] = point;
    };

    SolidPoint previous = input[count - 1];
    bool previousInside = inside(previous);
    for (std::size_t index = 0; index < count; ++index)
    {
        const SolidPoint current = input[index];
        const bool currentInside = inside(current);
        if (currentInside != previousInside)
        {
            const float dx = current.first - previous.first;
            const float t = dx != 0.0F ? (boundary - previous.first) / dx : 0.0F;
            append(SolidPoint{boundary, previous.second + (current.second - previous.second) * t});
        }
        if (currentInside)
        {
            append(current);
        }
        previous = current;
        previousInside = currentInside;
    }
    if (outCount > 1 && output[0].first == output[outCount - 1].first &&
        output[0].second == output[outCount - 1].second)
    {
        --outCount;
    }
    return outCount;
}

std::size_t mapCockpitSolidQuadWithLayout(
    const CockpitLayout& layout,
    const std::array<float, 8>& source,
    std::array<float, 48>& dest)
{
    std::array<SolidPoint, 16> polygon{};
    for (std::size_t index = 0; index < 4; ++index)
    {
        polygon[index] = SolidPoint{source[index * 2], source[index * 2 + 1]};
    }

    std::size_t triangles = 0;
    const auto emitPolygon = [&](const std::array<SolidPoint, 16>& points, std::size_t count) {
        if (count < 3)
        {
            return;
        }
        const SolidPoint first{layout.mapX(points[0].first), layout.mapY(points[0].second)};
        for (std::size_t index = 1; index + 1 < count && triangles < 8; ++index)
        {
            const SolidPoint second{layout.mapX(points[index].first), layout.mapY(points[index].second)};
            const SolidPoint third{layout.mapX(points[index + 1].first), layout.mapY(points[index + 1].second)};
            const std::size_t offset = triangles * 6;
            dest[offset] = first.first;
            dest[offset + 1] = first.second;
            dest[offset + 2] = second.first;
            dest[offset + 3] = second.second;
            dest[offset + 4] = third.first;
            dest[offset + 5] = third.second;
            ++triangles;
        }
    };

    if (!layout.wide)
    {
        emitPolygon(polygon, 4);
        return triangles;
    }

    std::array<SolidPoint, 16> clipped{};
    std::array<SolidPoint, 16> range{};
    const std::size_t leftCount = clipPolygonToX(polygon, 4, clipped, CockpitLayout::SPLIT_LEFT, false);
    emitPolygon(clipped, leftCount);

    std::size_t centerCount = clipPolygonToX(polygon, 4, clipped, CockpitLayout::SPLIT_LEFT, true);
    centerCount = clipPolygonToX(clipped, centerCount, range, CockpitLayout::SPLIT_RIGHT, false);
    emitPolygon(range, centerCount);

    const std::size_t rightCount = clipPolygonToX(polygon, 4, clipped, CockpitLayout::SPLIT_RIGHT, true);
    emitPolygon(clipped, rightCount);
    return triangles;
}

void drawTexturedQuad(
    std::uint32_t texture,
    float left,
    float top,
    float right,
    float bottom,
    float u0,
    float v0,
    float u1,
    float v1,
    std::int32_t mirrorTarget,
    std::uint32_t mirrorMaskTexture = 0)
{
    const nfs::glide::OverlayVertex vertices[6] = {
        makeVertex(left, top, u0, v0, 255, 255, 255, 255),
        makeVertex(right, top, u1, v0, 255, 255, 255, 255),
        makeVertex(right, bottom, u1, v1, 255, 255, 255, 255),
        makeVertex(left, top, u0, v0, 255, 255, 255, 255),
        makeVertex(right, bottom, u1, v1, 255, 255, 255, 255),
        makeVertex(left, bottom, u0, v1, 255, 255, 255, 255),
    };
    nfs::glide::device().drawOverlay(texture, mirrorMaskTexture, vertices, 6, mirrorTarget);
}

void drawSprite(Asset& asset, Shape& shape, std::int32_t x, std::int32_t y, std::int32_t mirrorTarget = -1)
{
    if (!ensureTexture(asset, shape))
    {
        return;
    }
    const float left = static_cast<float>(x);
    const float top = static_cast<float>(y);
    const float sourceRight = left + static_cast<float>(shape.width);
    const float sourceBottom = top + static_cast<float>(shape.height);

    if (mirrorTarget >= 0 && g_layout.wide)
    {
        const float width = static_cast<float>(shape.width) / g_layout.aspect;
        const float height = static_cast<float>(shape.height);
        const bool leftSide = left + static_cast<float>(shape.width) * 0.5F < 320.0F;
        const float destLeft = leftSide
            ? left / g_layout.aspect
            : 640.0F - (640.0F - sourceRight) / g_layout.aspect - width;
        drawTexturedQuad(
            shape.texture,
            destLeft,
            g_layout.mapY(top),
            destLeft + width,
            g_layout.mapY(top + height),
            0.0F,
            0.0F,
            1.0F,
            1.0F,
            mirrorTarget,
            shape.mirrorMaskTexture);
        return;
    }

    std::array<float, 4> breakpoints{left, sourceRight, 0.0F, 0.0F};
    std::size_t breakpointCount = 2;
    if (g_layout.wide)
    {
        if (left < CockpitLayout::SPLIT_LEFT && sourceRight > CockpitLayout::SPLIT_LEFT)
        {
            breakpoints[breakpointCount++] = CockpitLayout::SPLIT_LEFT;
        }
        if (left < CockpitLayout::SPLIT_RIGHT && sourceRight > CockpitLayout::SPLIT_RIGHT)
        {
            breakpoints[breakpointCount++] = CockpitLayout::SPLIT_RIGHT;
        }
        std::sort(breakpoints.begin(), breakpoints.begin() + static_cast<std::ptrdiff_t>(breakpointCount));
    }

    const float destTop = g_layout.mapY(top);
    const float destBottom = g_layout.mapY(sourceBottom);
    for (std::size_t i = 0; i + 1 < breakpointCount; ++i)
    {
        const float sliceLeft = breakpoints[i];
        const float sliceRight = breakpoints[i + 1];
        drawTexturedQuad(
            shape.texture,
            g_layout.mapX(sliceLeft),
            destTop,
            g_layout.mapX(sliceRight),
            destBottom,
            (sliceLeft - left) / static_cast<float>(shape.width),
            0.0F,
            (sliceRight - left) / static_cast<float>(shape.width),
            1.0F,
            mirrorTarget,
            mirrorTarget >= 0 ? shape.mirrorMaskTexture : 0);
    }
}

void drawSolidQuad(
    float x0,
    float y0,
    float x1,
    float y1,
    float x2,
    float y2,
    float x3,
    float y3,
    std::uint8_t red,
    std::uint8_t green,
    std::uint8_t blue,
    std::uint8_t alpha)
{
    const std::array<float, 8> source{x0, y0, x1, y1, x2, y2, x3, y3};
    std::array<float, 48> transformed{};
    const std::size_t triangleCount = mapCockpitSolidQuadWithLayout(g_layout, source, transformed);
    std::array<nfs::glide::OverlayVertex, 24> vertices{};
    for (std::size_t index = 0; index < triangleCount * 3; ++index)
    {
        vertices[index] = makeVertex(
            transformed[index * 2],
            transformed[index * 2 + 1],
            0.0F,
            0.0F,
            red,
            green,
            blue,
            alpha);
    }
    if (triangleCount != 0)
    {
        nfs::glide::device().drawOverlay(0, 0, vertices.data(), triangleCount * 3, -1);
    }
}

void drawLine(float x1, float y1, float x2, float y2, float halfWidth, std::uint8_t red, std::uint8_t green, std::uint8_t blue)
{
    const float dx = x2 - x1;
    const float dy = y2 - y1;
    const float length = std::hypot(dx, dy);
    if (length < 0.001F)
    {
        return;
    }
    const float nx = -dy / length * halfWidth;
    const float ny = dx / length * halfWidth;
    drawSolidQuad(
        x1 + nx,
        y1 + ny,
        x2 + nx,
        y2 + ny,
        x2 - nx,
        y2 - ny,
        x1 - nx,
        y1 - ny,
        red,
        green,
        blue,
        255);
}

float sampleGauge(const Gauge& gauge, float scaled)
{
    if (!gauge.valid || gauge.angles.empty())
    {
        return 0.0F;
    }
    const float maxIndex = static_cast<float>(gauge.angles.size() - 1);
    if (scaled <= 0.0F)
    {
        return gauge.angles[0];
    }
    if (scaled >= maxIndex)
    {
        return gauge.angles.back();
    }
    const std::size_t index = static_cast<std::size_t>(scaled);
    const float fraction = scaled - static_cast<float>(index);
    const float first = gauge.angles[index];
    const float second = gauge.angles[index + 1];
    return first + (second - first) * fraction;
}

void drawNeedle(const Gauge& gauge, float scaled, const NeedleColors& colors)
{
    if (!gauge.valid)
    {
        return;
    }
    const float angle = sampleGauge(gauge, scaled);
    const float tipX = gauge.baseX + std::cos(angle) * gauge.radius;
    const float tipY = gauge.baseY + std::sin(angle) * gauge.radius;
    drawLine(gauge.baseX, gauge.baseY, tipX, tipY, 1.5F, colors.edgeR, colors.edgeG, colors.edgeB);
    drawLine(gauge.baseX, gauge.baseY, tipX, tipY, 0.6F, colors.coreR, colors.coreG, colors.coreB);
}

const char* gearShapeName(std::int32_t gear)
{
    static constexpr const char* GEAR_SHAPES[] = {
        "r   ", "n   ", "1   ", "2   ", "3   ", "4   ", "5   ", "6   ",
    };
    if (gear < 0 || gear >= static_cast<std::int32_t>(std::size(GEAR_SHAPES)))
    {
        return nullptr;
    }
    return GEAR_SHAPES[gear];
}

const char* wheelShapeName(std::int32_t steering)
{
    /* Scale the original steering bands from the 3-unit neutral cutoff
     * to 12, preserving their proportions over the -127..127 range. */
    constexpr std::int32_t NEUTRAL_LIMIT = 12;
    constexpr std::int32_t SLIGHT_LIMIT = 18;
    constexpr std::int32_t QUARTER_LIMIT = 46;
    constexpr std::int32_t HALF_LIMIT = 65;
    constexpr std::int32_t FULL_LIMIT = 93;

    const std::int32_t magnitude = steering < 0 ? -steering : steering;
    if (magnitude < NEUTRAL_LIMIT)
    {
        return "00cc";
    }

    const bool clockwise = steering >= 0;
    if (magnitude < SLIGHT_LIMIT)
    {
        return clockwise ? "04cw" : "04cc";
    }
    if (magnitude < QUARTER_LIMIT)
    {
        return clockwise ? "12cw" : "12cc";
    }
    if (magnitude < HALF_LIMIT)
    {
        return clockwise ? "18cw" : "18cc";
    }
    if (magnitude < FULL_LIMIT)
    {
        return clockwise ? "27cw" : "27cc";
    }
    return clockwise ? "38cw" : "38cc";
}

MirrorRect mirrorRectFor(const Shape& shape)
{
    MirrorRect rect;
    if (shape.interiorKey < 0 || shape.interiorWidth <= 0 || shape.interiorHeight <= 0)
    {
        return rect;
    }
    rect.valid = true;
    rect.x = shape.x + shape.interiorX;
    rect.y = shape.y + shape.interiorY;
    rect.width = shape.interiorWidth;
    rect.height = shape.interiorHeight;
    return rect;
}

std::int32_t displaySpeedValue(std::int32_t speed, std::int32_t factor)
{
    const std::int64_t product = static_cast<std::int64_t>(speed) * static_cast<std::int64_t>(factor);
    const std::uint64_t value = static_cast<std::uint64_t>(product);
    const std::uint32_t low = static_cast<std::uint32_t>(value & 0xFFFFFFFFULL);
    const std::uint32_t high = static_cast<std::uint32_t>((value >> 32) & 0xFFFFFFFFULL);
    const std::uint32_t combined = (low >> 16) + (high << 16) + ((low >> 15) & 1U);
    const std::int32_t signedValue = static_cast<std::int32_t>(combined);
    const std::int32_t sign = signedValue >> 31;
    const std::uint32_t shiftedSign = static_cast<std::uint32_t>(sign) << 16;
    const std::uint32_t borrow = (static_cast<std::uint32_t>(sign) >> 16) & 1U;
    const std::uint32_t result = static_cast<std::uint32_t>(signedValue) - shiftedSign - borrow;
    return static_cast<std::int32_t>(result) >> 16;
}

void drawDigitalText(Asset& asset, const char* text, std::int32_t rightX, std::int32_t y)
{
    const std::size_t length = std::strlen(text);
    for (std::size_t index = length; index > 0; --index)
    {
        const char character = text[index - 1];
        const char* shapeName = nullptr;
        char digitName[5] = {'d', 'i', 'g', '\0', '\0'};
        if (character >= '0' && character <= '9')
        {
            digitName[3] = character;
            shapeName = digitName;
        }
        else if (character == 'N')
        {
            shapeName = "digN";
        }
        else if (character == 'R')
        {
            shapeName = "digR";
        }
        else if (character == static_cast<char>(0xB0))
        {
            shapeName = "digC";
        }
        if (shapeName == nullptr)
        {
            continue;
        }
        const auto found = asset.shapes.find(shapeName);
        if (found == asset.shapes.end())
        {
            continue;
        }
        Shape& shape = found->second;
        rightX -= static_cast<std::int32_t>(shape.width);
        drawSprite(asset, shape, rightX, y);
    }
}

class Cockpit
{
public:
    bool prepare(std::int32_t carIndex, std::int32_t speed, std::int32_t rpm, std::int32_t steering, bool mirrorEnabled, std::int32_t gear, std::int32_t unitsFactor, std::int32_t rpmMax, std::int32_t colorIndex)
    {
        if (carIndex < 0 || carIndex >= 12)
        {
            m_active = false;
            return false;
        }
        if (!ensureAsset(carIndex, colorIndex))
        {
            m_active = false;
            return false;
        }
        m_speed = speed;
        m_rpm = rpm;
        m_steering = steering;
        m_mirrorEnabled = mirrorEnabled;
        m_gear = gear;
        m_unitsFactor = unitsFactor;
        m_rpmMax = rpmMax;
        m_active = true;
        return true;
    }

    bool preload(std::int32_t carIndex, std::int32_t colorIndex)
    {
        if (carIndex < 0 || carIndex >= 12)
        {
            return false;
        }
        return ensureAsset(carIndex, colorIndex);
    }

    bool active() const
    {
        return m_active;
    }

    MirrorRect mirrorRect(bool second) const
    {
        const auto found = m_asset.shapes.find(second ? "mir1" : "mirr");
        if (found == m_asset.shapes.end())
        {
            return {};
        }
        return mirrorRectFor(found->second);
    }

    void draw()
    {
        if (!m_active)
        {
            return;
        }

        g_layout.configure(nfs::glide::device().overlayAspectFactor());

        auto show = [&](const char* name, std::int32_t offsetX = 0, std::int32_t offsetY = 0) -> Shape* {
            const auto found = m_asset.shapes.find(name);
            if (found == m_asset.shapes.end())
            {
                return nullptr;
            }
            Shape& shape = found->second;
            drawSprite(m_asset, shape, shape.x + offsetX, shape.y + offsetY);
            return &shape;
        };

        Shape* dash = nullptr;
        const auto dashFound = m_asset.shapes.find("dash");
        if (dashFound == m_asset.shapes.end())
        {
            return;
        }
        dash = &dashFound->second;
        drawSprite(m_asset, *dash, 0, 0);

        if (m_asset.carIndex == 7)
        {
            show("ext0");
            show("ext1");
        }

        if (m_mirrorEnabled)
        {
            showMirror("mirr", 0);
            if (m_asset.carIndex == 0)
            {
                showMirror("mir1", 1);
            }
        }

        if (m_asset.carIndex < 12)
        {
            const NeedleColors& colors = NEEDLE_COLORS[static_cast<std::size_t>(m_asset.carIndex)];
            const float tachScaled = static_cast<float>(m_rpm) * 65.0F / 65536.0F;
            const float speedScaled = static_cast<float>(m_speed) * 7864.0F / 4294967296.0F;
            drawNeedle(m_asset.tachometer, tachScaled, colors);
            drawNeedle(m_asset.speedometer, speedScaled, colors);
        }

        if (m_asset.carIndex == 2)
        {
            if (const char* name = gearShapeName(m_gear))
            {
                show(name);
            }
        }

        if (m_asset.digitalPanel.enabled)
        {
            const DigitalPanel& panel = m_asset.digitalPanel;
            if (m_rpmMax > 0 && panel.barRight > panel.barLeft && panel.barBottom > panel.barTop)
            {
                const std::int32_t range = panel.barRight - panel.barLeft;
                const std::int32_t width = std::clamp(
                    static_cast<std::int32_t>(static_cast<std::int64_t>(m_rpm) * range / m_rpmMax),
                    0,
                    range);
                if (width > 0)
                {
                    const auto tachFound = m_asset.shapes.find("tach");
                    std::uint8_t red = 47;
                    std::uint8_t green = 47;
                    std::uint8_t blue = 47;
                    std::uint8_t alpha = 255;
                    if (tachFound != m_asset.shapes.end() && !tachFound->second.indices.empty())
                    {
                        const std::uint8_t color = tachFound->second.indices.front();
                        red = m_asset.palette.red[color];
                        green = m_asset.palette.green[color];
                        blue = m_asset.palette.blue[color];
                        alpha = m_asset.palette.alpha[color];
                    }
                    const float right = static_cast<float>(panel.barLeft + width);
                    drawSolidQuad(
                        static_cast<float>(panel.barLeft),
                        static_cast<float>(panel.barTop),
                        right,
                        static_cast<float>(panel.barTop),
                        right,
                        static_cast<float>(panel.barBottom),
                        static_cast<float>(panel.barLeft),
                        static_cast<float>(panel.barBottom),
                        red,
                        green,
                        blue,
                        alpha);
                }
            }

            const std::int32_t factor = m_unitsFactor > 0 ? m_unitsFactor : 0x23CA5;
            char speedText[16] = {};
            std::snprintf(speedText, sizeof(speedText), "%d", displaySpeedValue(m_speed, factor));
            char gearText[2] = {0, 0};
            static constexpr char GEAR_CHARS[] = "RN123456";
            gearText[0] = (m_gear >= 0 && m_gear < 8) ? GEAR_CHARS[m_gear] : 'N';
            const char temperatureText[4] = {'6', '2', static_cast<char>(0xB0), 0};
            drawDigitalText(m_asset, gearText, panel.gearX, panel.gearY);
            drawDigitalText(m_asset, speedText, panel.speedX, panel.speedY);
            drawDigitalText(m_asset, temperatureText, panel.temperatureX, panel.temperatureY);
        }

        if (m_asset.carIndex != 3 && m_asset.carIndex != 4)
        {
            show("bit1");
            show("bit2");
        }
        show(wheelShapeName(m_steering));
    }

    void showMirror(const char* name, std::int32_t mirrorTarget)
    {
        const auto found = m_asset.shapes.find(name);
        if (found == m_asset.shapes.end())
        {
            return;
        }
        Shape& shape = found->second;
        drawSprite(m_asset, shape, shape.x, shape.y, mirrorTarget);
    }

private:
    bool ensureAsset(std::int32_t carIndex, std::int32_t colorIndex)
    {
        const bool colorChanged = usesCarColor(carIndex) && m_asset.colorIndex != colorIndex;
        if (m_asset.carIndex == carIndex && !colorChanged)
        {
            m_failedCarIndex = -1;
            m_failedColorIndex = -1;
            return true;
        }
        if (m_failedCarIndex == carIndex && m_failedColorIndex == colorIndex)
        {
            return false;
        }
        Asset loaded;
        if (!loadAsset(carIndex, colorIndex, loaded))
        {
            m_failedCarIndex = carIndex;
            m_failedColorIndex = colorIndex;
            return false;
        }
        destroyAssetTextures(m_asset);
        m_asset = std::move(loaded);
        m_failedCarIndex = -1;
        m_failedColorIndex = -1;
        return true;
    }

    Asset m_asset;
    bool m_active = false;
    bool m_mirrorEnabled = false;
    std::int32_t m_speed = 0;
    std::int32_t m_rpm = 0;
    std::int32_t m_steering = 0;
    std::int32_t m_gear = 1;
    std::int32_t m_unitsFactor = 0x23CA5;
    std::int32_t m_rpmMax = 6500;
    std::int32_t m_failedCarIndex = -1;
    std::int32_t m_failedColorIndex = -1;
};

Cockpit g_cockpit;

std::int32_t prepareCockpit(
    std::int32_t carIndex,
    std::int32_t speed,
    std::int32_t rpm,
    std::int32_t steering,
    std::int32_t mirrorEnabled,
    std::int32_t cameraMode,
    std::int32_t lookBehind,
    std::int32_t gear,
    std::int32_t unitsFactor,
    std::int32_t rpmMax,
    std::int32_t* values,
    std::int32_t colorIndex)
{
    if (values == nullptr)
    {
        return 0;
    }
    for (std::size_t index = 0; index < 16; ++index)
    {
        values[index] = 0;
    }

    const bool cockpitMode = (cameraMode == 0 && lookBehind == 0);
    if (!cockpitMode)
    {
        g_cockpit.prepare(-1, 0, 0, 0, false, 1, 0x23CA5, 6500, colorIndex);
        return 0;
    }

    const bool active = g_cockpit.prepare(carIndex, speed, rpm, steering, mirrorEnabled != 0, gear, unitsFactor, rpmMax, colorIndex);
    values[0] = active ? 1 : 0;
    if (!active)
    {
        return 0;
    }

    if (mirrorEnabled != 0)
    {
        const MirrorRect first = g_cockpit.mirrorRect(false);
        if (first.valid)
        {
            values[1] = 1;
            values[2] = first.x;
            values[3] = first.y;
            values[4] = first.width;
            values[5] = first.height;
        }
        const MirrorRect second = g_cockpit.mirrorRect(true);
        if (second.valid)
        {
            values[6] = 1;
            values[7] = second.x;
            values[8] = second.y;
            values[9] = second.width;
            values[10] = second.height;
        }
    }
    return 0;
}

void preloadCockpit(std::int32_t carIndex, std::int32_t colorIndex)
{
    g_cockpit.preload(carIndex, colorIndex);
}

void drawCockpit()
{
    g_cockpit.draw();
}

void adjustCockpitCameraOrientation(std::int32_t* matrix)
{
    if (matrix == nullptr)
    {
        return;
    }

    /* Pitch the cockpit camera slightly downward so the dashboard does not
     * hide the road. Values are 16.16 fixed point (about 6.87 degrees). */
    constexpr std::int64_t COS = 0xFE29;
    constexpr std::int64_t SIN = 0x1E9F;
    for (std::size_t row = 0; row < 3; ++row)
    {
        const std::int64_t up = matrix[3 + row];
        const std::int64_t forward = matrix[6 + row];
        matrix[3 + row] = static_cast<std::int32_t>((COS * up + SIN * forward) >> 16);
        matrix[6 + row] = static_cast<std::int32_t>((COS * forward - SIN * up) >> 16);
    }
}

}

}

namespace nfs::game {

std::size_t mapCockpitSolidQuad(
    float overlayAspect,
    const std::array<float, 8>& source,
    std::array<float, 48>& dest)
{
    CockpitLayout layout;
    layout.configure(overlayAspect);
    return mapCockpitSolidQuadWithLayout(layout, source, dest);
}

}

extern "C" {

std::int32_t cockpit_prepare_wrap(
    std::int32_t carIndex,
    std::int32_t speed,
    std::int32_t rpm,
    std::int32_t steering,
    std::int32_t mirrorEnabled,
    std::int32_t cameraMode,
    std::int32_t lookBehind,
    std::int32_t gear,
    std::int32_t unitsFactor,
    std::int32_t rpmMax,
    void* state,
    std::int32_t colorIndex)
{
    return nfs::game::prepareCockpit(
        carIndex,
        speed,
        rpm,
        steering,
        mirrorEnabled,
        cameraMode,
        lookBehind,
        gear,
        unitsFactor,
        rpmMax,
        static_cast<std::int32_t*>(state),
        colorIndex);
}

std::int32_t cockpit_preload_wrap(std::int32_t carIndex, std::int32_t colorIndex)
{
    nfs::game::preloadCockpit(carIndex, colorIndex);
    return 0;
}

std::int32_t cockpit_draw_wrap()
{
    nfs::game::drawCockpit();
    return 0;
}

std::int32_t cockpit_mirror_target_wrap(std::int32_t index)
{
    nfs::glide::device().setMirrorTarget(index);
    return 0;
}

std::int32_t cockpit_adjust_camera_wrap(void* matrix)
{
    nfs::game::adjustCockpitCameraOrientation(static_cast<std::int32_t*>(matrix));
    return 0;
}

}
