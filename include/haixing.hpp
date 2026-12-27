#pragma once
#include "ui.hpp"
namespace online {
bool roomLink(const std::string& url);
void openRoom(const std::string& url);
void sportsRoom();
} // namespace online
namespace haixing {
ui::Item liveItem();
ui::Item scheduleItem();
bool back();
void tick();
void stop();
} // namespace haixing
namespace app {
void bookmarkRoom(const std::string& name, const std::string& url);
}
