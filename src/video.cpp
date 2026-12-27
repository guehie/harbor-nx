// SD, private LAN and public HTTPS via bounded custom readers. FFmpeg is built without URL protocols or
// networking.
#include "media_play.hpp"
#include "stream.hpp"
#include "https.hpp"
#include "hls.hpp"
#include <switch.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <limits>
#include <sys/stat.h>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
namespace video {
namespace {
using namespace std;
FILE* file = nullptr;
int64_t length = 0, cursor = 0;
enum class Source { File, Lan, Https, Hls };
Source source = Source::File;
bool probing = false, stalled = false, mutedNotice = false;
uint64_t probeEnd = 0;
AVIOContext* io = nullptr;
AVFormatContext* format = nullptr;
AVCodecContext *picture = nullptr, *audio = nullptr;
AVPacket* pkt = nullptr;
AVFrame* decoded = nullptr;
SwsContext* scaler = nullptr;
SwrContext* resampler = nullptr;
int vi = -1, ai = -1;
double start = 0, seconds = 0, lastTime = 0, interval = 0;
bool eof = false, first = true, needFrame = false;
struct Image {
    AVFrame* frame;
    double time;
};
deque<Image> pending;
vector<uint32_t> pixels;
int readBytes(void*, uint8_t* out, int n) {
    if (source == Source::Hls) {
        // find_stream_info retries EAGAIN indefinitely, so bound the initial probe.
        int got;
        while ((got = hls::read(out, n)) == -2 && probing) {
            if (armGetSystemTick() >= probeEnd)
                return AVERROR(EIO);
            svcSleepThread(10000000);
        }
        if (got == -2) {
            stalled = true;
            return AVERROR(EAGAIN);
        }
        return got > 0 ? got : got == 0 ? AVERROR_EOF : AVERROR(EIO);
    }
    if (source != Source::File) {
        int nread = source == Source::Https ? remote::read(out, n) : stream::read(out, n);
        if (nread > 0) {
            cursor += nread;
            return nread;
        }
        return nread == 0 ? AVERROR_EOF : AVERROR(EIO);
    }
    int done = int(fread(out, 1, n, file));
    return done ? done : ferror(file) ? AVERROR(EIO) : AVERROR_EOF;
}
int64_t seekBytes(void*, int64_t n, int whence) {
    whence &= ~AVSEEK_FORCE;
    if (whence == AVSEEK_SIZE)
        return length;
    if (source != Source::File) {
        if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END)
            return AVERROR(EINVAL);
        int64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? cursor : length;
        if (n < -base || n > length - base ||
            !(source == Source::Https ? remote::seek(base + n) : stream::seek(base + n)))
            return AVERROR(EIO);
        return cursor = base + n;
    }
    if ((whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) || fseeko(file, n, whence))
        return AVERROR(EIO);
    return ftello(file);
}
void discard() {
    for (auto& f : pending)
        av_frame_free(&f.frame);
    pending.clear();
}
AVCodecContext* decoder(int id) {
    auto* pars = format->streams[id]->codecpar;
    const auto* codec = avcodec_find_decoder(pars->codec_id);
    if (!codec)
        return nullptr;
    auto c = avcodec_alloc_context3(codec);
    if (!c)
        return nullptr;
    if (avcodec_parameters_to_context(c, pars) < 0) {
        avcodec_free_context(&c);
        return nullptr;
    }
    c->thread_count = 1;
    c->max_pixels = 2048 * 1152;
    c->pkt_timebase = format->streams[id]->time_base;
    if (avcodec_open2(c, codec, nullptr) < 0)
        avcodec_free_context(&c);
    return c;
}
double stamp(AVFrame* frame, int id, double fallback) {
    if (frame->best_effort_timestamp == AV_NOPTS_VALUE)
        return fallback;
    return frame->best_effort_timestamp * av_q2d(format->streams[id]->time_base) - start;
}
bool display(AVFrame* f) {
    if (f->width < 1 || f->height < 1 || f->width > 4096 || f->height > 4096)
        return false;
    double aspect = double(f->width) / f->height;
    auto sar = av_guess_sample_aspect_ratio(format, format->streams[vi], f);
    if (sar.num > 0 && sar.den > 0)
        aspect *= av_q2d(sar);
    if (aspect < .1 || aspect > 10)
        return false;
    int w = min(1280, int(720 * aspect)) & ~1, h = min(720, int(1280 / aspect)) & ~1;
    scaler = sws_getCachedContext(scaler, f->width, f->height, AVPixelFormat(f->format), w, h,
                                  AV_PIX_FMT_RGBA, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
    if (!scaler)
        return false;
    int pitch = (w + 15) & ~15;
    pixels.resize(size_t(pitch) * h + 64);
    uint8_t* dest[] = {reinterpret_cast<uint8_t*>(pixels.data()), nullptr, nullptr, nullptr};
    int lines[] = {4 * pitch, 0, 0, 0};
    if (sws_scale(scaler, f->data, f->linesize, 0, f->height, dest, lines) != h)
        return false;
    ui::videoFrame(pixels.data(), w, h, pitch);
    first = false;
    needFrame = false;
    return true;
}
bool sound(AVFrame* f, double clock) {
    if (f->sample_rate < 8000 || f->sample_rate > 192000 || !f->ch_layout.nb_channels ||
        f->ch_layout.nb_channels > 8)
        return false;
    if (!resampler) {
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        if (swr_alloc_set_opts2(&resampler, &stereo, AV_SAMPLE_FMT_S16, 48000, &f->ch_layout,
                                AVSampleFormat(f->format), f->sample_rate, 0, nullptr) < 0 ||
            swr_init(resampler) < 0)
            return false;
    }
    static int16_t samples[2 * 32768];
    uint8_t* out = reinterpret_cast<uint8_t*>(samples);
    int n = swr_convert(resampler, &out, 32768, const_cast<const uint8_t**>(f->extended_data), f->nb_samples);
    if (n < 0)
        return false;
    double late = clock - stamp(f, ai, clock);
    int skip = int(clamp(late * 48000., 0., double(n)));
    if (n > skip)
        music::enqueue(samples + skip * 2, n - skip, 48000);
    return true;
}
bool submit(AVCodecContext* c, AVPacket* p, double clock) {
    if (avcodec_send_packet(c, p) < 0)
        return false;
    while (true) {
        int ret = avcodec_receive_frame(c, decoded);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
            return true;
        if (ret < 0)
            return false;
        if (c == picture) {
            double pts = stamp(decoded, vi, lastTime + interval);
            // A live transport may reset timestamps at a programme boundary.
            if (segmented() && std::abs(pts - lastTime) > 3) {
                start += pts - (lastTime + interval);
                pts = lastTime + interval;
            }
            lastTime = pts;
            if (lastTime >= clock - .10) {
                AVFrame* copy = av_frame_clone(decoded);
                if (!copy)
                    return false;
                pending.push_back({copy, lastTime});
            }
        } else if (!sound(decoded, clock))
            return false;
        av_frame_unref(decoded);
    }
}
} // namespace
void close() {
    if (!pixels.empty())
        ui::videoFrame(nullptr, 0, 0, 0);
    mutedNotice = false;
    discard();
    vector<uint32_t>().swap(pixels);
    av_frame_free(&decoded);
    av_packet_free(&pkt);
    sws_freeContext(scaler);
    scaler = nullptr;
    swr_free(&resampler);
    avcodec_free_context(&audio);
    avcodec_free_context(&picture);
    avformat_close_input(&format);
    if (io) {
        av_freep(&io->buffer);
        avio_context_free(&io);
    }
    if (file)
        fclose(file);
    if (source == Source::Hls)
        hls::close();
    if (source == Source::Https)
        remote::close();
    if (source == Source::Lan)
        stream::close();
    source = Source::File;
    cursor = length = 0;
    probing = stalled = false;
    file = nullptr;
    vi = ai = -1;
    eof = false;
    first = true;
    needFrame = false;
    start = seconds = lastTime = 0;
}
bool open(const string& path, string& error, const string& referer) {
    close();
    auto fail = [&](const char* s) {
        error = s;
        close();
        return false;
    };
    av_log_set_level(AV_LOG_QUIET);
    struct stat st{};
    if (!ui::appMode())
        return fail("视频解码需要完整应用模式。请按住 R 打开游戏进入自制菜单。");
    if (path.rfind("https://", 0) == 0) {
        string uri = path.substr(0, path.find_first_of("?#"));
        for (auto& c : uri)
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        if (uri.size() >= 5 && uri.compare(uri.size() - 5, 5, ".m3u8") == 0) {
            source = Source::Hls;
            if (!hls::open(path, referer, error)) {
                close();
                return false;
            }
            probing = true;
            probeEnd = armGetSystemTick() + armNsToTicks(8000000000ULL);
        } else {
            source = Source::Https;
            if (!remote::open(path, referer, error)) {
                close();
                return false;
            }
            length = remote::size();
        }
    } else if (stream::valid(path)) {
        source = Source::Lan;
        if (!stream::open(path, error)) {
            close();
            return false;
        }
        length = stream::size();
    } else {
        if (path.rfind("sdmc:/", 0) != 0 || stat(path.c_str(), &st) || st.st_size <= 0 ||
            !(file = fopen(path.c_str(), "rb")))
            return fail("无法读取视频。");
        length = st.st_size;
    }
    auto buf = static_cast<uint8_t*>(av_malloc(65536));
    if (!buf)
        return fail("读取缓冲不足。");
    io = avio_alloc_context(buf, 65536, 0, nullptr, readBytes, nullptr, segmented() ? nullptr : seekBytes);
    if (!io) {
        av_free(buf);
        return fail("无法准备视频读取。");
    }
    format = avformat_alloc_context();
    if (!format)
        return fail("可用内存不足。");
    format->pb = io;
    format->flags |= AVFMT_FLAG_CUSTOM_IO;
    format->max_streams = 32;
    format->probesize = 4 * 1024 * 1024;
    format->max_analyze_duration = 3 * AV_TIME_BASE;
    if (segmented()) {
        format->probesize = 512 * 1024;
        format->max_analyze_duration = AV_TIME_BASE;
        format->flags |= AVFMT_FLAG_NONBLOCK;
    }
    auto input = segmented() ? av_find_input_format("mpegts") : nullptr;
    if (avformat_open_input(&format, nullptr, input, nullptr) < 0 ||
        avformat_find_stream_info(format, nullptr) < 0) {
        auto cause = problem();
        return fail(cause.empty() ? "无法识别视频，请检查格式或更换片源。" : cause.c_str());
    }
    probing = false;
    vi = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (vi < 0 || !(picture = decoder(vi)))
        return fail("不支持此视频编码或画面尺寸。");
    ai = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, vi, nullptr, 0);
    if (ai >= 0 && !(audio = decoder(ai))) {
        ai = -1;
        mutedNotice = true;
    }
    auto* stream = format->streams[vi];
    auto rate = av_guess_frame_rate(format, stream, nullptr);
    interval = rate.num > 0 && rate.den > 0 ? av_q2d(av_inv_q(rate)) : 1. / 30;
    if (format->start_time != AV_NOPTS_VALUE)
        start = double(format->start_time) / AV_TIME_BASE;
    if (format->duration > 0)
        seconds = double(format->duration) / AV_TIME_BASE;
    else if (stream->duration > 0)
        seconds = stream->duration * av_q2d(stream->time_base);
    if (segmented())
        seconds = 0;
    decoded = av_frame_alloc();
    pkt = av_packet_alloc();
    if (!decoded || !pkt)
        return fail("解码缓冲不足。");
    return true;
}
bool segmented() {
    return source == Source::Hls;
}
bool live() {
    return segmented() && hls::live();
}
bool buffering() {
    return stalled;
}
string problem() {
    return segmented() ? hls::problem() : source == Source::Https ? remote::problem() : string{};
}
double duration() {
    return seconds;
}
bool seek(double t) {
    if (!format || segmented() || !std::isfinite(t) || t < 0 || t > seconds)
        return false;
    if (av_seek_frame(format, -1, int64_t((start + t) * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD) < 0)
        return false;
    avcodec_flush_buffers(picture);
    if (audio)
        avcodec_flush_buffers(audio);
    av_packet_unref(pkt);
    av_frame_unref(decoded);
    swr_free(&resampler);
    discard();
    eof = false;
    lastTime = t - interval;
    first = true;
    needFrame = true;
    return true;
}
bool seeking() {
    return needFrame;
}
bool tick(double t) {
    if (!format)
        return false;
    if (mutedNotice) {
        ui::toast("不支持此音轨，将静音播放");
        mutedNotice = false;
    }
    if (stalled) {
        if (hls::waiting())
            return true;
        io->error = 0;
        io->eof_reached = 0;
        stalled = false;
    }
    // Keep input bounded per UI frame, even on a long seek or badly interleaved file.
    for (int n = 0, images = 0; !eof && n < 24 && images < 4 && pending.size() < 6; ++n) {
        if (!pending.empty() && pending.back().time > t + .16)
            break;
        int ret = av_read_frame(format, pkt);
        if (stalled && ret < 0)
            break;
        if (ret == AVERROR_EOF) {
            eof = true;
            if (!submit(picture, nullptr, t) || (audio && !submit(audio, nullptr, t)))
                return false;
            break;
        }
        if (ret < 0)
            return false;
        bool ok = true;
        if (pkt->stream_index == vi) {
            ++images;
            ok = submit(picture, pkt, t);
        } else if (pkt->stream_index == ai && audio)
            ok = submit(audio, pkt, t);
        av_packet_unref(pkt);
        if (!ok)
            return false;
    }
    while (pending.size() > 1 && pending[1].time <= t + .005) {
        av_frame_free(&pending.front().frame);
        pending.pop_front();
    }
    if (!pending.empty() && (first || pending.front().time <= t + .005)) {
        bool ok = display(pending.front().frame);
        av_frame_free(&pending.front().frame);
        pending.pop_front();
        return ok;
    }
    return !eof || !pending.empty() || (!first && t <= lastTime + max(.5, interval));
}
} // namespace video
