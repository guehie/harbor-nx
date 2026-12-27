#pragma once
#include "ui.hpp"
namespace online {
void play(std::string title, std::string url, std::string referer = "", ui::Fn prev = {}, ui::Fn next = {});
bool active();
void tick();
void stop();
void web(const std::string& url, const std::string& whitelist);
} // namespace online
