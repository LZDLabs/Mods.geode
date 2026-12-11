#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace sc {
    struct EncoderConfig {
        int width = 1920;
        int height = 1080;
        int fps = 60;
        int bitrate = 20'000'000;
        // interleaved stereo 16-bit PCM at 44100 Hz, starting at video time 0 (may be empty)
        std::vector<int16_t> pcm;
    };

    class VideoEncoder {
    public:
        virtual ~VideoEncoder() = default;
        virtual bool open(std::filesystem::path const& path, EncoderConfig cfg, std::string& err) = 0;
        // rgba: bottom-up RGBA rows as returned by glReadPixels
        virtual bool addFrame(uint8_t const* rgba, int srcW, int srcH, std::string& err) = 0;
        virtual bool finish(std::string& err) = 0;
        virtual int width() const = 0;
        virtual int height() const = 0;
        static std::unique_ptr<VideoEncoder> create();
    };

    constexpr int AUDIO_RATE = 44100;

    // Scales a bottom-up RGBA image into a top-down RGBA image of dw x dh.
    void scaleFlip(uint8_t const* src, int sw, int sh, uint8_t* dst, int dw, int dh);
}
