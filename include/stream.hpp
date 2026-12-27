#pragma once
#include <cstdint>
#include <string>

namespace stream {
// Single foreground reader, addressed by byte offsets. No DNS or redirects.
bool valid(const std::string& url);
bool open(const std::string& url, std::string& error);
void close();
int read(uint8_t* data, int n); // positive byte count, 0 at EOF, -1 on error
bool seek(int64_t absolute);
int64_t size(); // -1 when closed
} // namespace stream
