#pragma once
#include <switch.h>
#include <cstdlib>
#include <string>
#include <vector>
#define JSMN_STATIC
#define JSMN_STRICT
#define JSMN_PARENT_LINKS
#include "jsmn.h"

namespace media {
// The API escapes query separators as \u0026. Decode JSON strings once, leaving
// the exact URL, including the order and encoding of its query parameters, intact.
struct Json {
    std::string body;
    std::vector<jsmntok_t> tokens;
    bool parse() {
        jsmn_parser parser;
        jsmn_init(&parser);
        tokens.resize(49152);
        int n = jsmn_parse(&parser, body.data(), body.size(), tokens.data(), tokens.size());
        if (n <= 0) {
            tokens.clear();
            return false;
        }
        tokens.resize(n);
        return true;
    }
    int next(int i) const {
        int end = tokens[i++].end;
        while (i < int(tokens.size()) && tokens[i].start < end)
            ++i;
        return i;
    }
    int field(int obj, const char* key) const {
        if (obj < 0 || tokens[obj].type != JSMN_OBJECT)
            return -1;
        for (int i = obj + 1; i + 1 < int(tokens.size()) && tokens[i + 1].start < tokens[obj].end;
             i = next(i + 1))
            if (body.compare(tokens[i].start, tokens[i].end - tokens[i].start, key) == 0)
                return i + 1;
        return -1;
    }
    std::string value(int obj, const char* key) const {
        int i = field(obj, key);
        if (i < 0 || (tokens[i].type != JSMN_STRING && tokens[i].type != JSMN_PRIMITIVE))
            return {};
        auto s = body.substr(tokens[i].start, tokens[i].end - tokens[i].start);
        if (s.find('\\') == std::string::npos)
            return s;
        std::string out;
        for (size_t j = 0; j < s.size(); j++) {
            if (s[j] != '\\') {
                out += s[j];
                continue;
            }
            if (++j == s.size())
                return {};
            if (s[j] == 'u') {
                if (j + 4 >= s.size())
                    return {};
                uint32_t cp = strtoul(s.substr(j + 1, 4).c_str(), nullptr, 16);
                j += 4;
                if (cp >= 0xd800 && cp <= 0xdbff && j + 6 < s.size() && s.compare(j + 1, 2, "\\u") == 0) {
                    uint32_t low = strtoul(s.substr(j + 3, 4).c_str(), nullptr, 16);
                    if (low >= 0xdc00 && low <= 0xdfff) {
                        cp = 0x10000 + (cp - 0xd800) * 1024 + low - 0xdc00;
                        j += 6;
                    }
                }
                uint8_t buf[4];
                auto count = encode_utf8(buf, cp);
                if (count < 1 || cp < 32)
                    return {};
                out.append(reinterpret_cast<const char*>(buf), count);
            } else
                out += std::string("\"\\/").find(s[j]) != std::string::npos ? s[j] : ' ';
        }
        return out;
    }
};
} // namespace media
