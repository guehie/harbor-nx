#pragma once
#include <string>
#include <cstdint>
namespace hls {
bool open(const std::string& url, const std::string& referer, std::string& error);
int read(uint8_t* dst, int size);
bool waiting();
bool live();
std::string problem();
void close();
} // namespace hls
