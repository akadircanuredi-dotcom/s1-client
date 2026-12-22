#pragma once

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace VeyloraSig
{
inline constexpr size_t kMaxRawDbBytes = 256u * 1024u;

struct Entry
{
    std::string id;
    uint8_t severity = 0; // 0=log, 1=kick, 2=ban (authoritative decision stays on server)
    std::string value;
};

struct BytePattern
{
    std::string id;
    uint8_t severity = 0;
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask;
};

struct Database
{
    uint32_t version = 0;
    std::vector<Entry> processes;
    std::vector<Entry> windows;
    std::vector<Entry> modules;
    std::vector<Entry> drivers;
    std::vector<Entry> sha256;
    std::vector<BytePattern> patterns;
    std::vector<Entry> crc32;
    std::vector<Entry> fileMappings;
    std::vector<Entry> registry;
};

inline bool DecompressLz(const uint8_t* input, size_t inputLen, size_t expectedRawLen, std::vector<uint8_t>& output)
{
    output.clear();
    if (expectedRawLen > kMaxRawDbBytes)
    {
        return false;
    }
    output.reserve(expectedRawLen);
    size_t ip = 0;
    while (ip < inputLen)
    {
        const uint8_t token = input[ip++];
        if (token < 128u)
        {
            const size_t litLen = static_cast<size_t>(token) + 1u;
            if (ip + litLen > inputLen || output.size() + litLen > expectedRawLen)
            {
                return false;
            }
            output.insert(output.end(), input + ip, input + ip + litLen);
            ip += litLen;
        }
        else
        {
            const size_t matchLen = static_cast<size_t>(token - 128u) + 3u;
            if (ip + 2u > inputLen || output.size() + matchLen > expectedRawLen)
            {
                return false;
            }
            const size_t dist = (static_cast<size_t>(input[ip]) << 8) | static_cast<size_t>(input[ip + 1]);
            ip += 2u;
            if (dist == 0 || dist > output.size())
            {
                return false;
            }
            for (size_t k = 0; k < matchLen; ++k)
            {
                const uint8_t b = output[output.size() - dist];
                output.push_back(b);
            }
        }
    }
    return output.size() == expectedRawLen;
}

inline bool ParseBytePattern(const std::string& text, std::vector<uint8_t>& outBytes, std::vector<uint8_t>& outMask)
{
    outBytes.clear();
    outMask.clear();
    size_t i = 0;
    auto hexVal = [](char c) -> int
    {
        if (c >= '0' && c <= '9')
        {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f')
        {
            return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F')
        {
            return c - 'A' + 10;
        }
        return -1;
    };

    while (i < text.size())
    {
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == ','))
        {
            ++i;
        }
        if (i >= text.size())
        {
            break;
        }
        size_t end = i;
        while (end < text.size() && text[end] != ' ' && text[end] != '\t' && text[end] != ',')
        {
            ++end;
        }
        const size_t tokLen = end - i;
        if ((tokLen == 2 && text[i] == '?' && text[i + 1] == '?') || (tokLen == 1 && text[i] == '?'))
        {
            outBytes.push_back(0);
            outMask.push_back(0);
        }
        else if (tokLen == 2)
        {
            const int hi = hexVal(text[i]);
            const int lo = hexVal(text[i + 1]);
            if (hi < 0 || lo < 0)
            {
                return false;
            }
            outBytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
            outMask.push_back(0xFFu);
        }
        else
        {
            return false;
        }
        if (outBytes.size() > 128u)
        {
            return false;
        }
        i = end;
    }
    return !outBytes.empty();
}

inline bool ParseCanonicalDb(const std::string& text, Database& outDb)
{
    Database parsed;
    size_t pos = 0;
    auto nextLine = [&](std::string& line) -> bool
    {
        if (pos >= text.size())
        {
            return false;
        }
        const size_t nl = text.find('\n', pos);
        if (nl == std::string::npos)
        {
            line = text.substr(pos);
            pos = text.size();
        }
        else
        {
            line = text.substr(pos, nl - pos);
            pos = nl + 1;
        }
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        return true;
    };

    std::string line;
    if (!nextLine(line) || line != "V1")
    {
        return false;
    }
    if (!nextLine(line))
    {
        return false;
    }
    char* endPtr = nullptr;
    const unsigned long ver = std::strtoul(line.c_str(), &endPtr, 10);
    if (endPtr == line.c_str())
    {
        return false;
    }
    parsed.version = static_cast<uint32_t>(ver);

    while (nextLine(line))
    {
        if (line.size() < 5 || line[1] != ':')
        {
            continue;
        }
        const char cat = line[0];
        const size_t p1 = line.find('|', 2);
        const size_t p2 = p1 != std::string::npos ? line.find('|', p1 + 1) : std::string::npos;
        if (p1 == std::string::npos || p2 == std::string::npos)
        {
            continue;
        }
        Entry e;
        e.id = line.substr(2, p1 - 2);
        e.severity = static_cast<uint8_t>(std::atoi(line.substr(p1 + 1, p2 - p1 - 1).c_str()));
        e.value = line.substr(p2 + 1);
        if (e.id.empty() || e.id.size() > 64 || e.value.empty())
        {
            continue;
        }

        switch (cat)
        {
        case 'P':
            parsed.processes.push_back(std::move(e));
            break;
        case 'W':
            parsed.windows.push_back(std::move(e));
            break;
        case 'M':
            parsed.modules.push_back(std::move(e));
            break;
        case 'D':
            parsed.drivers.push_back(std::move(e));
            break;
        case 'H':
            parsed.sha256.push_back(std::move(e));
            break;
        case 'C':
            parsed.crc32.push_back(std::move(e));
            break;
        case 'F':
            parsed.fileMappings.push_back(std::move(e));
            break;
        case 'R':
            parsed.registry.push_back(std::move(e));
            break;
        case 'B':
        {
            BytePattern pat;
            pat.id = std::move(e.id);
            pat.severity = e.severity;
            if (ParseBytePattern(e.value, pat.bytes, pat.mask))
            {
                parsed.patterns.push_back(std::move(pat));
            }
            break;
        }
        default:
            break;
        }
    }

    outDb = std::move(parsed);
    return true;
}

inline bool BufferContainsPattern(const uint8_t* data, size_t dataLen, const BytePattern& pat)
{
    const size_t patLen = pat.bytes.size();
    if (patLen == 0 || dataLen < patLen)
    {
        return false;
    }
    const size_t limit = dataLen - patLen;
    for (size_t i = 0; i <= limit; ++i)
    {
        bool matched = true;
        for (size_t j = 0; j < patLen; ++j)
        {
            if (pat.mask[j] != 0 && data[i + j] != pat.bytes[j])
            {
                matched = false;
                break;
            }
        }
        if (matched)
        {
            return true;
        }
    }
    return false;
}
} // namespace VeyloraSig
