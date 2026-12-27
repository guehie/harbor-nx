#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

// Public HTTPS only. No cookies, credentials or downgrade redirects.
namespace https {
bool valid(const std::string& url);
bool get(const std::string& url, std::string& body, std::string& error, size_t maxBytes,
         const std::string& referer = "", std::string* finalUrl = nullptr);
void cancel(); // Stop in-flight requests. Join their workers before starting another.
} // namespace https

// One seekable HTTPS reader for FFmpeg. Same byte offsets and EOF rules as stream.
namespace remote {
bool open(const std::string& url, const std::string& referer, std::string& error);
void close();
int read(uint8_t* data, int n); // positive byte count, 0 at EOF, -1 on error
bool seek(int64_t absolute);
int64_t size(); // -1 when closed
std::string problem();
} // namespace remote
