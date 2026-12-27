#include "media_play.hpp"
#include <switch.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <sys/stat.h>
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"
#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#define DR_FLAC_IMPLEMENTATION
#include "dr_flac.h"

// A single audio device. Only the main thread submits PCM, including the
// soundtrack decoded by video::tick. Released buffer tags own the playback clock.
namespace music {
using std::string;
namespace {
constexpr size_t rate = 48000, block = 2048, slots = 6, capacity = rate;
alignas(4096) int16_t pcm[slots][block * 2];
AudioOutBuffer buffers[slots]{};
bool used[slots]{};
int16_t ring[capacity][2];
size_t head = 0, ready = 0, pending = 0;
uint64_t played = 0;
bool device = false, paused = false, eof = false;
unsigned inputHz = 0, phase = 0;
int16_t previous[2]{};
enum Codec { Soundtrack, Mp3, Wav, Flac };
Codec codec = Soundtrack;
drmp3 mp{};
drwav wave{};
drflac* flac = nullptr;
unsigned hz = 0, channels = 0;
double seconds = 0, base = 0;
string error;

void releaseDevice() {
    if (!device)
        return;
    if (!paused)
        audoutStopAudioOut();
    audoutExit();
    device = false;
}
bool openDevice() {
    head = ready = pending = played = 0;
    inputHz = phase = 0;
    std::fill_n(used, slots, false);
    if (R_FAILED(audoutInitialize())) {
        error = "无法打开主机的音频输出。";
        return false;
    }
    if (audoutGetSampleRate() != rate || audoutGetPcmFormat() != PcmFormat_Int16 ||
        (!paused && R_FAILED(audoutStartAudioOut()))) {
        audoutExit();
        error = "无法启动 48 kHz 立体声输出。";
        return false;
    }
    device = true;
    return true;
}
void reclaim() {
    while (pending) {
        AudioOutBuffer* done = nullptr;
        u32 count = 0;
        if (R_FAILED(audoutGetReleasedAudioOutBuffer(&done, &count))) {
            error = "无法读取音频输出状态。";
            return;
        }
        if (!count || !done)
            return;
        bool found = false;
        for (size_t i = 0; i < slots; ++i)
            if (used[i] && done == &buffers[i]) {
                found = true;
                used[i] = false;
                const auto frames = done->data_size / 4;
                played += frames;
                pending -= frames;
                break;
            }
        if (!found) {
            error = "音频输出缓冲状态异常。";
            return;
        }
    }
}
void submit() {
    for (size_t i = 0; i < slots && ready; ++i) {
        if (used[i])
            continue;
        const auto n = std::min(ready, block);
        if (n < block && !eof && pending)
            break;
        const size_t beforeWrap = std::min(n, capacity - head);
        std::memcpy(pcm[i], ring[head], beforeWrap * 4);
        if (n > beforeWrap)
            std::memcpy(pcm[i] + beforeWrap * 2, ring, (n - beforeWrap) * 4);
        buffers[i] = {nullptr, pcm[i], sizeof(pcm[i]), n * 4, 0};
        if (R_FAILED(audoutAppendAudioOutBuffer(&buffers[i]))) {
            error = "无法提交音频数据。";
            return;
        }
        used[i] = true;
        head = (head + n) % capacity;
        ready -= n;
        pending += n;
    }
}
bool moveTo(double sec) {
    const auto frame = uint64_t(sec * hz);
    bool ok = false;
    if (codec == Mp3)
        ok = drmp3_seek_to_pcm_frame(&mp, frame);
    if (codec == Wav)
        ok = drwav_seek_to_pcm_frame(&wave, frame);
    if (codec == Flac)
        ok = drflac_seek_to_pcm_frame(flac, frame);
    if (ok) {
        base = sec;
        eof = false;
    }
    return ok;
}
} // namespace

void stop() {
    releaseDevice();
    if (codec == Mp3)
        drmp3_uninit(&mp);
    if (codec == Wav)
        drwav_uninit(&wave);
    if (codec == Flac) {
        drflac_close(flac);
        flac = nullptr;
    }
    codec = Soundtrack;
    seconds = base = 0;
    hz = channels = 0;
    paused = eof = false;
}
bool start(const string& path, double position) {
    stop();
    error.clear();
    if (!path.empty()) {
        uint64_t length = 0;
        auto ext = path.substr(path.rfind('.') + 1);
        for (char& c : ext)
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        if (ext == "mp3" && drmp3_init_file(&mp, path.c_str(), nullptr)) {
            codec = Mp3;
            hz = mp.sampleRate;
            channels = mp.channels;
            length = drmp3_get_pcm_frame_count(&mp);
        } else if (ext == "wav" && drwav_init_file(&wave, path.c_str(), nullptr)) {
            codec = Wav;
            hz = wave.sampleRate;
            channels = wave.channels;
            length = wave.totalPCMFrameCount;
        } else if (ext == "flac" && (flac = drflac_open_file(path.c_str(), nullptr))) {
            codec = Flac;
            hz = flac->sampleRate;
            channels = flac->channels;
            length = flac->totalPCMFrameCount;
        }
        if (!length || hz < 8000 || hz > 192000 || !channels || channels > 2) {
            error = "无法读取音轨。支持单声道或双声道 MP3、WAV 和 FLAC。";
            stop();
            return false;
        }
        seconds = double(length) / hz;
        if (position > 0 && position < seconds && !moveTo(position)) {
            error = "无法定位到上次进度。";
            stop();
            return false;
        }
    }
    if (!openDevice()) {
        stop();
        return false;
    }
    return true;
}
void pause(bool value) {
    if (!device || paused == value)
        return;
    if (R_FAILED(value ? audoutStopAudioOut() : audoutStartAudioOut())) {
        error = "切换音频状态失败。";
        return;
    }
    paused = value;
}
void flush() {
    // Reopen the output on seek so no in-flight buffer is overwritten before release.
    if (device) {
        releaseDevice();
        openDevice();
    }
}
void enqueue(const int16_t* src, size_t frames, unsigned sampleRate) {
    if (!device || !src || !frames || !error.empty())
        return;
    if (sampleRate < 8000 || sampleRate > 192000) {
        error = "音频采样率不受支持。";
        return;
    }
    if (inputHz != sampleRate) {
        inputHz = sampleRate;
        phase = 0;
        previous[0] = src[0];
        previous[1] = src[1];
    }
    if (frames > capacity * 4 || (phase + frames * rate) / sampleRate > capacity - ready) {
        error = "音轨数据超过可用缓冲。";
        return;
    }
    // Linear conversion with a persistent fractional phase across decoder packets.
    for (size_t i = 0; i < frames; ++i, src += 2) {
        phase += rate;
        while (phase >= inputHz) {
            phase -= inputHz;
            auto* target = ring[(head + ready++) % capacity];
            for (int c = 0; c < 2; ++c)
                target[c] = src[c] + int64_t(previous[c] - src[c]) * phase / int64_t(rate);
        }
        previous[0] = src[0];
        previous[1] = src[1];
    }
}
bool seek(double sec) {
    if (!device || !moveTo(sec))
        return false;
    flush();
    return device;
}
bool pump() {
    if (!device || !error.empty())
        return false;
    if (paused)
        return true;
    reclaim();
    if (!error.empty())
        return false;
    while (codec != Soundtrack && !eof && pending + ready < block * slots && error.empty()) {
        static int16_t input[2048 * 2];
        size_t n = 0;
        if (codec == Mp3)
            n = drmp3_read_pcm_frames_s16(&mp, 2048, input);
        if (codec == Wav)
            n = drwav_read_pcm_frames_s16(&wave, 2048, input);
        if (codec == Flac)
            n = drflac_read_pcm_frames_s16(flac, 2048, input);
        if (!n) {
            eof = true;
            break;
        }
        if (channels == 1)
            for (size_t i = n; i-- > 0;)
                input[2 * i] = input[2 * i + 1] = input[i];
        enqueue(input, n, hz);
    }
    if (!error.empty())
        return false;
    submit();
    return error.empty() && (!eof || pending || ready);
}
double elapsed() {
    return base + double(played) / rate;
}
double duration() {
    return seconds;
}
const string& problem() {
    return error;
}
} // namespace music
