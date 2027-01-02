/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// Included inside WebCore after Summit's platform-independent sample queue.
// Keep compressed sample ownership, seeks, buffered ranges and back-pressure
// in that queue. The UI can read the presented frame under
// the frame lock, including a reference to a D3D11 decoder surface.

static AVCodecID summitCodec(const SummitMP4::TrackInfo& info)
{
    auto& name = info.codec;
    if (isH264(name)) return AV_CODEC_ID_H264;
    if (name == "hvc1" || name == "hev1") return AV_CODEC_ID_HEVC;
    if (name == "vp08") return AV_CODEC_ID_VP8;
    if (name == "vp09") return AV_CODEC_ID_VP9;
    if (name == "av01") return AV_CODEC_ID_AV1;
    if (isAAC(info)) return AV_CODEC_ID_AAC;
    if (name == "Opus") return AV_CODEC_ID_OPUS;
    if (name == "vorb") return AV_CODEC_ID_VORBIS;
    if (name == "mp1") return AV_CODEC_ID_MP1;
    if (name == "mp2") return AV_CODEC_ID_MP2;
    if (name == "mp3") return AV_CODEC_ID_MP3;
    if (name == "ac-3") return AV_CODEC_ID_AC3;
    if (name == "ec-3") return AV_CODEC_ID_EAC3;
    if (name == "flac" || name == "fLaC") return AV_CODEC_ID_FLAC;
    if (name == "alac") return AV_CODEC_ID_ALAC;
    if (name == "s16l") return AV_CODEC_ID_PCM_S16LE;
    if (name == "s24l") return AV_CODEC_ID_PCM_S24LE;
    if (name == "s32l") return AV_CODEC_ID_PCM_S32LE;
    if (name == "u8") return AV_CODEC_ID_PCM_U8;
    if (name == "f32l") return AV_CODEC_ID_PCM_F32LE;
    if (name == "f64l") return AV_CODEC_ID_PCM_F64LE;
    return AV_CODEC_ID_NONE;
}

class SummitTrack {
    WTF_MAKE_NONCOPYABLE(SummitTrack);
public:
    SummitTrack(MediaPlayerPrivateHaikuMSE& player, const HaikuMSEClock& clock, size_t capacity)
        : m_weakPlayer(player)
        , m_clock(clock)
        , m_queue(capacity, player)
    {
    }

    void enqueue(Ref<MediaSampleHaiku>&& sample) { m_queue.enqueue(WTF::move(sample)); }
    bool isReadyForMore(bool notifyDash = false) { return m_queue.isReadyForMore(notifyDash); }
    void requestReadyNotification(ThreadSafeWeakPtr<SourceBufferPrivateHaiku>&& buffer, TrackID id)
    {
        m_queue.requestReadyNotification(WTF::move(buffer), id);
    }
    void flush() { m_queue.flush(); m_timer.wake(); }
    void setEndOfStream() { m_queue.setEndOfStream(); }
#if ENABLE(ENCRYPTED_MEDIA)
    bool waitingForKey() const { return m_queue.waitingForKey(); }
    bool decryptionFailed() const { return m_queue.decryptionFailed(); }
#endif

protected:
    bool current(unsigned generation) const
    {
        return !m_queue.aborted() && generation == m_queue.generation();
    }

    void stop()
    {
        m_queue.abort();
        m_timer.wake();
        if (m_thread)
            m_thread->waitForCompletion();
    }

    void wake()
    {
        m_timer.wake();
        m_queue.wake();
    }

    void waitForPresentation(double delay, unsigned generation)
    {
        double interval = std::min(delay, 500000.0);
        if (current(generation) && m_timer.wait(interval) == SummitMedia::PlaybackTimer::Result::Unavailable)
            m_queue.waitFor(Seconds::fromMicroseconds(interval), generation);
    }

    template<class Output> void decode(Output& output)
    {
        unsigned generation = 0;
        SummitMedia::VideoDevice device;
        while (RefPtr config = m_queue.waitForSample(generation, device)) {
            bool ok = decodeTrack(output, *config, generation, device);
            if constexpr (requires { output.releasePixels(); })
                output.releasePixels();
            if (!ok && current(generation)) {
                callOnMainThread([weak = m_weakPlayer] {
                    if (RefPtr player = weak.get())
                        player->decodingFailed();
                });
                return;
            }
        }
    }

    WeakPtr<MediaPlayerPrivateHaikuMSE> m_weakPlayer;
    const HaikuMSEClock& m_clock;
    HaikuMSESampleQueue m_queue;
    RefPtr<Thread> m_thread;

private:
    SummitMedia::PlaybackTimer m_timer;

    template<class Output> bool decodeTrack(Output& output, const HaikuTrackConfiguration& config, unsigned generation, SummitMedia::VideoDevice& device)
    {
        auto start = MonotonicTime::now();
        const auto& info = config.info;
        bool video = info.kind == SummitMP4::TrackInfo::Kind::Video;
        auto freeParams = [](AVCodecParameters* p) { avcodec_parameters_free(&p); };
        std::unique_ptr<AVCodecParameters, decltype(freeParams)> params(avcodec_parameters_alloc(), freeParams);
        if (!params || info.channels > 32 || info.sampleRate > 768000 || info.codecConfig.size() > 16 * 1024 * 1024)
            return false;
        params->codec_id = summitCodec(info);
        params->codec_type = video ? AVMEDIA_TYPE_VIDEO : AVMEDIA_TYPE_AUDIO;
        if (video) {
            params->width = info.width;
            params->height = info.height;
        } else {
            params->sample_rate = info.sampleRate;
            av_channel_layout_default(&params->ch_layout, info.channels);
        }
        if (!info.codecConfig.empty()) {
            params->extradata = static_cast<uint8_t*>(av_mallocz(info.codecConfig.size() + AV_INPUT_BUFFER_PADDING_SIZE));
            if (!params->extradata)
                return false;
            params->extradata_size = static_cast<int>(info.codecConfig.size());
            std::memcpy(params->extradata, info.codecConfig.data(), info.codecConfig.size());
            // The shared parser already assigned pre-skip to the first sample.
            if (params->codec_id == AV_CODEC_ID_OPUS && params->extradata_size >= 19)
                params->extradata[10] = params->extradata[11] = 0;
        }
        auto decoder = std::make_unique<SummitMedia::Decoder>();
        // A first hardware device can take seconds to create (#600): up to
        // 1080p, start in software and move to the device at a key frame
        // once it exists. Larger pictures wait for the device. Software
        // falls far behind on them and takes the CPU from the page: 4K60
        // H.264 dropped 113 to 149 of 720 frames before the move.
        bool softwareKeepsUp = int64_t(info.width) * info.height <= 1920 * 1088;
        int result = decoder->open(*params, { 1, 1000000 }, video ? &device : nullptr,
            softwareKeepsUp ? SummitMedia::Decoder::Hardware::Later : SummitMedia::Decoder::Hardware::Wait);
        if (result < 0) {
            MSE_TRACE("opening %s failed: %d\n", info.codec.c_str(), result);
            return false;
        }
        output.opened((MonotonicTime::now() - start).milliseconds());
        auto release = [](AVPacket* p) { av_packet_free(&p); };
        std::unique_ptr<AVPacket, decltype(release)> packet(av_packet_alloc(), release);
        if (!packet)
            return false;
        auto submit = [&](std::span<const uint8_t> bytes, int64_t pts, int64_t dts, int64_t duration,
                          int flags, int64_t trimStart, int64_t trimEnd) {
            if (!bytes.empty()) {
                av_packet_unref(packet.get());
                if (bytes.size() > 64 * 1024 * 1024 || av_new_packet(packet.get(), static_cast<int>(bytes.size())) < 0)
                    return false;
                // FFmpeg bit readers require zero padding past the packet end.
                std::memcpy(packet->data, bytes.data(), bytes.size());
                packet->pts = pts;
                packet->dts = dts;
                packet->duration = duration;
                packet->flags = flags;
            }
            result = decoder->send(bytes.empty() ? nullptr : packet.get());
            if (result < 0) {
                MSE_TRACE("sending %s failed: %d\n", info.codec.c_str(), result);
                return false;
            }
            while (current(generation) && !(result = decoder->receive())) {
                auto& frame = decoder->frame();
                int64_t time = frame.pts == AV_NOPTS_VALUE ? pts : frame.pts;
                if (!output.present(*decoder, time, generation, trimStart, trimEnd))
                    return false;
            }
            return !current(generation) || result == AVERROR_EOF || result == AVERROR(EAGAIN);
        };
        // Seeking can mean several seconds of preroll. The shared parser
        // recognizes non-reference AVC pictures we can omit entirely.
        const unsigned nalLengthSize = info.codec == "avc1" && info.codecConfig.size() > 4 && info.codecConfig[0] == 1
            ? (info.codecConfig[4] & 3) + 1 : 0;
        RefPtr<MediaSampleHaiku> sample;
        while (m_queue.take(&config, generation, sample) == HaikuMSESampleQueue::TakeResult::Sample) {
            int64_t pts = toMicroseconds(sample->codedPresentationTime());
            if (nalLengthSize && sample->isNonDisplaying() && skipDisposableBeforeTarget()
                && isDisposableH264({ sample->bytes(), sample->size() }, nalLengthSize))
                continue;
            if constexpr (requires { output.skipLateAVC(*sample, pts, nalLengthSize); }) {
                if (nalLengthSize && output.skipLateAVC(*sample, pts, nalLengthSize))
                    continue;
            }
            if (decoder->awaitingHardware() && sample->isSync() && device.settled()) {
                // Drain the software decoder's pictures, then go on from this
                // key frame on the device. Keep software if it did not come.
                auto next = device.active() ? std::make_unique<SummitMedia::Decoder>() : nullptr;
                if (next && next->open(*params, { 1, 1000000 }, &device) >= 0 && next->usesHardware()) {
                    if (!submit({ }, 0, 0, 0, 0, 0, 0))
                        return false;
                    if (!current(generation))
                        return true;
                    MSE_TRACE("%s moves to %s after %.0f ms\n", info.codec.c_str(), "hardware", (MonotonicTime::now() - start).milliseconds());
                    decoder = std::move(next);
                } else {
                    // The software decoder stays; stop asking.
                    next.reset();
                    decoder->stopAwaitingHardware();
                }
            }
            if (!sample->preroll().empty() && info.timescale) {
                MediaTime remaining = MediaTime::zeroTime();
                for (auto& warmup : sample->preroll())
                    remaining += MediaTime(warmup.duration, info.timescale);
                for (auto& warmup : sample->preroll()) {
                    auto duration = MediaTime(warmup.duration, info.timescale);
                    auto time = pts - toMicroseconds(remaining);
                    if (!warmup.data.empty() && !submit(warmup.data, time, time, toMicroseconds(duration), AV_PKT_FLAG_DISCARD, 0, 0))
                        return false;
                    remaining -= duration;
                }
            }
            int flags = (sample->isSync() ? AV_PKT_FLAG_KEY : 0) | (sample->isNonDisplaying() ? AV_PKT_FLAG_DISCARD : 0);
            if (sample->size() && !submit({ sample->bytes(), sample->size() }, pts, toMicroseconds(sample->decodeTime()),
                toMicroseconds(sample->codedDuration()), flags, toMicroseconds(sample->trimStart()), toMicroseconds(sample->trimEnd())))
                return false;
        }
        if (!current(generation))
            return true;
        if (!submit({ }, 0, 0, 0, 0, 0, 0))
            return false;
        if constexpr (requires { output.drainAudio(generation); })
            output.drainAudio(generation);
        return true;
    }
};
class HaikuMSEVideoRenderer final : public SummitTrack {
    WTF_DEPRECATED_MAKE_FAST_ALLOCATED(HaikuMSEVideoRenderer);
public:
    HaikuMSEVideoRenderer(MediaPlayerPrivateHaikuMSE& player, const HaikuMSEClock& clock)
        : SummitTrack(player, clock, 60)
    {
        m_thread = Thread::create("Summit MSE video"_s, [this] { decode(*this); }, ThreadType::Graphics, Thread::QOS::UserInteractive);
    }

    ~HaikuMSEVideoRenderer() { stop(); }

    struct PresentedFrame {
        unsigned count { 0 };
        int64_t pts { 0 };
        IntSize size;
    };
    struct DecoderInfo {
        std::string name;
        std::string shortName;
        bool namedAddOn { false };
        int status { 0 };
        IntSize size;
        unsigned setups { 0 };
        double setupMs { 0 };
        const char* pixelFormat { "BGRA" };
    };

    void enqueue(Ref<MediaSampleHaiku>&& sample)
    {
        if (!m_suspended)
            SummitTrack::enqueue(WTF::move(sample));
    }
    bool waitingForFinalFrame(int64_t end, const FloatSize& naturalSize)
    {
        if (isSuspendedHaiku())
            return false;
        auto frame = lastPresentedFrame();
        return m_queue.waitingForFinalFrame(end, hasFrameSinceFlush(), frame.pts, FloatSize(frame.size), naturalSize);
    }
    void setSuspendedHaiku(bool suspended)
    {
        if (m_suspended.exchange(suspended) != suspended && suspended)
            flush();
    }
    bool isSuspendedHaiku() const { return m_suspended; }
    void flush()
    {
        Locker lock { m_lock };
        m_ready = false;
        m_quality.reset();
        m_frameRequested.notifyOne();
        m_paintImage = nullptr;
        m_paintSize = { };
        SummitTrack::flush();
    }
    void clockChanged() { wake(); }
    bool hasFrameSinceFlush() const { return m_ready; }
    unsigned unshownFrames() const { return m_coalesced; }
    unsigned droppedFrames() const { return m_dropped + m_coalesced; }
    unsigned presentedFrames()
    {
        Locker lock { m_lock };
        return m_presented.count - m_coalesced;
    }
    sk_sp<SkImage> currentFrame()
    {
        Locker lock { m_lock };
        m_lastRequested = m_presented.count;
        m_frameRequested.notifyOne();
        m_lastFullRequest = m_presented.count;
        return fullImage();
    }
    // Only the on-screen software paint may use a reduced copy. Canvas,
    // snapshots and frame callbacks always see the original video dimensions.
    sk_sp<SkImage> frameForPainting(GraphicsContext& context, const FloatRect& rect)
    {
        auto size = softwarePaintSize(context, rect);
        Locker lock { m_lock };
        m_lastRequested = m_presented.count;
        m_frameRequested.notifyOne();
        m_paintSize = size;
        if (m_paintImage && m_paintImage->width() == size.width() && m_paintImage->height() == size.height())
            return m_paintImage;
        m_lastFullRequest = m_presented.count;
        return fullImage();
    }
    // The newest picture is one the compositor can draw by itself.
    bool isComposited() const { return m_composited; }
    std::optional<SummitMedia::SharedPicture> frameForCompositor()
    {
        Locker lock { m_lock };
        if (!m_composited)
            return std::nullopt;
        m_lastRequested = m_presented.count;
        m_frameRequested.notifyOne();
        return m_surface.take();
    }
    PresentedFrame lastPresentedFrame()
    {
        Locker lock { m_lock };
        return m_presented;
    }
    DecoderInfo decoderInfo()
    {
        Locker lock { m_lock };
        return m_info;
    }
    void opened(double elapsed)
    {
        Locker lock { m_lock };
        m_info.setupMs = elapsed;
        ++m_info.setups;
        m_info.name.clear();
    }

    void releasePixels()
    {
        m_pixels = { };
        m_paintPixels = { };
        m_converting.reset();
        std::vector<uint8_t>().swap(m_scratch);
        // Preserve the last picture on pause, drain and seek without
        // keeping the decoder's buffer pool alive after conversion.
        Locker lock { m_lock };
        if ((m_original || m_deviceFrame) && fullImage()) {
            m_original.reset();
            m_deviceFrame.reset();
        }
        m_surface.trim();
    }

    // Frame threading and B-picture reordering can put input several frames
    // ahead of the last decoded output. If that output is late, make room
    // for reference pictures before the whole pipeline falls behind. Never
    // skip random access points, startup, preroll or a reference slice.
    bool skipLateAVC(const MediaSampleHaiku& sample, int64_t pts, unsigned nalLengthSize)
    {
        if (!m_ready || sample.isSync() || sample.isNonDisplaying() || !sample.preroll().empty()
            || !m_clock.isRunning() || static_cast<double>(pts) - m_clock.now() >= (m_behind ? 120000 : 0)
            || !skipDisposableBeforeTarget()
            || !isDisposableH264({ sample.bytes(), sample.size() }, nalLengthSize))
            return false;
        ++m_dropped;
        return true;
    }

    bool present(SummitMedia::Decoder& decoder, int64_t pts, unsigned generation, int64_t, int64_t)
    {
        auto& frame = decoder.frame();
        if (frame.width <= 0 || frame.height <= 0 || frame.width > 16384 || frame.height > 16384
            || int64_t(frame.width) * frame.height > SummitMedia::Decoder::maxPixels)
            return false;
        // Drop late output before readback or colour conversion. Always keep
        // the first frame after a seek, even while the clock is stopped.
        double now = m_ready && m_clock.isRunning() ? m_clock.now() : static_cast<double>(pts);
        double lateness = now - pts;
        m_behind = lateness > 30000;
        if (lateness > 0) {
            Locker lock { m_lock };
            if (SummitMedia::dropLateVideo(lateness, now - m_lastUpdate, static_cast<double>(pts) - m_presented.pts, m_clock.rate())) {
                ++m_dropped;
                return true;
            }
        }
        bool composited = m_surface.convert(frame);
        bool wantsPixels = !composited;
        if (composited) {
            // For a canvas reading every frame keep the readback off the
            // UI. Anyone else reads the shown picture when they need it.
            Locker lock { m_lock };
            wantsPixels = m_lastFullRequest && m_presented.count - m_lastFullRequest <= 2;
        }
        if (!m_converting)
            m_converting = std::make_unique<SummitMedia::VideoPicture>();
        sk_sp<SkImage> picture, paintImage;
        if (wantsPixels && !prepareImages(frame, picture, paintImage))
            return false;
        while (current(generation) && m_ready) {
            double rate = m_clock.rate();
            if (!m_clock.isRunning() || rate <= 0) {
                m_queue.waitFor(500_ms, generation);
                continue;
            }
            double delay = (static_cast<double>(pts) - m_clock.now()) / rate;
            if (delay <= 0)
                break;
            waitForPresentation(delay, generation);
        }
        {
            Locker lock { m_lock };
            // The decoder and the UI run on different clocks. If a paint
            // is just about to take the previous frame, let it do so before
            // replacing that frame. Bound the delay against the media clock
            // and skip the wait entirely once paints fall a frame behind.
            if (m_ready && m_presented.count - m_lastRequested == 1 && m_clock.isRunning() && m_clock.rate() == 1) {
                auto budget = SummitMedia::paintWait(static_cast<double>(pts) - m_presented.pts, static_cast<double>(m_clock.now()) - pts);
                if (budget > 0)
                    m_frameRequested.waitFor(m_lock, Seconds::fromMicroseconds(budget), [&] {
                        return !m_ready || m_lastRequested == m_presented.count;
                    });
            }
            if (!current(generation) || m_suspended)
                return true;
            if (m_info.name.empty() || m_info.shortName != decoder.backend()) {
                m_info.shortName = decoder.backend();
                m_info.name = std::string(decoder.codecName()) + " / " + decoder.backend();
                m_info.namedAddOn = !!frame.hw_frames_ctx;
                MSE_TRACE("%s %dx%d\n", m_info.name.c_str(), frame.width, frame.height);
            }
            if (m_ready && m_lastRequested != m_presented.count)
                ++m_coalesced;
            m_info.size = IntSize(frame.width, frame.height);
            // Hold at most one decoder surface until its replacement arrives.
            // The compositor still presents its own texture. Canvas always
            // uses the source planes, including across a software-to-GPU switch.
            if (!wantsPixels) {
                if (m_deviceFrame)
                    av_frame_unref(m_deviceFrame.get());
                else
                    m_deviceFrame.reset(av_frame_alloc());
                if (!m_deviceFrame || av_frame_ref(m_deviceFrame.get(), &frame) < 0) {
                    m_deviceFrame.reset();
                    return false;
                }
            } else
                m_deviceFrame.reset();
            if (picture || !wantsPixels)
                m_original.reset();
            else
                m_original.swap(m_converting);
            if (composited)
                m_surface.publish();
            m_composited = composited;
            m_image = WTF::move(picture);
            m_paintImage = WTF::move(paintImage);
            m_presented = { m_presented.count + 1, pts, m_info.size };
            if (m_clock.rate() == 1 && !frame.hw_frames_ctx)
                m_quality.observe(decoder.codecID(), frame.width, frame.height, pts, m_presented.count + m_dropped, droppedFrames(), MonotonicTime::now().secondsSinceEpoch().seconds());
            m_lastUpdate = m_clock.now();
            m_ready = true;
        }
        callOnMainThread([weak = m_weakPlayer] {
            if (RefPtr player = weak.get())
                player->videoFrameAvailable();
        });
        return true;
    }

private:
    static IntSize softwarePaintSize(GraphicsContext& context, const FloatRect& rect)
    {
        static const bool enabled = [] {
            const char* value = std::getenv("SUMMIT_VIDEO_SCALE");
            return !value || std::strcmp(value, "0");
        }();
        if (!enabled || !context.hasPlatformContext() || context.renderingMode() != RenderingMode::Unaccelerated
            || context.renderingMethod() != RenderingMethod::Local
            || context.imageInterpolationQuality() == InterpolationQuality::DoNotInterpolate
            || context.imageInterpolationQuality() == InterpolationQuality::High)
            return { };
        auto transform = context.getCTM();
        if (transform.isRotateOrShear() || transform.a() <= 0 || transform.d() <= 0)
            return { };
        auto bounds = transform.mapRect(rect);
        // Leave subpixel sampling to Skia. Limit each intermediate to 8 MiB.
        if (!bounds.isExpressibleAsIntRect())
            return { };
        auto pixels = roundedIntRect(bounds);
        if (pixels.isEmpty() || static_cast<int64_t>(pixels.width()) * pixels.height() > 2 * 1024 * 1024)
            return { };
        FloatRect snapped(pixels);
        if (snapped != bounds) {
            // At fractional DPI a snapped CSS coordinate like 565.6 has
            // no exact float representation. Accept it only if both pixel
            // corners map back to exactly the supplied coordinates.
            auto inverse = transform.inverse();
            if (!inverse || inverse->mapPoint(snapped.location()) != rect.location()
                || inverse->mapPoint(snapped.maxXMaxYCorner()) != rect.maxXMaxYCorner())
                return { };
        }
        return pixels.size();
    }

    static std::span<uint8_t> buffer(sk_sp<SkData>& pixels, size_t bytes)
    {
        // A canvas or compositor may still hold a reference to an old
        // immutable image. Never overwrite a buffer while it is shared.
        if (!pixels || pixels->size() != bytes || !pixels->unique())
            pixels = SkData::MakeUninitialized(bytes);
        if (!pixels)
            return { };
        return { static_cast<uint8_t*>(pixels->writable_data()), bytes };
    }

    static SkImageInfo imageInfo(IntSize size)
    {
        return SkImageInfo::Make(size.width(), size.height(), kBGRA_8888_SkColorType, kOpaque_SkAlphaType, SkColorSpace::MakeSRGB());
    }

    static sk_sp<SkImage> convert(SummitMedia::VideoPicture& source, IntSize size, sk_sp<SkData>& pixels)
    {
        auto format = imageInfo(size);
        auto dst = buffer(pixels, format.computeMinByteSize());
        if (dst.empty() || !source.copyBGRA(dst))
            return nullptr;
        return SkImages::RasterFromData(format, pixels, format.minRowBytes());
    }

    // A resize, snapshot or canvas read can need the original dimensions.
    // Convert once and share the result for all reads of this frame.
    sk_sp<SkImage> fullImage() WTF_REQUIRES_LOCK(m_lock)
    {
        if (!m_image && m_original) {
            sk_sp<SkData> pixels;
            m_image = convert(*m_original, m_presented.size, pixels);
        }
        if (!m_image && m_deviceFrame) {
            sk_sp<SkData> pixels;
            auto format = imageInfo(m_presented.size);
            auto dst = buffer(pixels, format.computeMinByteSize());
            SummitMedia::VideoPicture source;
            if (!dst.empty() && source.readBGRA(*m_deviceFrame, dst))
                m_image = SkImages::RasterFromData(format, pixels, format.minRowBytes());
        }
        return m_image;
    }

    bool prepareImages(const AVFrame& frame, sk_sp<SkImage>& full, sk_sp<SkImage>& paint)
    {
        IntSize input { frame.width, frame.height };
        IntSize size;
        bool defer;
        {
            Locker lock { m_lock };
            size = m_paintSize;
            // For a canvas reading every frame keep conversion off the UI.
            defer = m_presented.count - m_lastFullRequest > 2;
        }
        unsigned slot = m_nextPixelBuffer;
        m_nextPixelBuffer ^= 1;
        std::span<uint8_t> dst;
        if (!size.isEmpty() && size.width() < input.width() && size.height() < input.height())
            dst = buffer(m_paintPixels[slot], imageInfo(size).computeMinByteSize());
        else
            m_paintPixels = { };

        // Only a reduced paint needs to keep the original planes for later.
        if (dst.empty() || !defer) {
            auto format = imageInfo(input);
            auto pixels = buffer(m_pixels[slot], format.computeMinByteSize());
            if (pixels.empty() || !m_converting->readBGRA(frame, pixels))
                return false;
            full = SkImages::RasterFromData(format, m_pixels[slot], format.minRowBytes());
        } else {
            if (!m_converting->read(frame))
                return false;
            // For stable reductions convert just the rows needed for display.
            // Publish the CPU planes alongside them for full-resolution reads.
            if (m_converting->downsample(dst, size.width(), size.height(), m_scratch)) {
                paint = SkImages::RasterFromData(imageInfo(size), m_paintPixels[slot], size.width() * 4);
                if (paint) {
                    m_pixels = { };
                    return true;
                }
            }
            full = convert(*m_converting, input, m_pixels[slot]);
        }
        if (!full || dst.empty())
            return !!full;
        SkPixmap original(imageInfo(input), m_pixels[slot]->data(), input.width() * 4);
        auto src = std::span(static_cast<const uint8_t*>(original.addr()), original.computeByteSize());
        if (SummitMedia::Scale::downsample(src, input.width(), input.height(), dst, size.width(), size.height())
            || original.scalePixels(SkPixmap(imageInfo(size), dst.data(), size.width() * 4), SkSamplingOptions(SkFilterMode::kLinear)))
            paint = SkImages::RasterFromData(imageInfo(size), m_paintPixels[slot], size.width() * 4);
        return true;
    }

    Lock m_lock;
    Condition m_frameRequested;
    SummitMedia::PlaybackQuality m_quality WTF_GUARDED_BY_LOCK(m_lock);
    PresentedFrame m_presented WTF_GUARDED_BY_LOCK(m_lock);
    double m_lastUpdate WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    unsigned m_lastRequested WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    unsigned m_lastFullRequest WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    DecoderInfo m_info WTF_GUARDED_BY_LOCK(m_lock);
    sk_sp<SkImage> m_image WTF_GUARDED_BY_LOCK(m_lock);
    sk_sp<SkImage> m_paintImage WTF_GUARDED_BY_LOCK(m_lock);
    IntSize m_paintSize WTF_GUARDED_BY_LOCK(m_lock);
    struct FreeFrame {
        void operator()(AVFrame* frame) const { av_frame_free(&frame); }
    };
    std::unique_ptr<AVFrame, FreeFrame> m_deviceFrame WTF_GUARDED_BY_LOCK(m_lock);
    std::unique_ptr<SummitMedia::VideoPicture> m_original WTF_GUARDED_BY_LOCK(m_lock);
    std::unique_ptr<SummitMedia::VideoPicture> m_converting;
    SummitMedia::VideoSurface m_surface;
    std::atomic<bool> m_composited { false };
    std::vector<uint8_t> m_scratch;
    std::array<sk_sp<SkData>, 2> m_pixels;
    std::array<sk_sp<SkData>, 2> m_paintPixels;
    unsigned m_nextPixelBuffer { 0 };
    bool m_behind { false }; // Decoder thread only.
    std::atomic<bool> m_suspended { false };
    std::atomic<bool> m_ready { false };
    std::atomic<unsigned> m_dropped { 0 };
    std::atomic<unsigned> m_coalesced { 0 };
};
class HaikuMSEAudioRenderer final : public SummitTrack {
    WTF_DEPRECATED_MAKE_FAST_ALLOCATED(HaikuMSEAudioRenderer);
public:
    HaikuMSEAudioRenderer(MediaPlayerPrivateHaikuMSE& player, const HaikuMSEClock& clock)
        : SummitTrack(player, clock, 90)
    {
        m_thread = Thread::create("Summit MSE audio"_s, [this] {
            decode(*this);
            // Tear down XAudio and its COM apartment on the creating thread.
            m_output.reset();
        }, ThreadType::Audio, Thread::QOS::UserInteractive);
    }
    ~HaikuMSEAudioRenderer() { stop(); }

    // Opening XAudio2 for the first time can take longer than the
    // late-sample threshold. Start it on this track's worker during
    // preroll, before starting the shared audio/video clock.
    bool outputPrepared() const { return m_preparedGeneration == m_queue.generation(); }
    bool openingOutput() const { return m_openingOutput; }

    void setPlaying(bool value, bool prepare = false)
    {
        auto mode = value ? Mode::Playing : prepare ? Mode::Preparing : Mode::Paused;
        if (m_mode.exchange(mode) != mode)
            wake();
    }
    void setVolume(float value) { m_volume = value; wake(); }
    void setMuted(bool value) { m_muted = value; wake(); }
#if ENABLE(MEDIA_STREAM)
    // Tab audio capture of media elements is not wired on Windows yet (#606).
    void setTabAudioEndpoint(RefPtr<TabAudioEndpoint>&&) { }
#endif
    void setPreservesPitch(bool value) { m_preservesPitch = value; wake(); }
#if ENABLE(WEB_AUDIO)
    void setElementSound(Ref<ElementSoundWin>&& sound) { m_elementSound = WTF::move(sound); }
#endif
    void playbackRateChanged() { wake(); }
    void outputFormatChanged() { }
    Ref<JSON::Object> diagnostics() const
    {
        auto result = JSON::Object::create();
        result->setString("device"_s, "XAudio2"_s);
        result->setInteger("sampleRate"_s, SummitMedia::Output::rate);
        result->setInteger("writtenFrames"_s, m_frames.load());
        result->setBoolean("unavailable"_s, m_unavailable.load());
        result->setBoolean("intoPage"_s, intoPage());
        return result;
    }

    void opened(double)
    {
        m_converter = std::make_unique<SummitMedia::AudioConverter>();
        m_tempo.reset();
        m_tempoFailed = false;
        if (m_generation != m_queue.generation()) {
#if ENABLE(WEB_AUDIO)
            if (intoPage())
                m_elementSound->discard();
#endif
            m_output.reset();
            m_unavailable = false;
            m_generation = m_queue.generation();
        }
    }

    void drainAudio(unsigned generation)
    {
        if (!m_tempo.active())
            return;
        if (intoPage()) {
            m_output.reset();
            if (current(generation) && m_mode == Mode::Playing && !m_muted && m_tempo.finish())
                write(m_tempo.samples(), 1);
        } else if (m_output && current(generation) && m_tempo.finish()) {
            while (current(generation) && m_mode == Mode::Playing && !m_muted && !m_output->failed()) {
                if (m_output->writable()) {
                    write(m_tempo.samples(), 1);
                    break;
                }
            }
        }
        m_tempo.reset();
    }

    bool present(SummitMedia::Decoder& decoder, int64_t pts, unsigned generation, int64_t trimStart, int64_t trimEnd)
    {
        // Pace against the same monotonic clock as the video. A paused or
        // muted stream never fills an unbounded PCM queue.
        while (current(generation)) {
            double rate = m_clock.rate();
            auto mode = m_mode.load();
            const bool page = intoPage();
            if (page) {
                // The page's graph plays it. Give the device back.
                m_output.reset();
                if (m_preparedGeneration.exchange(generation) != generation && mode == Mode::Preparing)
                    tellPrepared();
            } else if (m_output) {
                m_output->setPlaying(mode == Mode::Playing);
                m_output->setVolume(m_muted ? 0.f : m_volume.load());
            } else if (mode != Mode::Paused && !m_muted && !m_unavailable && rate >= .25 && rate <= 4) {
                m_output = std::make_unique<SummitMedia::Output>();
                m_openingOutput = true;
                if (!m_output->open()) {
                    m_unavailable = true;
                    m_output.reset();
                }
                // A missing sound device must not stall playback. A seek
                // invalidates this generation even if open() is still busy.
                m_preparedGeneration = generation;
                m_openingOutput = false;
                if (mode == Mode::Preparing)
                    tellPrepared();
                continue;
            }
            if (mode != Mode::Playing || !m_clock.isRunning() || rate <= 0) {
                waitForPresentation(500000, generation);
                continue;
            }
            double delay = (static_cast<double>(pts) - m_clock.now()) / rate;
            bool stretch = m_preservesPitch && !m_tempoFailed && rate != 1 && rate >= .25 && rate <= 4;
            if (m_tempo.active() && (!stretch || m_muted || m_tempo.rate() != rate))
                m_tempo.reset();
            // Only run ahead by the samples the filter has buffered.
            double lead = 45000 + m_tempo.pendingSeconds() * 1000000;
            if (delay > lead) {
                waitForPresentation(delay - lead, generation);
                continue;
            }
            if (m_muted || (m_unavailable && !page) || delay < -120000 || rate < .25 || rate > 4) {
                if (m_tempo.active())
                    m_tempo.reset();
                return true;
            }
            if (!page) {
                if (!m_output)
                    continue;
                if (m_output->failed()) {
                    m_unavailable = true;
                    m_output.reset();
                    return true;
                }
                if (!m_output->writable())
                    continue;
            }
            constexpr auto hz = SummitMedia::Output::rate;
            static_assert(hz == SummitMedia::AudioTempo::sampleRate);
            if (!m_converter->convert(&decoder.frame(), hz, 2, m_pcm))
                return false;
            auto trim = [&](int64_t us) {
                return static_cast<size_t>(std::clamp(std::round(us * (hz / 1000000.)), 0., m_pcm.size() / 2.));
            };
            size_t first = trim(trimStart);
            size_t end = m_pcm.size() / 2 - trim(trimEnd);
            if (end <= first || !current(generation))
                return true;
            auto pcm = std::span<const float>(m_pcm).subspan(2 * first, 2 * (end - first));
            if (stretch) {
                if (m_tempo.process(pcm, rate)) {
                    pcm = m_tempo.samples();
                    rate = 1;
                } else {
                    // Keep playing at the requested speed if the filter fails.
                    m_tempo.reset();
                    m_tempoFailed = true;
                }
            }
            if (!page)
                m_output->setRate(static_cast<float>(rate));
            if (current(generation))
                write(pcm, rate);
            return true;
        }
        return true;
    }

private:
    void tellPrepared()
    {
        callOnMainThread([weak = m_weakPlayer] {
            if (RefPtr player = weak.get())
                player->audioOutputPrepared();
        });
    }

    // The page takes the sound over (createMediaElementSource(), summit#959).
    bool intoPage() const
    {
#if ENABLE(WEB_AUDIO)
        return m_elementSound && m_elementSound->connected();
#else
        return false;
#endif
    }

    void write(std::span<const float> pcm, double rate)
    {
        if (pcm.empty())
            return;
#if ENABLE(WEB_AUDIO)
        if (!m_output) {
            m_elementSound->write(pcm, m_volume, rate);
            m_frames += static_cast<unsigned>(pcm.size() / 2);
            return;
        }
#else
        UNUSED_PARAM(rate);
#endif
        if (!m_output->write(pcm)) {
            m_unavailable = true;
            m_output.reset();
        } else
            m_frames += static_cast<unsigned>(pcm.size() / 2);
    }

    std::atomic<bool> m_muted { false };
    std::atomic<bool> m_preservesPitch { true };
    SummitMedia::AudioTempo m_tempo;
    bool m_tempoFailed { false };
    enum class Mode : uint8_t { Paused, Preparing, Playing };
    std::atomic<Mode> m_mode { Mode::Paused };
    std::atomic<bool> m_openingOutput { false };
    std::atomic<uint64_t> m_preparedGeneration { UINT64_MAX };
    std::atomic<float> m_volume { 1.0f };
    std::atomic<bool> m_unavailable { false };
    std::atomic<unsigned> m_frames { 0 };
    unsigned m_generation { 0 };
    std::unique_ptr<SummitMedia::Output> m_output;
#if ENABLE(WEB_AUDIO)
    RefPtr<ElementSoundWin> m_elementSound;
#endif
    std::unique_ptr<SummitMedia::AudioConverter> m_converter;
    std::vector<float> m_pcm;
};
