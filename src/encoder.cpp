#include <Geode/Geode.hpp>
#include "encoder.hpp"
#include <algorithm>
#include <cstring>

using namespace geode::prelude;

namespace sc {
    void scaleFlip(uint8_t const* src, int sw, int sh, uint8_t* dst, int dw, int dh) {
        if (sw == dw && sh == dh) {
            for (int y = 0; y < dh; y++)
                std::memcpy(dst + size_t(y) * dw * 4, src + size_t(sh - 1 - y) * sw * 4, size_t(dw) * 4);
            return;
        }
        // bilinear, 16.16 fixed point
        int64_t xr = (int64_t(sw) << 16) / dw, yr = (int64_t(sh) << 16) / dh;
        for (int y = 0; y < dh; y++) {
            int64_t fy = y * yr + (yr >> 1) - 32768;
            if (fy < 0) fy = 0;
            int y0 = int(fy >> 16), y1 = std::min(y0 + 1, sh - 1);
            uint32_t wy = uint32_t(fy & 0xFFFF) >> 8;
            uint8_t const* r0 = src + size_t(sh - 1 - y0) * sw * 4;
            uint8_t const* r1 = src + size_t(sh - 1 - y1) * sw * 4;
            uint8_t* out = dst + size_t(y) * dw * 4;
            for (int x = 0; x < dw; x++) {
                int64_t fx = x * xr + (xr >> 1) - 32768;
                if (fx < 0) fx = 0;
                int x0 = int(fx >> 16), x1 = std::min(x0 + 1, sw - 1);
                uint32_t wx = uint32_t(fx & 0xFFFF) >> 8;
                for (int c = 0; c < 4; c++) {
                    uint32_t a = r0[x0 * 4 + c], b = r0[x1 * 4 + c], cc = r1[x0 * 4 + c], d = r1[x1 * 4 + c];
                    uint32_t top = a * (256 - wx) + b * wx, bot = cc * (256 - wx) + d * wx;
                    out[x * 4 + c] = uint8_t((top * (256 - wy) + bot * wy) >> 16);
                }
            }
        }
    }
}

// ============================================================================
#if defined(GEODE_IS_WINDOWS)
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <codecapi.h>

namespace sc {
    template <class T> static void safeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

    class MFEncoder final : public VideoEncoder {
        IMFSinkWriter* m_w = nullptr;
        DWORD m_vs = 0, m_as = 0;
        bool m_audio = false, m_com = false, m_mf = false;
        EncoderConfig m_c;
        size_t m_pcmPos = 0; // in stereo frames
        int64_t m_frame = 0;
        std::vector<uint8_t> m_tmp;
        std::filesystem::path m_path;

        static std::string hr(char const* what, HRESULT h) { return fmt::format("{} failed (0x{:08X})", what, uint32_t(h)); }

        bool writeAudioUntil(size_t target, std::string& err) {
            size_t total = m_c.pcm.size() / 2;
            target = std::min(target, total);
            while (m_pcmPos < target) {
                size_t n = std::min<size_t>(target - m_pcmPos, 4096);
                IMFMediaBuffer* buf = nullptr; IMFSample* s = nullptr;
                HRESULT h = MFCreateMemoryBuffer(DWORD(n * 4), &buf);
                if (FAILED(h)) { err = hr("MFCreateMemoryBuffer", h); return false; }
                BYTE* p = nullptr;
                buf->Lock(&p, nullptr, nullptr);
                std::memcpy(p, m_c.pcm.data() + m_pcmPos * 2, n * 4);
                buf->Unlock();
                buf->SetCurrentLength(DWORD(n * 4));
                MFCreateSample(&s);
                s->AddBuffer(buf);
                s->SetSampleTime(LONGLONG(m_pcmPos) * 10'000'000LL / AUDIO_RATE);
                s->SetSampleDuration(LONGLONG(n) * 10'000'000LL / AUDIO_RATE);
                h = m_w->WriteSample(m_as, s);
                safeRelease(s); safeRelease(buf);
                if (FAILED(h)) { err = hr("WriteSample(audio)", h); return false; }
                m_pcmPos += n;
            }
            return true;
        }

    public:
        ~MFEncoder() override {
            safeRelease(m_w);
            if (m_mf) MFShutdown();
            if (m_com) CoUninitialize();
        }
        int width() const override { return m_c.width; }
        int height() const override { return m_c.height; }

        bool open(std::filesystem::path const& path, EncoderConfig cfg, std::string& err) override {
            m_c = std::move(cfg);
            m_c.width &= ~1; m_c.height &= ~1;
            m_path = path;
            m_audio = !m_c.pcm.empty();
            HRESULT h = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            m_com = SUCCEEDED(h);
            h = MFStartup(MF_VERSION, MFSTARTUP_LITE);
            if (FAILED(h)) { err = hr("MFStartup", h); return false; }
            m_mf = true;

            IMFAttributes* attr = nullptr;
            MFCreateAttributes(&attr, 2);
            attr->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
            attr->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
            h = MFCreateSinkWriterFromURL(path.wstring().c_str(), nullptr, attr, &m_w);
            safeRelease(attr);
            if (FAILED(h)) { err = hr("Creating the video file", h); return false; }

            IMFMediaType* t = nullptr;
            MFCreateMediaType(&t);
            t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
            t->SetUINT32(MF_MT_AVG_BITRATE, UINT32(m_c.bitrate));
            t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            t->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
            MFSetAttributeSize(t, MF_MT_FRAME_SIZE, m_c.width, m_c.height);
            MFSetAttributeRatio(t, MF_MT_FRAME_RATE, m_c.fps, 1);
            MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            h = m_w->AddStream(t, &m_vs);
            safeRelease(t);
            if (FAILED(h)) { err = hr("AddStream(video)", h); return false; }

            MFCreateMediaType(&t);
            t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            t->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(m_c.width * 4));
            MFSetAttributeSize(t, MF_MT_FRAME_SIZE, m_c.width, m_c.height);
            MFSetAttributeRatio(t, MF_MT_FRAME_RATE, m_c.fps, 1);
            MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            h = m_w->SetInputMediaType(m_vs, t, nullptr);
            safeRelease(t);
            if (FAILED(h)) { err = hr("SetInputMediaType(video)", h); return false; }

            if (m_audio) {
                MFCreateMediaType(&t);
                t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
                t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, AUDIO_RATE);
                t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
                t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
                h = m_w->AddStream(t, &m_as);
                safeRelease(t);
                if (SUCCEEDED(h)) {
                    MFCreateMediaType(&t);
                    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                    t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
                    t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                    t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, AUDIO_RATE);
                    t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
                    t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
                    t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, AUDIO_RATE * 4);
                    h = m_w->SetInputMediaType(m_as, t, nullptr);
                    safeRelease(t);
                }
                if (FAILED(h)) { err = hr("Setting up the audio", h); return false; }
            }
            h = m_w->BeginWriting();
            if (FAILED(h)) { err = hr("BeginWriting", h); return false; }
            m_tmp.resize(size_t(m_c.width) * m_c.height * 4);
            return true;
        }

        bool addFrame(uint8_t const* rgba, int srcW, int srcH, std::string& err) override {
            scaleFlip(rgba, srcW, srcH, m_tmp.data(), m_c.width, m_c.height);
            DWORD size = DWORD(m_tmp.size());
            IMFMediaBuffer* buf = nullptr; IMFSample* s = nullptr;
            HRESULT h = MFCreateMemoryBuffer(size, &buf);
            if (FAILED(h)) { err = hr("MFCreateMemoryBuffer", h); return false; }
            BYTE* p = nullptr;
            buf->Lock(&p, nullptr, nullptr);
            // RGBA -> BGRA
            uint8_t const* in = m_tmp.data();
            for (DWORD i = 0; i < size; i += 4) {
                p[i] = in[i + 2]; p[i + 1] = in[i + 1]; p[i + 2] = in[i]; p[i + 3] = 255;
            }
            buf->Unlock();
            buf->SetCurrentLength(size);
            MFCreateSample(&s);
            s->AddBuffer(buf);
            s->SetSampleTime(m_frame * 10'000'000LL / m_c.fps);
            s->SetSampleDuration(10'000'000LL / m_c.fps);
            h = m_w->WriteSample(m_vs, s);
            safeRelease(s); safeRelease(buf);
            if (FAILED(h)) { err = hr("WriteSample(video)", h); return false; }
            m_frame++;
            if (m_audio && !writeAudioUntil(size_t(m_frame) * AUDIO_RATE / m_c.fps, err)) return false;
            return true;
        }

        bool finish(std::string& err) override {
            if (!m_w) return false;
            HRESULT h = m_w->Finalize();
            safeRelease(m_w);
            if (FAILED(h)) { err = hr("Finalize", h); return false; }
            return true;
        }
    };

    std::unique_ptr<VideoEncoder> VideoEncoder::create() { return std::make_unique<MFEncoder>(); }
}

// ============================================================================
#elif defined(GEODE_IS_ANDROID)
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <media/NdkMediaMuxer.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>

namespace sc {
    constexpr uint32_t FLAG_CODEC_CONFIG = 2;
    constexpr uint32_t FLAG_EOS = 4;

    class NdkEncoder final : public VideoEncoder {
        struct Pkt { std::vector<uint8_t> data; int64_t pts; uint32_t flags; };
        AMediaCodec* m_v = nullptr;
        AMediaMuxer* m_mux = nullptr;
        AMediaFormat* m_audioFmt = nullptr;
        int m_fd = -1;
        ssize_t m_vt = -1, m_at = -1;
        bool m_started = false;
        int m_colorFmt = 21, m_stride = 0, m_slice = 0;
        int64_t m_frame = 0;
        EncoderConfig m_c;
        std::vector<Pkt> m_audioPkts, m_pending;
        std::vector<uint8_t> m_tmp;

        static void setInt(AMediaFormat* f, char const* k, int v) { AMediaFormat_setInt32(f, k, v); }

        bool encodeAudio(std::string& err) {
            AMediaCodec* a = AMediaCodec_createEncoderByType("audio/mp4a-latm");
            if (!a) { err = "no AAC encoder"; return false; }
            AMediaFormat* f = AMediaFormat_new();
            AMediaFormat_setString(f, "mime", "audio/mp4a-latm");
            setInt(f, "sample-rate", AUDIO_RATE);
            setInt(f, "channel-count", 2);
            setInt(f, "bitrate", 192000);
            setInt(f, "aac-profile", 2);
            setInt(f, "max-input-size", 16384);
            bool ok = AMediaCodec_configure(a, f, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE) == AMEDIA_OK
                && AMediaCodec_start(a) == AMEDIA_OK;
            AMediaFormat_delete(f);
            if (!ok) { AMediaCodec_delete(a); err = "couldn't start the AAC encoder"; return false; }

            auto const* pcm = reinterpret_cast<uint8_t const*>(m_c.pcm.data());
            size_t total = m_c.pcm.size() * 2, pos = 0;
            bool inEOS = false, outEOS = false;
            int idle = 0;
            while (!outEOS && idle < 2000) {
                if (!inEOS) {
                    ssize_t idx = AMediaCodec_dequeueInputBuffer(a, 5000);
                    if (idx >= 0) {
                        size_t cap = 0;
                        uint8_t* buf = AMediaCodec_getInputBuffer(a, size_t(idx), &cap);
                        size_t n = std::min(cap, total - pos);
                        n -= n % 4;
                        int64_t pts = int64_t(pos / 4) * 1'000'000LL / AUDIO_RATE;
                        if (n == 0 || !buf) {
                            AMediaCodec_queueInputBuffer(a, size_t(idx), 0, 0, pts, FLAG_EOS);
                            inEOS = true;
                        } else {
                            std::memcpy(buf, pcm + pos, n);
                            AMediaCodec_queueInputBuffer(a, size_t(idx), 0, n, pts, 0);
                            pos += n;
                        }
                    }
                }
                AMediaCodecBufferInfo info{};
                ssize_t o = AMediaCodec_dequeueOutputBuffer(a, &info, 5000);
                if (o >= 0) {
                    idle = 0;
                    if (info.size > 0 && !(info.flags & FLAG_CODEC_CONFIG)) {
                        size_t sz = 0;
                        uint8_t* buf = AMediaCodec_getOutputBuffer(a, size_t(o), &sz);
                        if (buf) m_audioPkts.push_back({ std::vector<uint8_t>(buf + info.offset, buf + info.offset + info.size),
                            info.presentationTimeUs, info.flags & ~FLAG_EOS });
                    }
                    if (info.flags & FLAG_EOS) outEOS = true;
                    AMediaCodec_releaseOutputBuffer(a, size_t(o), false);
                } else if (o == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                    if (m_audioFmt) AMediaFormat_delete(m_audioFmt);
                    m_audioFmt = AMediaCodec_getOutputFormat(a);
                } else idle++;
            }
            AMediaCodec_stop(a);
            AMediaCodec_delete(a);
            if (!m_audioFmt || m_audioPkts.empty()) { err = "AAC encoding produced no data"; return false; }
            return true;
        }

        bool tryVideo(int w, int h, int colorFmt) {
            AMediaCodec* c = AMediaCodec_createEncoderByType("video/avc");
            if (!c) return false;
            AMediaFormat* f = AMediaFormat_new();
            AMediaFormat_setString(f, "mime", "video/avc");
            setInt(f, "width", w);
            setInt(f, "height", h);
            setInt(f, "bitrate", m_c.bitrate);
            setInt(f, "frame-rate", m_c.fps);
            setInt(f, "i-frame-interval", 1);
            setInt(f, "color-format", colorFmt);
            setInt(f, "color-standard", 1);  // BT.709
            setInt(f, "color-range", 2);     // limited
            setInt(f, "color-transfer", 3);  // SDR
            bool ok = AMediaCodec_configure(c, f, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE) == AMEDIA_OK
                && AMediaCodec_start(c) == AMEDIA_OK;
            AMediaFormat_delete(f);
            if (!ok) { AMediaCodec_delete(c); return false; }
            m_v = c;
            m_colorFmt = colorFmt;
            m_c.width = w; m_c.height = h;
            m_stride = w; m_slice = h;
            // stride / slice-height of the input buffers (API 28+)
            using GetFmt = AMediaFormat* (*)(AMediaCodec*);
            if (auto fn = reinterpret_cast<GetFmt>(dlsym(RTLD_DEFAULT, "AMediaCodec_getInputFormat"))) {
                if (AMediaFormat* in = fn(c)) {
                    int32_t v = 0;
                    if (AMediaFormat_getInt32(in, "stride", &v) && v >= w) m_stride = v;
                    if (AMediaFormat_getInt32(in, "slice-height", &v) && v >= h) m_slice = v;
                    AMediaFormat_delete(in);
                }
            }
            return true;
        }

        void startMuxer(AMediaFormat* vfmt) {
            m_vt = AMediaMuxer_addTrack(m_mux, vfmt);
            if (m_audioFmt) m_at = AMediaMuxer_addTrack(m_mux, m_audioFmt);
            if (AMediaMuxer_start(m_mux) != AMEDIA_OK) return;
            m_started = true;
            if (m_at >= 0) {
                for (auto& p : m_audioPkts) {
                    AMediaCodecBufferInfo info{ 0, int32_t(p.data.size()), p.pts, p.flags };
                    AMediaMuxer_writeSampleData(m_mux, size_t(m_at), p.data.data(), &info);
                }
            }
            m_audioPkts.clear();
            for (auto& p : m_pending) {
                AMediaCodecBufferInfo info{ 0, int32_t(p.data.size()), p.pts, p.flags };
                AMediaMuxer_writeSampleData(m_mux, size_t(m_vt), p.data.data(), &info);
            }
            m_pending.clear();
        }

        // returns true when EOS was seen
        bool drain(bool eos) {
            int idle = 0;
            while (true) {
                AMediaCodecBufferInfo info{};
                ssize_t o = AMediaCodec_dequeueOutputBuffer(m_v, &info, eos ? 10000 : 0);
                if (o >= 0) {
                    idle = 0;
                    if (info.size > 0 && !(info.flags & FLAG_CODEC_CONFIG)) {
                        size_t sz = 0;
                        uint8_t* buf = AMediaCodec_getOutputBuffer(m_v, size_t(o), &sz);
                        if (buf) {
                            if (m_started) {
                                AMediaCodecBufferInfo wi = info;
                                wi.flags &= ~FLAG_EOS;
                                AMediaMuxer_writeSampleData(m_mux, size_t(m_vt), buf, &wi);
                            } else {
                                m_pending.push_back({ std::vector<uint8_t>(buf + info.offset, buf + info.offset + info.size),
                                    info.presentationTimeUs, info.flags & ~FLAG_EOS });
                            }
                        }
                    }
                    AMediaCodec_releaseOutputBuffer(m_v, size_t(o), false);
                    if (info.flags & FLAG_EOS) return true;
                } else if (o == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                    AMediaFormat* f = AMediaCodec_getOutputFormat(m_v);
                    if (!m_started && f) startMuxer(f);
                    if (f) AMediaFormat_delete(f);
                } else if (o == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
                    continue;
                } else {
                    if (!eos) return false;
                    if (++idle > 300) return false;
                }
            }
        }

        void fillYUV(uint8_t* dst) {
            int w = m_c.width, h = m_c.height;
            uint8_t const* src = m_tmp.data();
            uint8_t* yp = dst;
            for (int y = 0; y < h; y++) {
                uint8_t const* s = src + size_t(y) * w * 4;
                uint8_t* d = yp + size_t(y) * m_stride;
                for (int x = 0; x < w; x++) {
                    int r = s[x * 4], g = s[x * 4 + 1], b = s[x * 4 + 2];
                    d[x] = uint8_t(((47 * r + 157 * g + 16 * b + 128) >> 8) + 16);
                }
            }
            uint8_t* uvBase = dst + size_t(m_stride) * m_slice;
            int cw = w / 2, ch = h / 2;
            for (int y = 0; y < ch; y++) {
                uint8_t const* s0 = src + size_t(y * 2) * w * 4;
                uint8_t const* s1 = s0 + size_t(w) * 4;
                for (int x = 0; x < cw; x++) {
                    int i = x * 8;
                    int r = (s0[i] + s0[i + 4] + s1[i] + s1[i + 4]) >> 2;
                    int g = (s0[i + 1] + s0[i + 5] + s1[i + 1] + s1[i + 5]) >> 2;
                    int b = (s0[i + 2] + s0[i + 6] + s1[i + 2] + s1[i + 6]) >> 2;
                    uint8_t u = uint8_t(((-26 * r - 87 * g + 112 * b + 128) >> 8) + 128);
                    uint8_t v = uint8_t(((112 * r - 102 * g - 10 * b + 128) >> 8) + 128);
                    if (m_colorFmt == 21) {
                        uint8_t* d = uvBase + size_t(y) * m_stride + x * 2;
                        d[0] = u; d[1] = v;
                    } else {
                        uint8_t* up = uvBase + size_t(y) * (m_stride / 2);
                        uint8_t* vp = uvBase + size_t(m_stride / 2) * (m_slice / 2) + size_t(y) * (m_stride / 2);
                        up[x] = u; vp[x] = v;
                    }
                }
            }
        }

    public:
        ~NdkEncoder() override {
            if (m_v) { AMediaCodec_stop(m_v); AMediaCodec_delete(m_v); }
            if (m_mux) AMediaMuxer_delete(m_mux);
            if (m_audioFmt) AMediaFormat_delete(m_audioFmt);
            if (m_fd >= 0) close(m_fd);
        }
        int width() const override { return m_c.width; }
        int height() const override { return m_c.height; }

        bool open(std::filesystem::path const& path, EncoderConfig cfg, std::string& err) override {
            m_c = std::move(cfg);
            int w = m_c.width & ~15, h = m_c.height & ~15;
            // try the requested size, then smaller boxes if the phone's encoder can't do it
            struct Box { int w, h; };
            std::vector<Box> sizes = { { w, h } };
            for (auto box : { Box{ 1920, 1080 }, Box{ 1280, 720 } }) {
                float s = std::min(float(box.w) / std::max(w, h), float(box.h) / std::min(w, h));
                if (s < 1.f) sizes.push_back({ int(w * s) & ~15, int(h * s) & ~15 });
            }
            bool ok = false;
            for (auto sz : sizes) {
                if (tryVideo(sz.w, sz.h, 21) || tryVideo(sz.w, sz.h, 19)) { ok = true; break; }
            }
            if (!ok) { err = "this phone's video encoder couldn't be started"; return false; }

            m_fd = ::open(path.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0644);
            if (m_fd < 0) { err = fmt::format("couldn't create the file ({})", std::strerror(errno)); return false; }
            m_mux = AMediaMuxer_new(m_fd, AMEDIAMUXER_OUTPUT_FORMAT_MPEG_4);
            if (!m_mux) { err = "couldn't create the MP4 muxer"; return false; }

            if (!m_c.pcm.empty()) {
                std::string aerr;
                if (!encodeAudio(aerr)) log::warn("LZ Showcase: audio disabled: {}", aerr);
            }
            m_tmp.resize(size_t(m_c.width) * m_c.height * 4);
            return true;
        }

        bool addFrame(uint8_t const* rgba, int srcW, int srcH, std::string& err) override {
            scaleFlip(rgba, srcW, srcH, m_tmp.data(), m_c.width, m_c.height);
            ssize_t idx = -1;
            for (int tries = 0; tries < 400 && idx < 0; tries++) {
                idx = AMediaCodec_dequeueInputBuffer(m_v, 5000);
                if (idx < 0) drain(false);
            }
            if (idx < 0) { err = "the video encoder stopped responding"; return false; }
            size_t cap = 0;
            uint8_t* buf = AMediaCodec_getInputBuffer(m_v, size_t(idx), &cap);
            size_t need = size_t(m_stride) * m_slice * 3 / 2;
            if (!buf || cap < need) {
                // fall back to a tightly packed layout if the reported stride doesn't fit
                m_stride = m_c.width; m_slice = m_c.height;
                need = size_t(m_stride) * m_slice * 3 / 2;
                if (!buf || cap < need) { err = "video encoder buffer too small"; return false; }
            }
            fillYUV(buf);
            AMediaCodec_queueInputBuffer(m_v, size_t(idx), 0, need, m_frame * 1'000'000LL / m_c.fps, 0);
            m_frame++;
            drain(false);
            return true;
        }

        bool finish(std::string& err) override {
            if (!m_v) return false;
            for (int tries = 0; tries < 400; tries++) {
                ssize_t idx = AMediaCodec_dequeueInputBuffer(m_v, 5000);
                if (idx >= 0) {
                    AMediaCodec_queueInputBuffer(m_v, size_t(idx), 0, 0, m_frame * 1'000'000LL / m_c.fps, FLAG_EOS);
                    break;
                }
                drain(false);
            }
            drain(true);
            bool ok = m_started;
            if (m_started) AMediaMuxer_stop(m_mux);
            AMediaMuxer_delete(m_mux); m_mux = nullptr;
            AMediaCodec_stop(m_v); AMediaCodec_delete(m_v); m_v = nullptr;
            if (m_fd >= 0) { close(m_fd); m_fd = -1; }
            if (!ok) err = "the video encoder produced no output";
            return ok;
        }
    };

    std::unique_ptr<VideoEncoder> VideoEncoder::create() { return std::make_unique<NdkEncoder>(); }
}

#else
namespace sc {
    std::unique_ptr<VideoEncoder> VideoEncoder::create() { return nullptr; }
}
#endif
