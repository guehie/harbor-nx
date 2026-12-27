#pragma once
#include "ui.hpp"
namespace video {
bool open(const std::string& path, std::string& error, const std::string& referer = "");
bool segmented();
bool live();
bool buffering();
std::string problem();
void close();
double duration();
bool seek(double seconds);
bool seeking();
bool tick(double seconds); // false = EOF or decoding failure
} // namespace video
namespace music {
bool start(const std::string& path, double timeSec);
bool pump();
bool seek(double sec);
double elapsed();
double duration();
const std::string& problem();
void pause(bool paused);
void flush();
void stop();
void enqueue(const int16_t* stereoFrames, size_t nframes, unsigned hz);
} // namespace music
namespace ui {
void playback(string title, double pos, double duration, bool paused, Fn toggle, Fn prev, Fn next, Fn stop,
              std::function<void(double)> seek, bool live = false, bool buffering = false,
              bool video = false);
void endPlayback();
void videoFrame(const uint32_t* data, int width, int height, int pitchPixels);
} // namespace ui
